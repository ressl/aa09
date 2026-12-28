#include "i2c_multimaster.h"

#ifdef USE_ESP32

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_err.h>
#include <esp_random.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <hal/gpio_ll.h>
#include <soc/gpio_struct.h>
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
#include <esp_private/periph_ctrl.h>
#include <esp_rom_gpio.h>
#include <hal/i2c_ll.h>
#include <soc/gpio_sig_map.h>
#include <soc/i2c_struct.h>
#include <soc/interrupts.h>
#endif

namespace esphome {
namespace stiebel_wwk_i2c {

static const char *const TAG_MM = "stiebel_wwk_i2c.bus";

static inline IRAM_ATTR int read_pin_filtered(gpio_num_t pin) {
  int a = gpio_ll_get_level(&GPIO, pin);
  int b = gpio_ll_get_level(&GPIO, pin);
  int c = gpio_ll_get_level(&GPIO, pin);
  return (a + b + c) >= 2 ? 1 : 0;
}

static inline IRAM_ATTR void set_pin_od(gpio_num_t pin, uint32_t level) {
  gpio_ll_set_level(&GPIO, pin, level);
}

bool StiebelI2CMultiMaster::begin(int sda_pin, int scl_pin, uint8_t own_addr8,
                                  bool listen_only, bool ack_general_call,
                                  bool hw_slave_rx) {
  sda_pin_ = static_cast<gpio_num_t>(sda_pin);
  scl_pin_ = static_cast<gpio_num_t>(scl_pin);
  own_addr8_ = own_addr8;
  listen_only_.store(listen_only, std::memory_order_relaxed);
  ack_general_call_.store(ack_general_call, std::memory_order_relaxed);
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
  hw_slave_rx_ = hw_slave_rx;
#else
  if (hw_slave_rx) {
    ESP_LOGW(TAG_MM, "hw_slave_rx requested on unsupported target; falling back to GPIO ISR RX");
  }
  hw_slave_rx_ = false;
#endif

  if (own_addr8 < 2 || (own_addr8 & 1U)) return false;

  // Pre-load output latches HIGH BEFORE enabling open-drain output drivers to prevent
  // a boot-time LOW glitch (spurious START) on the live 5V I2C bus.
  set_pin_od(sda_pin_, 1);
  set_pin_od(scl_pin_, 1);

  gpio_config_t cfg{};
  cfg.pin_bit_mask = (1ULL << sda_pin_) | (1ULL << scl_pin_);
  cfg.mode = GPIO_MODE_INPUT_OUTPUT_OD;
  cfg.pull_up_en = GPIO_PULLUP_ENABLE;
  cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
  cfg.intr_type = GPIO_INTR_DISABLE;
  esp_err_t err = gpio_config(&cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG_MM, "gpio_config failed: %d", static_cast<int>(err));
    return false;
  }
  set_pin_od(sda_pin_, 1);
  set_pin_od(scl_pin_, 1);

#if SOC_GPIO_SUPPORT_PIN_GLITCH_FILTER
  // Enable hardware IO-MUX glitch filters on SDA & SCL (rejects sub-25 ns spikes)
  for (int i = 0; i < 2; i++) {
    gpio_num_t pin = (i == 0) ? sda_pin_ : scl_pin_;
    gpio_glitch_filter_handle_t *slot = (i == 0) ? &sda_pin_filter_ : &scl_pin_filter_;
    gpio_pin_glitch_filter_config_t pcfg{};
    pcfg.clk_src = GLITCH_FILTER_CLK_SRC_DEFAULT;
    pcfg.gpio_num = pin;
    esp_err_t ferr = gpio_new_pin_glitch_filter(&pcfg, slot);
    if (ferr == ESP_OK) {
      gpio_glitch_filter_enable(*slot);
    } else {
      ESP_LOGW(TAG_MM, "Pin glitch filter init failed on GPIO%d: %d", static_cast<int>(pin), static_cast<int>(ferr));
    }
  }
#endif
#if SOC_GPIO_FLEX_GLITCH_FILTER_NUM > 0
  // Enable hardware flex glitch filters (600 ns window / 400 ns threshold at 80 MHz IOMUX clock):
  // suppresses BSS138 rising-edge bounce & EMI glitches while adding only 0.4 us (<0.7% of 64 us bit).
  for (int i = 0; i < 2; i++) {
    gpio_num_t pin = (i == 0) ? sda_pin_ : scl_pin_;
    gpio_glitch_filter_handle_t *slot = (i == 0) ? &sda_flex_filter_ : &scl_flex_filter_;
    gpio_flex_glitch_filter_config_t fcfg{};
    fcfg.clk_src = GLITCH_FILTER_CLK_SRC_DEFAULT;
    fcfg.gpio_num = pin;
    fcfg.window_width_ns = 600;
    fcfg.window_thres_ns = 400;
    esp_err_t ferr = gpio_new_flex_glitch_filter(&fcfg, slot);
    if (ferr == ESP_OK) {
      gpio_glitch_filter_enable(*slot);
    } else {
      ESP_LOGW(TAG_MM, "Flex glitch filter init failed on GPIO%d: %d", static_cast<int>(pin), static_cast<int>(ferr));
    }
  }
#endif

  tx_queue_ = xQueueCreate(32, sizeof(TxRequest));
  stop_queue_ = xQueueCreate(4, sizeof(TxRequest));
  reply_queue_ = xQueueCreate(16, sizeof(TxRequest));
  completion_queue_ = xQueueCreate(COMPLETION_CAPACITY, sizeof(TxCompletion));
  init_done_ = xSemaphoreCreateBinary();
  if (!tx_queue_ || !stop_queue_ || !reply_queue_ || !completion_queue_ || !init_done_) {
    ESP_LOGE(TAG_MM, "Cannot allocate I2C queues");
    free_queues();
    return false;
  }

  // Pin worker task to Core 1 on dual-core ESP32, or Core 0 on single-core ESP32-C6.
  BaseType_t core_id = (CONFIG_FREERTOS_NUMBER_OF_CORES > 1) ? 1 : 0;
  BaseType_t ok = xTaskCreatePinnedToCore(
      worker_task_trampoline,
      "wwk_i2c_mm",
      4096,
      this,
      configMAX_PRIORITIES - 3,
      &worker_task_,
      core_id);
  if (ok != pdPASS) {
    ESP_LOGE(TAG_MM, "Failed to create I2C worker task");
    free_queues();
    return false;
  }
  // Registration must happen on the worker's core. Do not expose a TX-only
  // device if either interrupt handler failed to install.
  xSemaphoreTake(init_done_, portMAX_DELAY);
  vSemaphoreDelete(init_done_);
  init_done_ = nullptr;
  if (!rx_ready_) {
    worker_task_ = nullptr;
    free_queues();
    return false;
  }

