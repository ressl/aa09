#pragma once

#include "wwk_protocol.h"

#include <atomic>
#include <cstdint>

#ifdef USE_ESP32
#include <driver/gpio.h>
#include <esp_intr_alloc.h>
#include <soc/soc_caps.h>
#if SOC_GPIO_SUPPORT_PIN_GLITCH_FILTER || (SOC_GPIO_FLEX_GLITCH_FILTER_NUM > 0)
#include <driver/gpio_filter.h>
#endif
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#endif

namespace esphome {
namespace stiebel_wwk_i2c {

struct BusStats {
  uint32_t rx_frames{0};
  uint32_t rx_crc_errors{0};
  uint32_t rx_overflows{0};
  uint32_t rx_watchdog_resets{0};
  uint32_t tx_ok{0};
  uint32_t tx_nacks{0};
  uint32_t tx_arb_lost{0};
  uint32_t tx_retries{0};
  uint32_t tx_dropped{0};
  uint32_t auto_replies{0};
};

// The whole update is one queue entry. Never enqueue a prefix of a date/time.
struct WriteBatch {
  uint8_t count{0};
  uint16_t regs[8]{};
  uint16_t values[8]{};
};

struct TxRequest {
  RawFrame frame{};
  uint8_t max_retries{3};
  uint32_t not_before_ms{0};
  uint32_t ticket{0};  // Zero for fire-and-forget traffic.
  int8_t stop_slot{-1};
  uint32_t generation{0};
  WriteBatch batch{};
};

struct TxCompletion {
  uint32_t ticket;
  uint32_t ts_ms;
  uint32_t first_rx_seq;
  bool ok;
};

enum class TxResult : uint8_t {
  OK = 0,
  NACK = 1,
  ARB_LOST = 2,
  BUS_TIMEOUT = 3,
  CANCELLED = 4,
};

/// 15.625 kHz Open-Drain Multi-Master I2C engine with selectable RX backend:
///   - Hardware I2C0 Slave RX (ESP32-C6): silicon bit-sampling, 32-byte FIFO, deterministic HW ACK on
///     both General Call 0x00 and unicast own_addr8 0x32 (immune to Wi-Fi/PHY critical sections).
///   - Software IRAM Level-3 GPIO ISR RX (fallback / ESP32-S3 dual-core).
/// Master TX uses open-drain bit-bang with clock-stretching & arbitration on a dedicated worker task.
class StiebelI2CMultiMaster {
 public:
  bool begin(int sda_pin, int scl_pin, uint8_t own_addr8 = ADDR_AA09,
             bool listen_only = false, bool ack_general_call = true,
             bool hw_slave_rx = false);

  // Only the worker submits urgent link-layer responses. The ESPHome loop is
  // the sole producer of ticketed requests and consumer of TX completions.
  bool enqueue_tx(const RawFrame &frame, bool urgent = false, uint8_t max_retries = 3,
                  uint32_t delay_ms = 0, uint32_t ticket = 0, bool priority_stop = false);
  bool enqueue_batch(const WriteBatch &batch, uint32_t ticket);
  bool pop_completion(TxCompletion &out);
  void cancel_activations(uint8_t mask);

  /// Pop next CRC-validated RX frame for application processing (non-blocking, called from loop()).
  bool pop_rx(RawFrame &out);

  void set_listen_only(bool v);
  bool is_listen_only() const { return listen_only_.load(std::memory_order_relaxed); }
  bool is_hw_slave_rx() const { return hw_slave_rx_; }

  void set_bench_test_ignore_nack(bool v) { bench_ignore_nack_.store(v, std::memory_order_relaxed); }
  bool is_bench_test_ignore_nack() const { return bench_ignore_nack_.load(std::memory_order_relaxed); }

  void set_wlan_connected(bool v) { wlan_connected_.store(v, std::memory_order_relaxed); }
  BusStats get_stats() const;

 private:
  static constexpr size_t ISR_RING_SIZE = 32;  // Power of 2
  static constexpr size_t APP_RING_SIZE = 64;  // Power of 2
  static constexpr uint32_t QUARTER_BIT_US = 16;  // 4 * 16 us = 64 us -> 15.625 kHz
  static constexpr uint32_t BUS_IDLE_REQUIRED_US = 1500;
  static constexpr uint32_t CLOCK_STRETCH_TIMEOUT_US = 5000;
  static constexpr uint32_t ACK_WATCHDOG_US = 600;
  static constexpr uint32_t RX_WATCHDOG_US = 2000;
  static constexpr uint32_t HW_RX_WATCHDOG_US = 25000;  // Longer than 28-byte E5 frame (~17 ms)

  enum RxState : uint8_t {
    RX_IDLE = 0,
    RX_ACTIVE = 1,
  };

#ifdef USE_ESP32
  static void worker_task_trampoline(void *arg);
  void worker_task_loop();
  bool init_receiver();
  void free_queues();
  bool submit(TxRequest &req, bool urgent, bool priority_stop);

