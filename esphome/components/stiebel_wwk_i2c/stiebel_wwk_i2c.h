#pragma once

#include "i2c_multimaster.h"
#include "wwk_protocol.h"

#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#ifdef USE_ESP32
#include <esp_heap_caps.h>
#endif

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_NUMBER
#include "esphome/components/number/number.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace esphome {
namespace stiebel_wwk_i2c {

class StiebelWWKI2CComponent;

struct RegKey {
  RegBank bank{RegBank::BANK_E};
  uint16_t reg{0};
  bool operator==(const RegKey &o) const { return bank == o.bank && reg == o.reg; }
};

struct RegKeyHash {
  size_t operator()(const RegKey &k) const {
    return (static_cast<size_t>(k.bank) << 16) | static_cast<size_t>(k.reg);
  }
};

struct CachedReg {
  uint16_t raw{0};
  uint32_t updated_ms{0};
  bool valid{false};
};

struct PollItem {
  RegBank bank{RegBank::BANK_E};
  uint16_t reg{0};
  bool fast{false};
  bool once{false};
};

enum class WritePhase : uint8_t { IDLE, WRITE_TX, WAIT_ECHO, READ_TX, READBACK, RETRY_STOP };

// Tickets identify actual worker completions. RX sequence numbers also exclude
// pre-TX frames that were buffered until after the completion reached the hub.
struct Transaction {
  WritePhase phase{WritePhase::IDLE};
  uint32_t ticket{0};
  uint32_t since{0};
  uint32_t first_rx_seq{0};

  bool accepts(const RawFrame &frame) const {
    return (phase == WritePhase::WAIT_ECHO || phase == WritePhase::READBACK) &&
           static_cast<int32_t>(frame.rx_seq - first_rx_seq) >= 0 &&
           static_cast<int32_t>(frame.ts_ms - since) >= 0;
  }
  void completed(const TxCompletion &done) {
    phase = phase == WritePhase::WRITE_TX ? WritePhase::WAIT_ECHO : WritePhase::READBACK;
    ticket = 0;
    since = done.ts_ms;
    first_rx_seq = done.first_rx_seq;
  }
};

struct PendingWrite {
  RegKey key;
  uint16_t value;
  bool one_shot;
  bool stop;
  Transaction tx;
};

struct PendingRead {
  RegKey key;
  Transaction tx;
};

struct BatchUpdate {
  WriteBatch batch{};
  Transaction tx{};
  bool write_failed{false};
};

#ifdef USE_SENSOR
struct SensorBinding {
  sensor::Sensor *sensor{nullptr};
  RegBank bank{RegBank::BANK_E};
  uint16_t reg{0};
  bool is_signed{false};
  float scale{1.0f};
};
#endif

#ifdef USE_BINARY_SENSOR
struct BinarySensorBinding {
  binary_sensor::BinarySensor *sensor{nullptr};
  RegBank bank{RegBank::BANK_E};
  uint16_t reg{0};
  uint16_t bitmask{0xFFFF};
};
#endif

#ifdef USE_NUMBER
class WWKNumber : public number::Number {
 public:
  void configure(StiebelWWKI2CComponent *parent, RegBank bank, uint16_t reg,
                 bool is_signed, float scale, bool critical = false) {
    parent_ = parent;
    bank_ = bank;
    reg_ = reg;
    is_signed_ = is_signed;
    scale_ = scale;
    critical_ = critical;
  }
  RegBank bank() const { return bank_; }
  uint16_t reg() const { return reg_; }
  void on_register_value(uint16_t raw);