  ESP_LOGI(TAG_MM,
           "Multi-Master I2C started on SDA=GPIO%d SCL=GPIO%d (own=0x%02X, core=%d, listen_only=%d, hw_slave_rx=%d)",
           sda_pin, scl_pin, own_addr8_, static_cast<int>(core_id), listen_only ? 1 : 0,
           hw_slave_rx_ ? 1 : 0);
  return true;
}

void StiebelI2CMultiMaster::free_queues() {
  if (init_done_) vSemaphoreDelete(init_done_);
  init_done_ = nullptr;
  if (tx_queue_) vQueueDelete(tx_queue_);
  if (reply_queue_) vQueueDelete(reply_queue_);
  if (stop_queue_) vQueueDelete(stop_queue_);
  if (completion_queue_) vQueueDelete(completion_queue_);
  tx_queue_ = reply_queue_ = stop_queue_ = completion_queue_ = nullptr;
}

void StiebelI2CMultiMaster::set_listen_only(bool v) {
  portENTER_CRITICAL(&bus_mux_);
  listen_only_.store(v, std::memory_order_relaxed);
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
  if (hw_slave_rx_ && sda_pin_ != GPIO_NUM_NC) {
    if (!tx_active_) {
      set_pin_od(sda_pin_, 1);
      GPIO.func_out_sel_cfg[sda_pin_].out_sel = v ? SIG_GPIO_OUT_IDX : I2CEXT0_SDA_OUT_IDX;
    }
  }
#endif
  portEXIT_CRITICAL(&bus_mux_);
}

void StiebelI2CMultiMaster::cancel_activations(uint8_t mask) {
  portENTER_CRITICAL(&bus_mux_);
  for (unsigned slot = 0; slot < 4; ++slot)
    if (mask & (1U << slot)) ++stop_generation_[slot];
  portEXIT_CRITICAL(&bus_mux_);
}

bool StiebelI2CMultiMaster::enqueue_tx(const RawFrame &frame, bool urgent, uint8_t max_retries,
                                       uint32_t delay_ms, uint32_t ticket, bool priority_stop) {
  TxRequest req{};
  req.frame = frame;
  req.max_retries = max_retries;
  req.ticket = ticket;
  // Use the same clock as the hub. ESPHome millis() can be based on RTOS
  // ticks, which have a different epoch from esp_timer_get_time().
  req.not_before_ms = millis() + delay_ms;
  if (frame.dst8 == ADDR_BROADCAST && frame.len == 7 && frame.data[0] == CMD_E_VALUE &&
      read_be16(frame.data + 4) != 0) {
    req.stop_slot = stop_slot(RegBank::BANK_E, read_be16(frame.data + 2));
    if (req.stop_slot >= 0) {
      portENTER_CRITICAL(&bus_mux_);
      req.generation = stop_generation_[req.stop_slot];
      portEXIT_CRITICAL(&bus_mux_);
    }
  }
  return submit(req, urgent, priority_stop);
}

bool StiebelI2CMultiMaster::enqueue_batch(const WriteBatch &batch, uint32_t ticket) {
  if (!ticket || !batch.count || batch.count > 8 || !tx_queue_) return false;
  // Keep space for normal traffic. Even with concurrent replies a single
  // insertion admits all fields or none.
  if (uxQueueSpacesAvailable(tx_queue_) < batch.count) return false;
  TxRequest req{};
  req.batch = batch;
  req.ticket = ticket;
  req.max_retries = 2;
  req.not_before_ms = millis();
  return submit(req, false, false);
}

bool StiebelI2CMultiMaster::submit(TxRequest &req, bool urgent, bool priority_stop) {
  if (!rx_ready_ || is_listen_only()) return false;
  // Reserve a completion slot before accepting a ticket, including four
  // reserved exclusively for stop commands and their verification reads.
  if (req.ticket && outstanding_ >= COMPLETION_CAPACITY - (priority_stop ? 0 : 4)) return false;
  BaseType_t res = urgent ? xQueueSendToFront(reply_queue_, &req, 0)
                          : xQueueSendToBack(priority_stop ? stop_queue_ : tx_queue_, &req, 0);
  if (res != pdTRUE) {
    st_tx_dropped_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  if (req.ticket) ++outstanding_;
  if (worker_task_) xTaskNotifyGive(worker_task_);
  return true;
}

bool StiebelI2CMultiMaster::pop_completion(TxCompletion &out) {
  if (!completion_queue_ || xQueueReceive(completion_queue_, &out, 0) != pdTRUE) return false;
  --outstanding_;
  return true;
}

bool StiebelI2CMultiMaster::pop_rx(RawFrame &out) {
  uint32_t tail = app_tail_.load(std::memory_order_relaxed);
  uint32_t head = app_head_.load(std::memory_order_acquire);
  if (tail == head) {
    return false;
  }
  out = app_ring_[tail & (APP_RING_SIZE - 1)];
  app_tail_.store(tail + 1, std::memory_order_release);
  return true;
}

BusStats StiebelI2CMultiMaster::get_stats() const {
  BusStats s{};
  s.rx_frames = st_rx_frames_.load(std::memory_order_relaxed);
  s.rx_crc_errors = st_rx_crc_errors_.load(std::memory_order_relaxed);
  s.rx_overflows = st_rx_overflows_.load(std::memory_order_relaxed);
  s.rx_watchdog_resets = st_rx_watchdog_resets_.load(std::memory_order_relaxed);
  s.tx_ok = st_tx_ok_.load(std::memory_order_relaxed);
  s.tx_nacks = st_tx_nacks_.load(std::memory_order_relaxed);
  s.tx_arb_lost = st_tx_arb_lost_.load(std::memory_order_relaxed);
  s.tx_retries = st_tx_retries_.load(std::memory_order_relaxed);
  s.tx_dropped = st_tx_dropped_.load(std::memory_order_relaxed);
  s.auto_replies = st_auto_replies_.load(std::memory_order_relaxed);
  return s;
}

void StiebelI2CMultiMaster::worker_task_trampoline(void *arg) {
  static_cast<StiebelI2CMultiMaster *>(arg)->worker_task_loop();
}

void IRAM_ATTR StiebelI2CMultiMaster::sda_isr_trampoline(void *arg) {
  static_cast<StiebelI2CMultiMaster *>(arg)->handle_sda_isr();
}

void IRAM_ATTR StiebelI2CMultiMaster::scl_isr_trampoline(void *arg) {
  static_cast<StiebelI2CMultiMaster *>(arg)->handle_scl_isr();
}

#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
static constexpr uint32_t I2C0_INT_RXFIFO_WM = (1U << 0);
static constexpr uint32_t I2C0_INT_RXFIFO_OVF = (1U << 2);
static constexpr uint32_t I2C0_INT_TRANS_COMPLETE = (1U << 7);
static constexpr uint32_t I2C0_INT_DET_START = (1U << 15);
static constexpr uint32_t I2C0_INT_GENERAL_CALL = (1U << 17);

bool StiebelI2CMultiMaster::init_hw_i2c0_slave() {
  PERIPH_RCC_ATOMIC() {
    i2c_ll_enable_bus_clock(0, true);
    i2c_ll_reset_register(0);
  }
  i2c_ll_enable_controller_clock(&I2C0, true);
  i2c_ll_set_source_clk(&I2C0, I2C_CLK_SRC_XTAL);

  i2c_ll_set_mode(&I2C0, I2C_BUS_MODE_SLAVE);
  i2c_ll_enable_pins_open_drain(&I2C0, true);
  i2c_ll_enable_arbitration(&I2C0, false);
  i2c_ll_set_data_mode(&I2C0, I2C_DATA_MODE_MSB_FIRST, I2C_DATA_MODE_MSB_FIRST);
  i2c_ll_enable_fifo_mode(&I2C0, true);
  i2c_ll_slave_enable_dual_addressing_mode(&I2C0, false);
  i2c_ll_set_slave_addr(&I2C0, static_cast<uint16_t>(own_addr8_ >> 1), false);
  i2c_ll_slave_broadcast_enable(&I2C0, ack_general_call_.load(std::memory_order_relaxed));
  i2c_ll_slave_enable_scl_stretch(&I2C0, false);
  i2c_ll_slave_enable_auto_start(&I2C0, false);
  i2c_ll_set_rxfifo_full_thr(&I2C0, 24);
  i2c_ll_set_txfifo_empty_thr(&I2C0, 16);
  i2c_ll_set_sda_timing(&I2C0, 10, 10);  // 250 ns sample/hold at 40 MHz XTAL
  i2c_ll_master_set_filter(&I2C0, 7);    // 175 ns I2C filter on top of 600/400 ns IO-MUX flex filter
  I2C0.to.time_out_en = 0;
  // Raise SCL FSM state-unchanged timeouts from default 2^16 (1.64 ms) to max 2^23 (209.7 ms)
  // so long clock stretches on the 15.625 kHz bus never reset the slave bit counter mid-byte.
  I2C0.scl_st_time_out.scl_st_to_i2c = 23;
  I2C0.scl_main_st_time_out.scl_main_st_to_i2c = 23;
  i2c_ll_txfifo_rst(&I2C0);
  i2c_ll_rxfifo_rst(&I2C0);
  I2C0.int_ena.val = 0;
  I2C0.int_clr.val = UINT32_MAX;
  i2c_ll_update(&I2C0);

  // Route I2C0 inputs permanently to SDA/SCL; keep oen_sel=1 (GPIO_ENABLE_REG open-drain)
  // so SDA output switches glitch-free in 1 register write between I2C0 ACK and bit-bang TX.
  esp_rom_gpio_connect_in_signal(sda_pin_, I2CEXT0_SDA_IN_IDX, false);
  esp_rom_gpio_connect_in_signal(scl_pin_, I2CEXT0_SCL_IN_IDX, false);
  set_pin_od(sda_pin_, 1);
  set_pin_od(scl_pin_, 1);
  GPIO.func_out_sel_cfg[sda_pin_].oen_sel = 1;
  GPIO.func_out_sel_cfg[scl_pin_].oen_sel = 1;
  GPIO.func_out_sel_cfg[scl_pin_].out_sel = SIG_GPIO_OUT_IDX;
  GPIO.func_out_sel_cfg[sda_pin_].out_sel =
      listen_only_.load(std::memory_order_relaxed) ? SIG_GPIO_OUT_IDX : I2CEXT0_SDA_OUT_IDX;

  esp_err_t err = esp_intr_alloc(ETS_I2C_EXT0_INTR_SOURCE,
                                 ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3,
                                 i2c0_isr_trampoline, this, &i2c0_intr_handle_);
  if (err != ESP_OK) {
    ESP_LOGW(TAG_MM, "esp_intr_alloc(I2C0, LEVEL3) failed (%d), falling back to IRAM",
             static_cast<int>(err));
    err = esp_intr_alloc(ETS_I2C_EXT0_INTR_SOURCE, ESP_INTR_FLAG_IRAM,
                         i2c0_isr_trampoline, this, &i2c0_intr_handle_);
    if (err != ESP_OK) {
      ESP_LOGE(TAG_MM, "esp_intr_alloc(I2C0) failed: %d", static_cast<int>(err));
      I2C0.int_ena.val = 0;
      set_pin_od(sda_pin_, 1);
      GPIO.func_out_sel_cfg[sda_pin_].out_sel = SIG_GPIO_OUT_IDX;
      i2c_ll_master_fsm_rst(&I2C0);
      i2c_ll_rxfifo_rst(&I2C0);
      i2c_ll_update(&I2C0);
      return false;
    }
  }

  hw_acc_len_ = 0;
  hw_acc_gc_ = false;
  hw_bus_busy_ = false;
  last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);
  I2C0.int_clr.val = UINT32_MAX;
  I2C0.int_ena.val = I2C0_INT_RXFIFO_WM | I2C0_INT_RXFIFO_OVF |
                     I2C0_INT_TRANS_COMPLETE | I2C0_INT_DET_START;
  i2c_ll_update(&I2C0);

  ESP_LOGI(TAG_MM, "Hardware I2C0 Slave RX active (7-bit=0x%02X, bc=%d, listen_only=%d)",
           static_cast<unsigned>(own_addr8_ >> 1),
           ack_general_call_.load(std::memory_order_relaxed) ? 1 : 0,
           listen_only_.load(std::memory_order_relaxed) ? 1 : 0);
  return true;
}

void IRAM_ATTR StiebelI2CMultiMaster::i2c0_isr_trampoline(void *arg) {
  static_cast<StiebelI2CMultiMaster *>(arg)->handle_i2c0_isr();
}

void IRAM_ATTR StiebelI2CMultiMaster::hw_drain_fifo_locked() {
  uint8_t cnt = I2C0.sr.rxfifo_cnt;
  for (uint8_t i = 0; i < cnt; i++) {
    uint8_t b = static_cast<uint8_t>(I2C0.data.fifo_rdata);
    if (hw_acc_len_ < MAX_FRAME_DATA) {
      hw_acc_buf_[hw_acc_len_++] = b;
    } else if (hw_acc_len_ == MAX_FRAME_DATA) {
      // Preserve an invalid length until STOP instead of accepting a valid prefix.
      hw_acc_len_ = MAX_FRAME_DATA + 1;
      st_rx_overflows_.fetch_add(1, std::memory_order_relaxed);
    }
  }
}

void IRAM_ATTR StiebelI2CMultiMaster::hw_emit_acc_locked() {
  if (hw_acc_len_ < 3 || hw_acc_len_ > MAX_FRAME_DATA) {
    return;
  }
  uint32_t head = isr_head_.load(std::memory_order_relaxed);
  uint32_t tail = isr_tail_.load(std::memory_order_acquire);
  if ((head - tail) >= ISR_RING_SIZE) {
    st_rx_overflows_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  RawFrame &slot = isr_ring_[head & (ISR_RING_SIZE - 1)];
  slot.dst8 = hw_acc_gc_ ? ADDR_BROADCAST : own_addr8_;
  slot.len = hw_acc_len_;
  for (uint8_t i = 0; i < hw_acc_len_; i++) {
    slot.data[i] = hw_acc_buf_[i];
  }
  slot.ts_ms = millis();
  isr_head_.store(head + 1, std::memory_order_release);

  BaseType_t higher_prio = pdFALSE;
  if (worker_task_ != nullptr) {
    vTaskNotifyGiveFromISR(worker_task_, &higher_prio);
    if (higher_prio == pdTRUE) {
      portYIELD_FROM_ISR();
    }
  }
}

void IRAM_ATTR StiebelI2CMultiMaster::handle_i2c0_isr() {
  uint32_t raw = I2C0.int_raw.val;
  uint32_t st = I2C0.int_status.val;

  if (tx_active_) {
    uint8_t cnt = I2C0.sr.rxfifo_cnt;
    for (uint8_t i = 0; i < cnt; i++) {
      (void) I2C0.data.fifo_rdata;
    }
    I2C0.int_clr.val = raw;
    return;
  }

  last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);

  if (st & I2C0_INT_RXFIFO_OVF) {
    hw_acc_len_ = MAX_FRAME_DATA + 1;
    st_rx_overflows_.fetch_add(1, std::memory_order_relaxed);
  }
  bool stop_handled = false;
  bool gc_consumed = false;

  // Row 5: Previously busy, and both STOP (end of prev frame) + START (new frame) arrived
  // before ISR ran -> emit previous frame first so new frame starts clean.
  if (hw_bus_busy_ && (st & I2C0_INT_TRANS_COMPLETE) && (st & I2C0_INT_DET_START)) {
    if (raw & I2C0_INT_GENERAL_CALL) {
      hw_acc_gc_ = true;
    }
    hw_drain_fifo_locked();
    if (hw_acc_len_ > 0) {
      hw_emit_acc_locked();
    }
    hw_acc_len_ = 0;
    hw_acc_gc_ = false;
    hw_bus_busy_ = false;
    stop_handled = true;
    gc_consumed = true;
  }

  // START or Repeated START
  if (st & I2C0_INT_DET_START) {
    if (hw_bus_busy_) {
      // Repeated START or Missing STOP + new START -> flush previous frame first
      if (!gc_consumed && (raw & I2C0_INT_GENERAL_CALL)) {
        hw_acc_gc_ = true;
      }
      hw_drain_fifo_locked();
      if (hw_acc_len_ > 0) {
        hw_emit_acc_locked();
      }
      hw_acc_len_ = 0;
      hw_acc_gc_ = false;
      gc_consumed = true;
    }
    hw_bus_busy_ = true;
  }

  // Latch general_call before clearing raw bits (never re-latch a consumed previous frame's bit)
  if (!gc_consumed && (raw & I2C0_INT_GENERAL_CALL)) {
    hw_acc_gc_ = true;
  }

  // Mid-frame FIFO watermark / overflow
  if (st & (I2C0_INT_RXFIFO_WM | I2C0_INT_RXFIFO_OVF)) {
    hw_drain_fifo_locked();
  }

  // STOP (trans_complete)
  if (!stop_handled && (st & I2C0_INT_TRANS_COMPLETE)) {
    hw_drain_fifo_locked();
    if (hw_acc_len_ > 0) {
      hw_emit_acc_locked();
    }
    hw_acc_len_ = 0;
    hw_acc_gc_ = false;
    hw_bus_busy_ = false;
  }

  I2C0.int_clr.val = raw;
}
#endif  // CONFIG_IDF_TARGET_ESP32C6 && SOC_I2C_SLAVE_SUPPORT_BROADCAST

void IRAM_ATTR StiebelI2CMultiMaster::push_isr_frame_locked() {
  if (!rx_got_addr_ || rx_len_ < 3 || rx_len_ > MAX_FRAME_DATA) {
    return;
  }
  uint32_t head = isr_head_.load(std::memory_order_relaxed);
  uint32_t tail = isr_tail_.load(std::memory_order_acquire);
  if ((head - tail) >= ISR_RING_SIZE) {
    st_rx_overflows_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  RawFrame &slot = isr_ring_[head & (ISR_RING_SIZE - 1)];
  slot.dst8 = rx_dst8_;
  slot.len = rx_len_;
  for (uint8_t i = 0; i < rx_len_; i++) {
    slot.data[i] = rx_buf_[i];
  }
  slot.ts_ms = millis();
  isr_head_.store(head + 1, std::memory_order_release);

  BaseType_t higher_prio = pdFALSE;
  if (worker_task_ != nullptr) {
    vTaskNotifyGiveFromISR(worker_task_, &higher_prio);
    if (higher_prio == pdTRUE) {
      portYIELD_FROM_ISR();
    }
  }
}

void IRAM_ATTR StiebelI2CMultiMaster::handle_sda_isr() {
  if (tx_active_ || ack_driving_) {
    return;
  }
  int scl = read_pin_filtered(scl_pin_);
  // Require both live SCL==1 AND tracked last_scl_==1 so a delayed SDA data-edge ISR (where SCL
  // already rose before GPIO6 was serviced ahead of GPIO7) is never misread as START/STOP.
  if (scl == 0 || last_scl_ == 0) {
    return;  // Normal data change while SCL is LOW
  }
  int sda = read_pin_filtered(sda_pin_);
  last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);

  if (sda == 0) {
    // START (or Repeated START): SDA fell while SCL is HIGH
    if (rx_state_ == RX_ACTIVE && rx_got_addr_ && rx_len_ >= 3) {
      push_isr_frame_locked();
    }
    set_pin_od(sda_pin_, 1);
    ack_driving_ = false;
    rx_state_ = RX_ACTIVE;
    rx_got_addr_ = false;
    rx_addressed_ = false;
    rx_bit_idx_ = 0;
    rx_cur_byte_ = 0;
    rx_dst8_ = 0;
    rx_len_ = 0;
  } else {
    // STOP: SDA rose while SCL is HIGH
    set_pin_od(sda_pin_, 1);
    ack_driving_ = false;
    if (rx_state_ == RX_ACTIVE) {
      push_isr_frame_locked();
      rx_state_ = RX_IDLE;
      rx_got_addr_ = false;
      rx_addressed_ = false;
      rx_len_ = 0;
      rx_bit_idx_ = 0;
      rx_cur_byte_ = 0;
    }
  }
}

void IRAM_ATTR StiebelI2CMultiMaster::handle_scl_isr() {
  if (tx_active_) {
    return;
  }
  int scl = read_pin_filtered(scl_pin_);
  // Edge memory: ignore duplicate/bounced interrupts on the same SCL level.
  // Updated even while RX_IDLE so last_scl_ always matches physical SCL before a START.
  if (scl == last_scl_) {
    return;
  }
  last_scl_ = scl;
  last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);