  static void sda_isr_trampoline(void *arg);
  static void scl_isr_trampoline(void *arg);
  void handle_sda_isr();
  void handle_scl_isr();
  void push_isr_frame_locked();

#if defined(CONFIG_IDF_TARGET_ESP32C6) && SOC_I2C_SLAVE_SUPPORT_BROADCAST
  bool init_hw_i2c0_slave();
  static void i2c0_isr_trampoline(void *arg);
  void handle_i2c0_isr();
  void hw_drain_fifo_locked();
  void hw_emit_acc_locked();
  intr_handle_t i2c0_intr_handle_{nullptr};
#endif

  void check_rx_watchdog();
  bool wait_bus_idle(uint32_t timeout_ms);
  TxResult transmit_frame_once(const TxRequest &req, TxCompletion &done);
  void handle_realtime_aa09_reply(const RawFrame &frame);

  gpio_num_t sda_pin_{GPIO_NUM_NC};
  gpio_num_t scl_pin_{GPIO_NUM_NC};
#if SOC_GPIO_SUPPORT_PIN_GLITCH_FILTER
  gpio_glitch_filter_handle_t sda_pin_filter_{nullptr};
  gpio_glitch_filter_handle_t scl_pin_filter_{nullptr};
#endif
#if SOC_GPIO_FLEX_GLITCH_FILTER_NUM > 0
  gpio_glitch_filter_handle_t sda_flex_filter_{nullptr};
  gpio_glitch_filter_handle_t scl_flex_filter_{nullptr};
#endif
  TaskHandle_t worker_task_{nullptr};
  static constexpr uint8_t COMPLETION_CAPACITY = 48;
  QueueHandle_t tx_queue_{nullptr};
  QueueHandle_t stop_queue_{nullptr};
  QueueHandle_t reply_queue_{nullptr};
  QueueHandle_t completion_queue_{nullptr};
  SemaphoreHandle_t init_done_{nullptr};
  bool rx_ready_{false};
  uint8_t outstanding_{0};
  portMUX_TYPE bus_mux_ = portMUX_INITIALIZER_UNLOCKED;
  uint32_t stop_generation_[4]{};  // Accessed under bus_mux_, including the last check before START.
#endif

  uint8_t own_addr8_{ADDR_AA09};
  bool hw_slave_rx_{false};
  std::atomic<bool> listen_only_{false};
  std::atomic<bool> ack_general_call_{true};
  std::atomic<bool> bench_ignore_nack_{false};
  std::atomic<bool> wlan_connected_{false};

  // Volatile ISR state (only written by ISR / critical section)
  volatile bool tx_active_{false};
  volatile bool hw_bus_busy_{false};
  volatile uint8_t hw_acc_len_{0};
  volatile bool hw_acc_gc_{false};
  uint8_t hw_acc_buf_[MAX_FRAME_DATA]{};
  volatile RxState rx_state_{RX_IDLE};
  volatile bool ack_driving_{false};
  volatile int last_scl_{1};
  volatile bool rx_got_addr_{false};
  volatile bool rx_addressed_{false};
  volatile uint8_t rx_bit_idx_{0};
  volatile uint8_t rx_cur_byte_{0};
  volatile uint8_t rx_dst8_{0};
  volatile uint8_t rx_len_{0};
  uint8_t rx_buf_[MAX_FRAME_DATA]{};
  // 32-bit microsecond timestamp (atomic single-word load/store on 32-bit RISC-V & Xtensa; wrap-safe)
  std::atomic<uint32_t> last_bus_edge_us_{0};

  // ISR -> Worker task SPSC ring buffer
  RawFrame isr_ring_[ISR_RING_SIZE]{};
  std::atomic<uint32_t> isr_head_{0};
  std::atomic<uint32_t> isr_tail_{0};

  // Worker task -> ESPHome loop() SPSC ring buffer
  RawFrame app_ring_[APP_RING_SIZE]{};
  std::atomic<uint32_t> app_head_{0};
  std::atomic<uint32_t> app_tail_{0};

  // Atomic stats counters
  std::atomic<uint32_t> st_rx_frames_{0};
  std::atomic<uint32_t> st_rx_crc_errors_{0};
  std::atomic<uint32_t> st_rx_overflows_{0};
  std::atomic<uint32_t> st_rx_watchdog_resets_{0};
  std::atomic<uint32_t> st_tx_ok_{0};
  std::atomic<uint32_t> st_tx_nacks_{0};
  std::atomic<uint32_t> st_tx_arb_lost_{0};
  std::atomic<uint32_t> st_tx_retries_{0};
  std::atomic<uint32_t> st_tx_dropped_{0};
  std::atomic<uint32_t> st_auto_replies_{0};
};

}  // namespace stiebel_wwk_i2c
}  // namespace esphome