 protected:
  void control(float value) override;
  StiebelWWKI2CComponent *parent_{nullptr};
  RegBank bank_{RegBank::BANK_E};
  uint16_t reg_{0};
  bool is_signed_{false};
  float scale_{1.0f};
  bool critical_{false};
};
#endif

#ifdef USE_SWITCH
class WWKSwitch : public switch_::Switch {
 public:
  void configure_register(StiebelWWKI2CComponent *parent, RegBank bank, uint16_t reg,
                          uint16_t on_val = 1, uint16_t off_val = 0, bool critical = false,
                          uint32_t max_on_time_ms = 0) {
    parent_ = parent;
    bank_ = bank;
    reg_ = reg;
    on_val_ = on_val;
    off_val_ = off_val;
    critical_ = critical;
    max_on_time_ms_ = max_on_time_ms;
    boot_safe_off_pending_ = (max_on_time_ms > 0);
    is_bench_test_ = false;
    is_expert_unlock_ = false;
  }
  void configure_bench_test(StiebelWWKI2CComponent *parent) {
    parent_ = parent;
    is_bench_test_ = true;
    is_expert_unlock_ = false;
  }
  void configure_expert_unlock(StiebelWWKI2CComponent *parent) {
    parent_ = parent;
    is_bench_test_ = false;
    is_expert_unlock_ = true;
  }
  bool is_bench_test() const { return is_bench_test_; }
  bool is_expert_unlock() const { return is_expert_unlock_; }
  RegBank bank() const { return bank_; }
  uint16_t reg() const { return reg_; }
  uint16_t off_val() const { return off_val_; }
  uint32_t max_on_time_ms() const { return max_on_time_ms_; }
  void on_register_value(uint16_t raw);
  void check_deadman(uint32_t now_ms);
  // Failed TX can still have reached the controller. A buffered OFF that
  // predates this attempt must never disarm the relay timer.
  void mark_activation_attempt(uint32_t now) { last_activation_ms_ = now; }
  bool accepts_off(uint32_t received) const {
    return !on_timer_active_ || static_cast<int32_t>(received - last_activation_ms_) >= 0;
  }
  void arm_deadman(uint32_t now) {
    if (!max_on_time_ms_ || on_timer_active_) return;
    turned_on_ms_ = now;
    last_activation_ms_ = now;
    on_timer_active_ = true;
    boot_safe_off_pending_ = false;
  }

 protected:
  void write_state(bool state) override;
  StiebelWWKI2CComponent *parent_{nullptr};
  RegBank bank_{RegBank::BANK_E};
  uint16_t reg_{0};
  uint16_t on_val_{1};
  uint16_t off_val_{0};
  bool critical_{false};
  bool is_bench_test_{false};
  bool is_expert_unlock_{false};
  uint32_t max_on_time_ms_{0};
  uint32_t turned_on_ms_{0};
  uint32_t last_activation_ms_{0};
  bool on_timer_active_{false};
  bool boot_safe_off_pending_{false};
};
#endif

#ifdef USE_SELECT
class WWKSelect : public select::Select {
 public:
  void configure(StiebelWWKI2CComponent *parent, RegBank bank, uint16_t reg, bool critical = false) {
    parent_ = parent;
    bank_ = bank;
    reg_ = reg;
    critical_ = critical;
  }
  void add_option(uint16_t raw_val, const std::string &label) {
    mappings_.emplace_back(raw_val, label);
  }
  RegBank bank() const { return bank_; }
  uint16_t reg() const { return reg_; }
  void on_register_value(uint16_t raw);

 protected:
  void control(const std::string &value) override;
  StiebelWWKI2CComponent *parent_{nullptr};
  RegBank bank_{RegBank::BANK_E};
  uint16_t reg_{0};
  bool critical_{false};
  std::vector<std::pair<uint16_t, std::string>> mappings_;
};
#endif

#ifdef USE_BUTTON
enum class ButtonAction : uint8_t {
  REFRESH_ALL = 0,
  BENCH_TEST_BURST = 1,
  WRITE_REGISTER = 2,
  EMERGENCY_STOP = 3,
};

class WWKButton : public button::Button {
 public:
  void configure(StiebelWWKI2CComponent *parent, ButtonAction action,
                 RegBank bank = RegBank::BANK_E, uint16_t reg = 0, uint16_t val = 1,
                 bool critical = false) {
    parent_ = parent;
    action_ = action;
    bank_ = bank;
    reg_ = reg;
    val_ = val;
    critical_ = critical;
  }