  if (rx_state_ != RX_ACTIVE) {
    return;
  }
  int sda = read_pin_filtered(sda_pin_);

  if (scl == 1) {
    // SCL RISING: sample data bit (bits 0..7); bit 8 is the 9th ACK clock
    if (rx_bit_idx_ < 8) {
      rx_cur_byte_ = static_cast<uint8_t>((rx_cur_byte_ << 1) | (sda & 1));
      rx_bit_idx_++;
    }
  } else {
    // SCL FALLING
    if (rx_bit_idx_ == 8) {
      // Completed 8 data bits -> entering 9th clock (ACK) LOW period (~32 us)
      if (!rx_got_addr_) {
        rx_dst8_ = rx_cur_byte_;
        rx_got_addr_ = true;
        // Stiebel protocol uses pure I2C Write frames (LSB == 0)
        bool is_write = (rx_cur_byte_ & 0x01U) == 0;
        bool is_own = (rx_cur_byte_ == own_addr8_);
        bool is_gc = (rx_cur_byte_ == ADDR_BROADCAST) &&
                     ack_general_call_.load(std::memory_order_relaxed);
        rx_addressed_ = is_write && !listen_only_.load(std::memory_order_relaxed) &&
                        (is_own || is_gc);
        if (rx_addressed_) {
          ack_driving_ = true;
          set_pin_od(sda_pin_, 0);
        }
      } else {
        if (rx_len_ < MAX_FRAME_DATA) {
          rx_buf_[rx_len_++] = rx_cur_byte_;
          if (rx_addressed_ && !listen_only_.load(std::memory_order_relaxed)) {
            ack_driving_ = true;
            set_pin_od(sda_pin_, 0);
          }
        } else if (rx_len_ == MAX_FRAME_DATA) {
          rx_len_ = MAX_FRAME_DATA + 1;
          st_rx_overflows_.fetch_add(1, std::memory_order_relaxed);
        }
      }
      rx_bit_idx_ = 9;
    } else if (rx_bit_idx_ == 9) {
      // End of 9th clock (ACK): release SDA immediately while SCL is LOW
      if (ack_driving_) {
        set_pin_od(sda_pin_, 1);
        ack_driving_ = false;
      }
      rx_bit_idx_ = 0;
      rx_cur_byte_ = 0;
    }
  }
}