 protected:
  void press_action() override;
  StiebelWWKI2CComponent *parent_{nullptr};
  ButtonAction action_{ButtonAction::REFRESH_ALL};
  RegBank bank_{RegBank::BANK_E};
  uint16_t reg_{0};
  uint16_t val_{1};
  bool critical_{false};
};
#endif

class StiebelWWKI2CComponent : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // Configuration setters (called from Python codegen)
  void set_sda_pin(int pin) { sda_pin_ = pin; }
  void set_scl_pin(int pin) { scl_pin_ = pin; }
  void set_own_address(uint8_t addr8) { own_addr8_ = addr8; }
  void set_listen_only(bool v) {
    listen_only_ = v;
    bus_.set_listen_only(v);
  }
  void set_ack_general_call(bool v) { ack_general_call_ = v; }
  void set_hw_slave_rx(bool v) { hw_slave_rx_ = v; }
  void set_log_raw_frames(bool v) { log_raw_frames_ = v; }
  void set_poll_interval_ms(uint32_t ms) { poll_interval_ms_ = ms; }
  void set_fast_poll_interval_ms(uint32_t ms) { fast_poll_interval_ms_ = ms; }

  // Public register operations (usable from entities & lambdas)
  bool request_read_register(RegBank bank, uint16_t reg, bool log_reply = false);
  bool write_register(RegBank bank, uint16_t reg, uint16_t value, bool one_shot = false, uint32_t delay_ms = 0);
  void sync_rtc_time(uint16_t year, uint8_t month, uint8_t day,
                     uint8_t hour, uint8_t minute, uint8_t second, bool force = false);
  void set_weekly_interval(uint8_t day_0_to_6, uint8_t slot_1_to_3,
                           uint8_t start_h, uint8_t start_m, uint8_t end_h, uint8_t end_m);
  void set_holiday_window(uint16_t s_yr, uint8_t s_mo, uint8_t s_dy, uint8_t s_hr,
                          uint16_t e_yr, uint8_t e_mo, uint8_t e_dy, uint8_t e_hr);
  void set_expert_unlocked(bool unlocked);
  bool is_expert_unlocked() const { return expert_unlocked_; }
  void emergency_stop_handtests();
  uint32_t take_max_loop_time_ms() {
    uint32_t v = max_loop_gap_ms_;
    max_loop_gap_ms_ = 0;
    return v;
  }
  void trigger_full_refresh();
  void send_bench_test_burst();
  void set_bench_test_mode(bool enabled);

  bool get_cached_register(RegBank bank, uint16_t reg, uint16_t &out_val) const;