void StiebelI2CMultiMaster::handle_realtime_aa09_reply(const RawFrame &frame) {
  if (listen_only_.load(std::memory_order_relaxed) || frame.len < 3) {
    return;
  }
  const uint8_t cmd = frame.data[0];
  const uint8_t src = frame.data[1];

  // 1) Discovery poll from AA02 (dst=0x00: C1 20 27) -> reply C0 32 78 30 02 00 DB in ~6 ms
  if (frame.dst8 == ADDR_BROADCAST && cmd == CMD_DISCOVERY && src == ADDR_AA02 && frame.len == 3) {
    enqueue_tx(build_beacon_frame(own_addr8_), /*urgent=*/true, /*max_retries=*/3, /*delay_ms=*/6);
    st_auto_replies_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  // Only respond to unicast frames addressed to our AA09 address (0x32) from AA02 (0x20)
  if (frame.dst8 != own_addr8_ || src != ADDR_AA02) {
    return;
  }

  // 2) Keepalive read poll (dst=0x32: E2 20 FD EC E5) -> reply E3 32 FD EC 00 00 4B
  if (cmd == CMD_E_READ && frame.len == 5) {
    uint16_t reg = read_be16(&frame.data[2]);
    if (reg == REG_HANDSHAKE_SYNC) {
      enqueue_tx(build_value_frame(ADDR_AA02, own_addr8_, RegBank::BANK_E, REG_HANDSHAKE_SYNC, 0x0000),
                 /*urgent=*/true, /*max_retries=*/3, /*delay_ms=*/6);
      st_auto_replies_.fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }

  // 3) Unicast Bank-E value frame (E3 20 <REG16> <VAL16> <CRC>) -> ACK with E0 32 <REG16> <CRC>
  //    Special coldboot handshake: for 0xFDF6 / 0xFDF7 also send E3 32 <REG16> 00 01 <CRC> (+16 ms)
  if (cmd == CMD_E_VALUE && frame.len == 7) {
    uint16_t reg = read_be16(&frame.data[2]);
    if (reg == REG_SUBSCRIBE_BANK_E || reg == REG_SUBSCRIBE_BANK_F) {
      // Enqueue E3 first with +16 ms delay, then E0 to front with +6 ms delay so E0 transmits first!
      enqueue_tx(build_value_frame(ADDR_AA02, own_addr8_, RegBank::BANK_E, reg, 0x0001),
                 /*urgent=*/true, /*max_retries=*/3, /*delay_ms=*/16);
    }
    enqueue_tx(build_ack_frame(ADDR_AA02, own_addr8_, RegBank::BANK_E, reg),
               /*urgent=*/true, /*max_retries=*/3, /*delay_ms=*/6);
    st_auto_replies_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  // 4) Unicast Bank-F value frame (F3 20 <REG16> <VAL16> <CRC>) -> ACK with F0 32 <REG16> <CRC>
  if (cmd == CMD_F_VALUE && frame.len == 7) {
    uint16_t reg = read_be16(&frame.data[2]);
    enqueue_tx(build_ack_frame(ADDR_AA02, own_addr8_, RegBank::BANK_F, reg),
               /*urgent=*/true, /*max_retries=*/3, /*delay_ms=*/6);
    st_auto_replies_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  // 5) Unicast Batch response (E5 20 <N> <REG0_HI> <REG0_LO> ...) -> ACK with E6 32 <REG0> <CRC>
  if (valid_batch_value(frame)) {
    uint16_t first_reg = read_be16(&frame.data[3]);
    enqueue_tx(build_batch_ack_frame(ADDR_AA02, own_addr8_, first_reg),
               /*urgent=*/true, /*max_retries=*/3, /*delay_ms=*/6);
    st_auto_replies_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
}

void StiebelI2CMultiMaster::check_rx_watchdog() {
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
  if (hw_slave_rx_) {
    if (tx_active_) {
      return;
    }
    uint32_t now_us = static_cast<uint32_t>(esp_timer_get_time());
    uint32_t age = now_us - last_bus_edge_us_.load(std::memory_order_relaxed);

    // Fail-safe: if bus is supposed to be IDLE (!hw_bus_busy_) yet I2C0 Slave FSM is stuck in
    // state 5 (SEND_ACK) holding SDA LOW while SCL stays CONTINUOUSLY HIGH for 500 us
    // (25x longer than AA02's 19 us SCL HIGH pulse!), reset the I2C0 FSM immediately.
    if (!hw_bus_busy_ && age > 1000 && read_pin_filtered(sda_pin_) == 0 && read_pin_filtered(scl_pin_) == 1 &&
        I2C0.sr.scl_main_state_last == 5) {
      bool stuck = true;
      for (int k = 0; k < 25; k++) {
        esp_rom_delay_us(20);
        if (hw_bus_busy_ || tx_active_ || read_pin_filtered(sda_pin_) != 0 || read_pin_filtered(scl_pin_) != 1) {
          stuck = false;
          break;
        }
      }
      if (stuck) {
        bool freed = false;
        portENTER_CRITICAL(&bus_mux_);
        if (!hw_bus_busy_ && !tx_active_ && read_pin_filtered(sda_pin_) == 0 &&
            read_pin_filtered(scl_pin_) == 1 && I2C0.sr.scl_main_state_last == 5) {
          i2c_ll_master_fsm_rst(&I2C0);
          I2C0.fifo_conf.rx_fifo_rst = 1;
          esp_rom_delay_us(1);
          I2C0.fifo_conf.rx_fifo_rst = 0;
          I2C0.int_clr.val = UINT32_MAX;
          i2c_ll_update(&I2C0);
          hw_acc_len_ = 0;
          hw_acc_gc_ = false;
          hw_bus_busy_ = false;
          freed = true;
        }
        portEXIT_CRITICAL(&bus_mux_);
        if (freed) {
          st_rx_watchdog_resets_.fetch_add(1, std::memory_order_relaxed);
        }
      }
      return;
    }

    if (!hw_bus_busy_ && !I2C0.sr.slave_addressed) {
      return;
    }
    if (age <= HW_RX_WATCHDOG_US) {
      return;
    }
    // Confirm the physical bus is genuinely idle (no active SCL toggling) before clearing busy
    if (read_pin_filtered(sda_pin_) == 0 || read_pin_filtered(scl_pin_) == 0) {
      return;
    }
    esp_rom_delay_us(200);
    if (read_pin_filtered(sda_pin_) == 0 || read_pin_filtered(scl_pin_) == 0) {
      return;
    }
    bool reset_done = false;
    portENTER_CRITICAL(&bus_mux_);
    if ((hw_bus_busy_ || I2C0.sr.slave_addressed) && !tx_active_ &&
        read_pin_filtered(sda_pin_) == 1 && read_pin_filtered(scl_pin_) == 1) {
      uint32_t recheck_age =
          static_cast<uint32_t>(esp_timer_get_time()) - last_bus_edge_us_.load(std::memory_order_relaxed);
      if (recheck_age > HW_RX_WATCHDOG_US) {
        if (I2C0.int_raw.val & I2C0_INT_GENERAL_CALL) {
          hw_acc_gc_ = true;
        }
        hw_drain_fifo_locked();
        if (hw_acc_len_ >= 3) {
          hw_emit_acc_locked();
        }
        hw_acc_len_ = 0;
        hw_acc_gc_ = false;
        hw_bus_busy_ = false;
        if (I2C0.sr.slave_addressed) {
          i2c_ll_master_fsm_rst(&I2C0);
        }
        i2c_ll_rxfifo_rst(&I2C0);
        I2C0.int_clr.val = UINT32_MAX;
        i2c_ll_update(&I2C0);
        reset_done = true;
      }
    }
    portEXIT_CRITICAL(&bus_mux_);
    if (reset_done) {
      st_rx_watchdog_resets_.fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }
#endif
  if (rx_state_ != RX_ACTIVE || tx_active_) {
    return;
  }
  uint32_t now_us = static_cast<uint32_t>(esp_timer_get_time());
  uint32_t age = now_us - last_bus_edge_us_.load(std::memory_order_relaxed);
  uint32_t limit = ack_driving_ ? ACK_WATCHDOG_US : RX_WATCHDOG_US;
  if (age <= limit) {
    return;
  }

  bool reset_done = false;
  portENTER_CRITICAL(&bus_mux_);
  if (rx_state_ == RX_ACTIVE && !tx_active_) {
    uint32_t recheck_age =
        static_cast<uint32_t>(esp_timer_get_time()) - last_bus_edge_us_.load(std::memory_order_relaxed);
    uint32_t recheck_limit = ack_driving_ ? ACK_WATCHDOG_US : RX_WATCHDOG_US;
    if (recheck_age > recheck_limit) {
      // Rescue a complete frame if only the final STOP edge was missed (worker still verifies CRC-8)
      if (!ack_driving_ && rx_got_addr_ && rx_len_ >= 3 && rx_bit_idx_ <= 1 &&
          read_pin_filtered(sda_pin_) == 1 && read_pin_filtered(scl_pin_) == 1) {
        push_isr_frame_locked();
      }
      set_pin_od(sda_pin_, 1);
      set_pin_od(scl_pin_, 1);
      ack_driving_ = false;
      rx_state_ = RX_IDLE;
      rx_got_addr_ = false;
      rx_addressed_ = false;
      rx_bit_idx_ = 0;
      rx_cur_byte_ = 0;
      rx_len_ = 0;
      last_scl_ = read_pin_filtered(scl_pin_);
      reset_done = true;
    }
  }
  portEXIT_CRITICAL(&bus_mux_);
  if (reset_done) {
    st_rx_watchdog_resets_.fetch_add(1, std::memory_order_relaxed);
  }
}

bool StiebelI2CMultiMaster::wait_bus_idle(uint32_t timeout_ms) {
  int64_t deadline_us = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000LL;
  int64_t idle_since_us = -1;

  while (esp_timer_get_time() < deadline_us) {
    // Always enforce ACK/RX watchdog inside wait loop so a stuck ACK releases SDA in <1 ms
    check_rx_watchdog();

    int64_t now64 = esp_timer_get_time();
    uint32_t now_us = static_cast<uint32_t>(now64);
    uint32_t edge_age_us = now_us - last_bus_edge_us_.load(std::memory_order_relaxed);
    bool lines_high = (read_pin_filtered(sda_pin_) == 1) && (read_pin_filtered(scl_pin_) == 1);
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
    bool rx_idle = hw_slave_rx_
                       ? (!hw_bus_busy_ && !I2C0.sr.slave_addressed && (edge_age_us >= BUS_IDLE_REQUIRED_US))
                       : ((rx_state_ == RX_IDLE) && (edge_age_us >= BUS_IDLE_REQUIRED_US));
#else
    bool rx_idle = (rx_state_ == RX_IDLE) && (edge_age_us >= BUS_IDLE_REQUIRED_US);
#endif

    if (lines_high && rx_idle) {
      if (idle_since_us < 0) {
        idle_since_us = now64;
      }
      if ((now64 - idle_since_us) >= BUS_IDLE_REQUIRED_US) {
        return true;
      }
      esp_rom_delay_us(100);
    } else {
      idle_since_us = -1;
      if (ack_driving_) {
        esp_rom_delay_us(200);
      } else {
        vTaskDelay(1);
      }
    }
  }
  return false;
}

TxResult StiebelI2CMultiMaster::transmit_frame_once(const TxRequest &req, TxCompletion &done) {
  const RawFrame &frame = req.frame;
  // Atomically claim the bus and assert START (SDA LOW while SCL HIGH) inside the critical section
  // so preemption between idle-check and START can never collide with an incoming frame.
  portENTER_CRITICAL(&bus_mux_);
  const bool announces_wifi = frame.dst8 == ADDR_BROADCAST && frame.len == 7 &&
                              frame.data[0] == CMD_E_VALUE && read_be16(frame.data + 2) == REG_WLAN_STATUS &&
                              read_be16(frame.data + 4) == 2;
  if (is_listen_only() || (announces_wifi && !wlan_connected_.load(std::memory_order_relaxed)) ||
      (req.stop_slot >= 0 && stop_generation_[req.stop_slot] != req.generation)) {
    portEXIT_CRITICAL(&bus_mux_);
    return TxResult::CANCELLED;
  }
  const bool ignore_nack = is_bench_test_ignore_nack();
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
  bool bus_busy = hw_slave_rx_ ? (hw_bus_busy_ || I2C0.sr.slave_addressed) : (rx_state_ != RX_IDLE);
#else
  bool bus_busy = (rx_state_ != RX_IDLE);
#endif
  if (bus_busy || read_pin_filtered(sda_pin_) == 0 || read_pin_filtered(scl_pin_) == 0) {
    portEXIT_CRITICAL(&bus_mux_);
    return TxResult::ARB_LOST;
  }
  tx_active_ = true;
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
  if (hw_slave_rx_) {
    set_pin_od(sda_pin_, 1);
    GPIO.func_out_sel_cfg[sda_pin_].out_sel = SIG_GPIO_OUT_IDX;
  }
#endif
  set_pin_od(sda_pin_, 0);
  portEXIT_CRITICAL(&bus_mux_);

  auto release_bus = [&](bool arb_lost) {
    portENTER_CRITICAL(&bus_mux_);
    set_pin_od(sda_pin_, 1);
    set_pin_od(scl_pin_, 1);
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
    if (hw_slave_rx_) {
      if (!listen_only_.load(std::memory_order_relaxed)) {
        GPIO.func_out_sel_cfg[sda_pin_].out_sel = I2CEXT0_SDA_OUT_IDX;
      }
      if (arb_lost) {
        // Another master won arbitration: keep I2C0 FIFO/state intact so I2C0 receives the winner!
        hw_bus_busy_ = true;
      } else {
        i2c_ll_master_fsm_rst(&I2C0);
        i2c_ll_rxfifo_rst(&I2C0);
        I2C0.int_clr.val = UINT32_MAX;
        i2c_ll_update(&I2C0);
        hw_acc_len_ = 0;
        hw_acc_gc_ = false;
        hw_bus_busy_ = false;
      }
    } else
#endif
    {
      (void) arb_lost;
      last_scl_ = read_pin_filtered(scl_pin_);
    }
    last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);
    tx_active_ = false;
    portEXIT_CRITICAL(&bus_mux_);
  };

  auto wait_scl_high = [&]() -> bool {
    int64_t t0 = esp_timer_get_time();
    while (read_pin_filtered(scl_pin_) == 0) {
      if ((esp_timer_get_time() - t0) > CLOCK_STRETCH_TIMEOUT_US) {
        return false;
      }
      esp_rom_delay_us(2);
    }
    return true;
  };

  auto send_stop_and_release = [&]() {
    set_pin_od(sda_pin_, 0);
    esp_rom_delay_us(QUARTER_BIT_US);
    set_pin_od(scl_pin_, 1);
    if (!wait_scl_high()) {
      release_bus(false);
      return false;
    }
    esp_rom_delay_us(QUARTER_BIT_US + 8);
    // Atomically release SDA (STOP) and hand the bus back to RX in one critical section
    // so fast AA02 replies (~124 us after STOP) can never hit a blind tx_active_ window.
    portENTER_CRITICAL(&bus_mux_);
    set_pin_od(sda_pin_, 1);
    // Allow the open-drain line and input filters to settle. Releasing the
    // output latch alone does not produce STOP if another device holds SDA.
    esp_rom_delay_us(3);
    const bool stop_seen = read_pin_filtered(sda_pin_) && read_pin_filtered(scl_pin_);
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
    if (hw_slave_rx_) {
      // Reset the FSM & RX FIFO after a broadcast/self frame or if I2C0 is not cleanly idle.
      if (frame.dst8 == ADDR_BROADCAST || frame.dst8 == own_addr8_ ||
          I2C0.sr.scl_main_state_last == 5 || I2C0.sr.slave_addressed || I2C0.sr.rxfifo_cnt > 0) {
        i2c_ll_master_fsm_rst(&I2C0);
        I2C0.fifo_conf.rx_fifo_rst = 1;
        esp_rom_delay_us(1);
        I2C0.fifo_conf.rx_fifo_rst = 0;
        i2c_ll_update(&I2C0);
      }
      I2C0.int_clr.val = UINT32_MAX;
      hw_acc_len_ = 0;
      hw_acc_gc_ = false;
      hw_bus_busy_ = false;
      if (!listen_only_.load(std::memory_order_relaxed)) {
        GPIO.func_out_sel_cfg[sda_pin_].out_sel = I2CEXT0_SDA_OUT_IDX;
      }
    } else
#endif
    {
      last_scl_ = 1;
    }
    last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);
    // Establish the RX boundary before enabling reception. The worker may
    // be preempted by the very reply we need immediately after STOP.
    done.first_rx_seq = isr_head_.load(std::memory_order_acquire);
    done.ts_ms = millis();
    tx_active_ = false;
    portEXIT_CRITICAL(&bus_mux_);
    return stop_seen;
  };

  auto recover_stop_on_timeout = [&]() {
    // SCL was held LOW by a stretching slave; pull SDA LOW while SCL is low and issue a clean STOP
    // if SCL releases within another stretch window so STM32 nodes clear their I2C BUSY flag.
    set_pin_od(sda_pin_, 0);
    set_pin_od(scl_pin_, 1);
    if (wait_scl_high()) {
      esp_rom_delay_us(QUARTER_BIT_US + 8);
      portENTER_CRITICAL(&bus_mux_);
      set_pin_od(sda_pin_, 1);
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
      if (hw_slave_rx_) {
        esp_rom_delay_us(3);
        i2c_ll_master_fsm_rst(&I2C0);
        i2c_ll_rxfifo_rst(&I2C0);
        I2C0.int_clr.val = UINT32_MAX;
        i2c_ll_update(&I2C0);
        hw_acc_len_ = 0;
        hw_acc_gc_ = false;
        hw_bus_busy_ = false;
        if (!listen_only_.load(std::memory_order_relaxed)) {
          GPIO.func_out_sel_cfg[sda_pin_].out_sel = I2CEXT0_SDA_OUT_IDX;
        }
      } else
#endif
      {
        last_scl_ = 1;
      }
      last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);
      tx_active_ = false;
      portEXIT_CRITICAL(&bus_mux_);
      return;
    }
    release_bus(/*arb_lost=*/false);
  };

  // Finish START condition (SDA is already LOW since entering critical section above)
  esp_rom_delay_us(QUARTER_BIT_US);
  set_pin_od(scl_pin_, 0);
  esp_rom_delay_us(QUARTER_BIT_US);

  // Transmit address byte followed by payload bytes D[0..frame.len-1]
  const size_t total_bytes = static_cast<size_t>(frame.len) + 1;
  bool any_nack = false;

  for (size_t idx = 0; idx < total_bytes; idx++) {
    uint8_t byte_val = (idx == 0) ? frame.dst8 : frame.data[idx - 1];

    for (int bit = 7; bit >= 0; bit--) {
      uint32_t bit_level = (byte_val >> bit) & 1U;
      set_pin_od(sda_pin_, bit_level);
      esp_rom_delay_us(QUARTER_BIT_US);  // Setup time while SCL is LOW

      set_pin_od(scl_pin_, 1);
      if (!wait_scl_high()) {
        recover_stop_on_timeout();
        return TxResult::BUS_TIMEOUT;
      }
      esp_rom_delay_us(QUARTER_BIT_US);  // First half of SCL HIGH

      // Multi-master arbitration check: if we released SDA (1) but bus is LOW (0), another master won
      if (bit_level == 1 && read_pin_filtered(sda_pin_) == 0) {
        release_bus(/*arb_lost=*/true);
        return TxResult::ARB_LOST;
      }

      esp_rom_delay_us(QUARTER_BIT_US);  // Second half of SCL HIGH -> total T_HIGH = 32 us
      set_pin_od(scl_pin_, 0);
      esp_rom_delay_us(QUARTER_BIT_US);  // First half of SCL LOW -> total T_LOW = 32 us (15.625 kHz)
    }

    // 9th clock: read slave ACK
    set_pin_od(sda_pin_, 1);
    esp_rom_delay_us(QUARTER_BIT_US);
    set_pin_od(scl_pin_, 1);
    if (!wait_scl_high()) {
      recover_stop_on_timeout();
      return TxResult::BUS_TIMEOUT;
    }
    esp_rom_delay_us(QUARTER_BIT_US);
    bool ack = (read_pin_filtered(sda_pin_) == 0);
    esp_rom_delay_us(QUARTER_BIT_US);
    set_pin_od(scl_pin_, 0);
    esp_rom_delay_us(QUARTER_BIT_US);

    if (!ack) {
      any_nack = true;
      if (!ignore_nack || !is_bench_test_ignore_nack()) {
        return send_stop_and_release() ? TxResult::NACK : TxResult::BUS_TIMEOUT;
      }
    }
  }

  if (!send_stop_and_release()) return TxResult::BUS_TIMEOUT;
  return (any_nack && !is_bench_test_ignore_nack()) ? TxResult::NACK : TxResult::OK;
}

bool StiebelI2CMultiMaster::init_receiver() {
#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
  if (hw_slave_rx_) {
    if (!init_hw_i2c0_slave()) {
      ESP_LOGE(TAG_MM, "Hardware I2C0 Slave RX init failed; falling back to GPIO ISR RX");
      hw_slave_rx_ = false;
    }
  }
#endif
  if (!hw_slave_rx_) {
    // Install GPIO ISR service at Level 3 in IRAM so SDA/SCL edge ISRs preempt Level-1 Wi-Fi/Timer/Tick
    // interrupts and continue servicing ACKs during flash writes.
    esp_err_t isr_err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3);
    if (isr_err != ESP_OK && isr_err != ESP_ERR_INVALID_STATE) {
      ESP_LOGW(TAG_MM, "gpio_install_isr_service(LEVEL3) failed (%d), falling back to IRAM",
               static_cast<int>(isr_err));
      isr_err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
      if (isr_err != ESP_OK && isr_err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG_MM, "gpio_install_isr_service failed: %d", static_cast<int>(isr_err));
        return false;
      }
    }

    // Synchronize tracked SCL state before enabling edge interrupts
    last_scl_ = read_pin_filtered(scl_pin_);
    last_bus_edge_us_.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);

    if (gpio_set_intr_type(sda_pin_, GPIO_INTR_ANYEDGE) != ESP_OK ||
        gpio_set_intr_type(scl_pin_, GPIO_INTR_ANYEDGE) != ESP_OK ||
        gpio_isr_handler_add(sda_pin_, sda_isr_trampoline, this) != ESP_OK) {
      gpio_intr_disable(sda_pin_);
      gpio_intr_disable(scl_pin_);
      ESP_LOGE(TAG_MM, "GPIO RX setup failed");
      return false;
    }
    if (gpio_isr_handler_add(scl_pin_, scl_isr_trampoline, this) != ESP_OK) {
      gpio_intr_disable(sda_pin_);
      gpio_intr_disable(scl_pin_);
      gpio_isr_handler_remove(sda_pin_);
      set_pin_od(sda_pin_, 1);
      ESP_LOGE(TAG_MM, "SCL ISR registration failed");
      return false;
    }
  }
  return true;
}

void StiebelI2CMultiMaster::worker_task_loop() {
  rx_ready_ = init_receiver();
  xSemaphoreGive(init_done_);
  if (!rx_ready_) {
    vTaskDelete(nullptr);
    return;
  }

  auto accept_valid_frame = [&](const RawFrame &valid_frame) {
    st_rx_frames_.fetch_add(1, std::memory_order_relaxed);

    // Push validated frame to ESPHome loop() ring buffer
    uint32_t ahead = app_head_.load(std::memory_order_relaxed);
    uint32_t atail = app_tail_.load(std::memory_order_acquire);
    if ((ahead - atail) < APP_RING_SIZE) {
      app_ring_[ahead & (APP_RING_SIZE - 1)] = valid_frame;
      app_head_.store(ahead + 1, std::memory_order_release);
    } else {
      st_rx_overflows_.fetch_add(1, std::memory_order_relaxed);
    }

    // Deterministic AA09 link-layer responder
    handle_realtime_aa09_reply(valid_frame);
  };

  auto drain_isr_ring = [&]() {
    while (true) {
      uint32_t tail = isr_tail_.load(std::memory_order_relaxed);
      uint32_t head = isr_head_.load(std::memory_order_acquire);
      if (tail == head) {
        break;
      }
      RawFrame frame = isr_ring_[tail & (ISR_RING_SIZE - 1)];
      isr_tail_.store(tail + 1, std::memory_order_release);

      frame.rx_seq = tail;
      if (!decode_rx(frame, hw_slave_rx_, accept_valid_frame)) {
        st_rx_crc_errors_.fetch_add(1, std::memory_order_relaxed);
        ESP_LOGW(TAG_MM, "RX format/CRC error (dst=0x%02X len=%u): %s",
                 static_cast<unsigned>(frame.dst8), static_cast<unsigned>(frame.len),
                 format_frame_hex(frame).c_str());
      }
    }
  };

  TxRequest group{};
  uint8_t field = 0;
  auto take_due = [](QueueHandle_t queue, TxRequest &out, uint32_t now) {
    return xQueuePeek(queue, &out, 0) == pdTRUE &&
           static_cast<int32_t>(now - out.not_before_ms) >= 0 &&
           xQueueReceive(queue, &out, 0) == pdTRUE;
  };

  while (true) {
    // 1) Drain incoming RX frames first
    drain_isr_ring();

    // 2) Fast ACK (600 us) & RX (25 ms) stuck-state watchdog
    check_rx_watchdog();

    // Stop traffic bypasses even a full or delayed FIFO. Service real-time
    // replies between fields of a batch without interleaving other writes.
    TxRequest req{};
    const uint32_t now = millis();
    bool ready = take_due(stop_queue_, req, now) || take_due(reply_queue_, req, now);
    if (!ready && !group.batch.count) {
      ready = take_due(tx_queue_, req, now);
      if (ready && req.batch.count) {
        group = req;
        field = 0;
        ready = false;
      }
    }
    if (!ready && group.batch.count && static_cast<int32_t>(now - group.not_before_ms) >= 0) {
      req = group;
      req.frame = build_value_frame(ADDR_BROADCAST, own_addr8_, RegBank::BANK_E,
                                    group.batch.regs[field], group.batch.values[field]);
      ready = true;
    }
    if (ready) {
      TxResult result = TxResult::BUS_TIMEOUT;
      TxCompletion done{req.ticket, 0, 0, false};
      for (unsigned attempt = 0; attempt <= req.max_retries; ++attempt) {
        drain_isr_ring();
        if (is_listen_only()) {
          result = TxResult::CANCELLED;
          break;
        }
        result = wait_bus_idle(250) ? transmit_frame_once(req, done) : TxResult::BUS_TIMEOUT;
        if (result == TxResult::OK || result == TxResult::CANCELLED) break;
        if (result == TxResult::ARB_LOST) st_tx_arb_lost_.fetch_add(1, std::memory_order_relaxed);
        if (result == TxResult::NACK) st_tx_nacks_.fetch_add(1, std::memory_order_relaxed);
        if (attempt < req.max_retries) {
          st_tx_retries_.fetch_add(1, std::memory_order_relaxed);
          vTaskDelay(pdMS_TO_TICKS(4 + (esp_random() % 10)));
        }
      }
      done.ok = result == TxResult::OK;
      if (done.ok) {
        st_tx_ok_.fetch_add(1, std::memory_order_relaxed);
      } else {
        done.ts_ms = millis();
        st_tx_dropped_.fetch_add(1, std::memory_order_relaxed);
        ESP_LOGW(TAG_MM, "TX failed (result=%u): %s", static_cast<unsigned>(result),
                 format_frame_hex(req.frame).c_str());
      }
      if (req.batch.count) {
        if (done.ok && ++field < group.batch.count) {
          group.not_before_ms = done.ts_ms + 180U;
          continue;
        }
        group.batch.count = 0;  // Abort the remaining fields on any failed write.
      }
      if (req.ticket) {
        // submit() reserves one slot per accepted ticket.
        if (xQueueSendToBack(completion_queue_, &done, 0) != pdTRUE)
          ESP_LOGE(TAG_MM, "TX completion invariant violated");
      }
      continue;
    }

    // Sleep until woken by RX ISR or TX enqueue (at least 1 tick even if CONFIG_FREERTOS_HZ < 500)
    constexpr TickType_t sleep_ticks = (pdMS_TO_TICKS(2) > 0) ? pdMS_TO_TICKS(2) : 1;
    ulTaskNotifyTake(pdTRUE, sleep_ticks);
  }
}

}  // namespace stiebel_wwk_i2c
}  // namespace esphome

#endif  // USE_ESP32