  // Entity registration
#ifdef USE_SENSOR
  void add_register_sensor(sensor::Sensor *sens, RegBank bank, uint16_t reg,
                           bool is_signed, float scale, bool poll, bool fast_poll,
                           bool poll_once = false);
  void set_compressor_hours_sensor(sensor::Sensor *s) { sens_comp_hours_ = s; }
  void set_heater_hours_sensor(sensor::Sensor *s) { sens_heater_hours_ = s; }
  void set_fan_hours_sensor(sensor::Sensor *s) { sens_fan_hours_ = s; }
  void set_rx_frames_sensor(sensor::Sensor *s) { sens_rx_frames_ = s; }
  void set_crc_errors_sensor(sensor::Sensor *s) { sens_crc_errors_ = s; }
  void set_tx_frames_sensor(sensor::Sensor *s) { sens_tx_frames_ = s; }
  void set_tx_retries_sensor(sensor::Sensor *s) { sens_tx_retries_ = s; }
  void set_rx_watchdog_resets_sensor(sensor::Sensor *s) { sens_rx_wdg_resets_ = s; }
  void set_rx_overflows_sensor(sensor::Sensor *s) { sens_rx_overflows_ = s; }
  void set_tx_arb_lost_sensor(sensor::Sensor *s) { sens_tx_arb_lost_ = s; }
  void set_tx_nacks_sensor(sensor::Sensor *s) { sens_tx_nacks_ = s; }
  void set_tx_dropped_sensor(sensor::Sensor *s) { sens_tx_dropped_ = s; }
#endif

#ifdef USE_BINARY_SENSOR
  void add_register_binary_sensor(binary_sensor::BinarySensor *sens, RegBank bank, uint16_t reg,
                                  uint16_t bitmask, bool poll, bool fast_poll);
  void set_bus_online_binary_sensor(binary_sensor::BinarySensor *s) { bsens_bus_online_ = s; }
#endif

#ifdef USE_TEXT_SENSOR
  void set_operation_mode_text_sensor(text_sensor::TextSensor *s) { tsens_op_mode_ = s; }
  void set_rotary_knob_text_sensor(text_sensor::TextSensor *s) { tsens_rotary_knob_ = s; }
  void set_led_status_text_sensor(text_sensor::TextSensor *s) { tsens_led_status_ = s; }
  void set_last_error_text_sensor(text_sensor::TextSensor *s) { tsens_last_error_ = s; }
  void set_error_history_text_sensor(text_sensor::TextSensor *s) { tsens_error_history_ = s; }
  void set_rtc_time_text_sensor(text_sensor::TextSensor *s) { tsens_rtc_time_ = s; }
  void set_firmware_version_text_sensor(text_sensor::TextSensor *s) { tsens_fw_version_ = s; }
  void set_sg_ready_stage_text_sensor(text_sensor::TextSensor *s) { tsens_sg_ready_ = s; }
  void set_hygiene_reason_text_sensor(text_sensor::TextSensor *s) { tsens_hygiene_reason_ = s; }
  void set_weekly_schedule_text_sensor(text_sensor::TextSensor *s) { tsens_weekly_sched_ = s; }
  void set_holiday_window_text_sensor(text_sensor::TextSensor *s) { tsens_holiday_ = s; }
  void set_panel_version_text_sensor(text_sensor::TextSensor *s) { tsens_panel_ver_ = s; }
#endif

#ifdef USE_NUMBER
  void add_register_number(WWKNumber *num, bool poll, bool poll_once = false);
#endif

#ifdef USE_SWITCH
  void add_register_switch(WWKSwitch *sw, bool poll, bool poll_once = false);
  void set_expert_unlock_switch(WWKSwitch *sw) { expert_unlock_sw_ = sw; }
#endif

#ifdef USE_SELECT
  void add_register_select(WWKSelect *sel, bool poll, bool poll_once = false);
#endif

 protected:
  static constexpr size_t MAX_POLL_QUEUE_SIZE = 256;
  static constexpr size_t MAX_REG_CACHE_SIZE = 768;
  static constexpr uint32_t EXPERT_UNLOCK_DURATION_MS = 60000;
  static constexpr uint32_t ERR_TS_REFRESH_INTERVAL_MS = 600000;
  void add_poll_target(RegBank bank, uint16_t reg, bool fast, bool once = false);
  void enqueue_poll_unique(RegBank bank, uint16_t reg);
  void refresh_error_timestamps();
  void handle_rx_frame(const RawFrame &frame);
  void handle_register_update(RegBank bank, uint16_t reg, uint16_t raw_val, const RawFrame &frame);
  void observe_response(RegKey key, uint16_t value, const RawFrame &frame);
  void process_completions();
  void process_wlan_status(uint32_t now);
  void start_batch(BatchUpdate &update, const WriteBatch &batch);
  void process_batch(BatchUpdate &update, uint32_t now);
  void refresh_batch(BatchUpdate &update);
  void verify_batch(BatchUpdate &update, const RawFrame &frame);
  void invalidate_timestamp(uint16_t base);
  uint32_t next_ticket() {
    if (++last_ticket_ == 0) ++last_ticket_;
    return last_ticket_;
  }
  void update_derived_entities(RegBank bank, uint16_t reg);
  void update_diagnostics();
  void process_boot_handshake(uint32_t now_ms);
  void process_keepalives(uint32_t now_ms);
  void process_polling(uint32_t now_ms);
  void process_pending_writes(uint32_t now_ms);

  StiebelI2CMultiMaster bus_;

  int sda_pin_{21};
  int scl_pin_{22};
  uint8_t own_addr8_{ADDR_AA09};
  bool listen_only_{false};
  bool ack_general_call_{true};
  bool hw_slave_rx_{false};
  bool log_raw_frames_{false};
  uint32_t poll_interval_ms_{60000};
  uint32_t fast_poll_interval_ms_{15000};

  // State machine timestamps
  uint32_t boot_ms_{0};
  uint32_t last_aa02_rx_ms_{0};
  uint32_t last_boot_tx_ms_{0};
  uint32_t boot_acked_ms_{0};
  uint32_t last_boot_beacon_ms_{0};
  uint32_t last_catalog_rx_ms_{0};
  uint32_t boot_attempts_{0};
  bool boot_acked_{false};
  bool sent_wlan_status_{false};
  uint32_t wlan_ticket_{0};
  uint32_t last_wlan_attempt_ms_{0};
  bool seen_catalog_rx_{false};
  bool initial_poll_queued_{false};

  uint32_t last_fbc7_ms_{0};
  uint32_t last_0828_ms_{0};
  uint32_t last_rtc_poll_ms_{0};
  uint32_t last_full_poll_ms_{0};
  uint32_t last_fast_poll_ms_{0};
  uint32_t last_poll_tx_ms_{0};
  uint32_t last_diag_ms_{0};
  uint32_t last_loop_ms_{0};
  uint32_t max_loop_gap_ms_{0};
  uint32_t last_err_ts_refresh_ms_{0};
  bool reg_cache_full_warned_{false};
  bool last_bus_online_state_{false};
  bool expert_unlocked_{false};
  uint32_t expert_unlock_until_ms_{0};

  // Register cache & poll queues
  std::unordered_map<RegKey, CachedReg, RegKeyHash> reg_cache_;
  std::vector<PollItem> poll_targets_;
  std::vector<RegKey> pending_poll_queue_;
  std::vector<PendingWrite> pending_writes_;
  std::vector<PendingRead> pending_raw_reads_;
  uint32_t last_ticket_{0};
  BatchUpdate rtc_update_{};
  BatchUpdate holiday_update_{};
  SampleWindow runtime_samples_[3]{};
  SampleWindow rtc_sample_{};
  SampleWindow holiday_sample_{};
  SampleWindow error_samples_[10]{};

#ifdef USE_SENSOR
  std::vector<SensorBinding> sensor_bindings_;
  sensor::Sensor *sens_comp_hours_{nullptr};
  sensor::Sensor *sens_heater_hours_{nullptr};
  sensor::Sensor *sens_fan_hours_{nullptr};
  sensor::Sensor *sens_rx_frames_{nullptr};
  sensor::Sensor *sens_crc_errors_{nullptr};
  sensor::Sensor *sens_tx_frames_{nullptr};
  sensor::Sensor *sens_tx_retries_{nullptr};
  sensor::Sensor *sens_rx_wdg_resets_{nullptr};
  sensor::Sensor *sens_rx_overflows_{nullptr};
  sensor::Sensor *sens_tx_arb_lost_{nullptr};
  sensor::Sensor *sens_tx_nacks_{nullptr};
  sensor::Sensor *sens_tx_dropped_{nullptr};
#endif

#ifdef USE_BINARY_SENSOR
  std::vector<BinarySensorBinding> binary_sensor_bindings_;
  binary_sensor::BinarySensor *bsens_bus_online_{nullptr};
#endif

#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *tsens_op_mode_{nullptr};
  text_sensor::TextSensor *tsens_rotary_knob_{nullptr};
  text_sensor::TextSensor *tsens_led_status_{nullptr};
  text_sensor::TextSensor *tsens_last_error_{nullptr};
  text_sensor::TextSensor *tsens_error_history_{nullptr};
  text_sensor::TextSensor *tsens_rtc_time_{nullptr};
  text_sensor::TextSensor *tsens_fw_version_{nullptr};
  text_sensor::TextSensor *tsens_sg_ready_{nullptr};
  text_sensor::TextSensor *tsens_hygiene_reason_{nullptr};
  text_sensor::TextSensor *tsens_weekly_sched_{nullptr};
  text_sensor::TextSensor *tsens_holiday_{nullptr};
  text_sensor::TextSensor *tsens_panel_ver_{nullptr};
#endif

#ifdef USE_NUMBER
  std::vector<WWKNumber *> numbers_;
#endif
#ifdef USE_SWITCH
  std::vector<WWKSwitch *> switches_;
  WWKSwitch *expert_unlock_sw_{nullptr};
#endif
#ifdef USE_SELECT
  std::vector<WWKSelect *> selects_;
#endif
};

}  // namespace stiebel_wwk_i2c
}  // namespace esphome
