#include "stiebel_wwk_i2c.h"

#include "esphome/core/application.h"
#include "esphome/core/log.h"

#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace esphome {
namespace stiebel_wwk_i2c {

static const char *const TAG = "stiebel_wwk_i2c";

// ============================================================================
// Entity implementations
// ============================================================================

#ifdef USE_NUMBER
void WWKNumber::on_register_value(uint16_t raw) {
  float val = is_signed_ ? static_cast<float>(static_cast<int16_t>(raw)) * scale_
                         : static_cast<float>(raw) * scale_;
  if (!this->has_state() || std::fabs(this->state - val) > 1e-4f) {
    this->publish_state(val);
  }
}

void WWKNumber::control(float value) {
  if (parent_ == nullptr) return;
  if (critical_ && !parent_->is_expert_unlocked()) {
    ESP_LOGW(TAG, "BLOCKED critical number write %c:0x%04X (enable Experten-Freigabe first!)",
             bank_ == RegBank::BANK_F ? 'F' : 'E', reg_);
    uint16_t cur = 0;
    if (parent_->get_cached_register(bank_, reg_, cur)) {
      float val = is_signed_ ? static_cast<float>(static_cast<int16_t>(cur)) * scale_
                             : static_cast<float>(cur) * scale_;
      this->publish_state(val);
    } else if (this->has_state()) {
      this->publish_state(this->state);
    }
    return;
  }
  if (!std::isfinite(value) || !std::isfinite(scale_) || scale_ <= 0) return;
  const float scaled = value / scale_;
  if (!std::isfinite(scaled) || scaled < (is_signed_ ? -32768.0f : 0.0f) ||
      scaled > (is_signed_ ? 32767.0f : 65535.0f)) {
    ESP_LOGW(TAG, "Refusing unrepresentable value for register 0x%04X", reg_);
    return;
  }
  const uint16_t raw = static_cast<uint16_t>(std::lround(scaled));
  parent_->write_register(bank_, reg_, raw);
}
#endif

#ifdef USE_SWITCH
void WWKSwitch::on_register_value(uint16_t raw) {
  if (is_bench_test_ || is_expert_unlock_) return;
  bool st = (raw == on_val_) ? true : (raw == off_val_ ? false : (raw != 0));
  if (max_on_time_ms_ > 0 && parent_ != nullptr) {
    if (st) {
      if (boot_safe_off_pending_) {
        boot_safe_off_pending_ = false;
        ESP_LOGW(TAG, "BOOT SAFE-OFF: turning OFF active handtest switch %c:0x%04X!",
                 bank_ == RegBank::BANK_F ? 'F' : 'E', reg_);
        parent_->write_register(bank_, reg_, off_val_);
        // Arm short dead-man retry in case AA02 did not confirm the first OFF frame
        last_activation_ms_ = millis();
        turned_on_ms_ = last_activation_ms_ - max_on_time_ms_ + 10000U;
        on_timer_active_ = true;
      } else {
        arm_deadman(millis());
      }
    } else {
      on_timer_active_ = false;
      boot_safe_off_pending_ = false;
    }
  }
  // A publish callback can synchronously request ON again. Finish the timer
  // transition first so it cannot overwrite a freshly armed deadline.
  if (!this->has_state() || this->state != st) {
    this->publish_state(st);
  }
}

void WWKSwitch::check_deadman(uint32_t now_ms) {
  if (parent_ == nullptr || max_on_time_ms_ == 0 || !on_timer_active_) return;
  if (static_cast<int32_t>(now_ms - turned_on_ms_) >= static_cast<int32_t>(max_on_time_ms_)) {
    ESP_LOGW(TAG, "DEAD-MAN AUTO-OFF: forcing critical switch %c:0x%04X OFF (limit %u s)!",
             bank_ == RegBank::BANK_F ? 'F' : 'E', reg_,
             static_cast<unsigned>(max_on_time_ms_ / 1000U));
    parent_->write_register(bank_, reg_, off_val_);
    // Re-arm a 10 s retry until AA02 confirms OFF via on_register_value()
    turned_on_ms_ = now_ms - max_on_time_ms_ + 10000U;
  }
}

void WWKSwitch::write_state(bool state) {
  if (parent_ == nullptr) return;
  if (is_bench_test_) {
    // Bench-Test ON requires expert unlock; turning OFF is always permitted (fail-safe)
    if (state && !parent_->is_expert_unlocked()) {
      ESP_LOGW(TAG, "BLOCKED Bench-Test Mode ON (enable Experten-Freigabe first!)");
      if (this->has_state()) {
        this->publish_state(this->state);
      }
      return;
    }
    parent_->set_bench_test_mode(state);
    this->publish_state(state);
    return;
  }
  if (is_expert_unlock_) {
    parent_->set_expert_unlocked(state);
    return;
  }
  // Fail-safe: turning OFF a critical relay test / Notbetrieb is ALWAYS allowed immediately;
  // turning ON requires the 60-second expert safety unlock.
  if (critical_ && state && !parent_->is_expert_unlocked()) {
    ESP_LOGW(TAG, "BLOCKED critical switch ON %c:0x%04X (enable Experten-Freigabe first!)",
             bank_ == RegBank::BANK_F ? 'F' : 'E', reg_);
    uint16_t cur = 0;
    if (parent_->get_cached_register(bank_, reg_, cur)) {
      bool st = (cur == on_val_) ? true : (cur == off_val_ ? false : (cur != 0));
      this->publish_state(st);
    } else if (this->has_state()) {
      this->publish_state(this->state);
    }
    return;
  }
  // The hub arms the timer on acceptance, including raw API writes.
  // Only a fresh OFF report from AA02 may disarm it.
  if (!parent_->write_register(bank_, reg_, state ? on_val_ : off_val_)) {
    ESP_LOGW(TAG, "Switch write rejected for register 0x%04X", reg_);
  }
}
#endif

#ifdef USE_SELECT
void WWKSelect::on_register_value(uint16_t raw) {
  for (const auto &kv : mappings_) {
    if (kv.first == raw) {
      if (!this->has_state() || this->current_option() != kv.second) {
        this->publish_state(kv.second);
      }
      return;
    }
  }
}

void WWKSelect::control(const std::string &value) {
  if (parent_ == nullptr) return;
  if (critical_ && !parent_->is_expert_unlocked()) {
    ESP_LOGW(TAG, "BLOCKED critical select write %c:0x%04X (enable Experten-Freigabe first!)",
             bank_ == RegBank::BANK_F ? 'F' : 'E', reg_);
    uint16_t cur = 0;
    if (parent_->get_cached_register(bank_, reg_, cur)) {
      for (const auto &kv : mappings_) {
        if (kv.first == cur) {
          this->publish_state(kv.second);
          return;
        }
      }
    }
    if (this->has_state() && this->active_index().has_value()) {
      this->publish_state(*this->active_index());
    }
    return;
  }
  for (const auto &kv : mappings_) {
    if (kv.second == value) {
      parent_->write_register(bank_, reg_, kv.first);
      return;
    }
  }
  ESP_LOGW(TAG, "Unknown select option '%s' for reg 0x%04X", value.c_str(), reg_);
}
#endif

#ifdef USE_BUTTON
void WWKButton::press_action() {
  if (parent_ == nullptr) return;
  if (action_ == ButtonAction::EMERGENCY_STOP) {
    // Always allowed immediately without expert unlock (fail-safe NOT-AUS)
    parent_->emergency_stop_handtests();
    return;
  }
  if ((critical_ || action_ == ButtonAction::BENCH_TEST_BURST) && !parent_->is_expert_unlocked()) {
    ESP_LOGW(TAG, "BLOCKED critical button action %c:0x%04X (enable Experten-Freigabe first!)",
             bank_ == RegBank::BANK_F ? 'F' : 'E', reg_);
    return;
  }
  switch (action_) {
    case ButtonAction::REFRESH_ALL:
      parent_->trigger_full_refresh();
      break;
    case ButtonAction::BENCH_TEST_BURST:
      parent_->send_bench_test_burst();
      break;
    case ButtonAction::WRITE_REGISTER:
      parent_->write_register(bank_, reg_, val_, /*one_shot=*/true);
      break;
    case ButtonAction::EMERGENCY_STOP:
      break;
  }
}
#endif

// ============================================================================
// Hub Component
// ============================================================================

void StiebelWWKI2CComponent::setup() {
  boot_ms_ = millis();

  // Always register built-in protocol/derived poll targets when corresponding sensors exist
#ifdef USE_SENSOR
  if (sens_comp_hours_ != nullptr) {
    add_poll_target(RegBank::BANK_E, 0x0862, false);
    add_poll_target(RegBank::BANK_E, 0x0863, false);
  }
  if (sens_heater_hours_ != nullptr) {
    add_poll_target(RegBank::BANK_E, 0x0864, false);
    add_poll_target(RegBank::BANK_E, 0x0865, false);
  }
  if (sens_fan_hours_ != nullptr) {
    add_poll_target(RegBank::BANK_E, 0x0866, false);
    add_poll_target(RegBank::BANK_E, 0x0867, false);
  }
#endif

#ifdef USE_TEXT_SENSOR
  if (tsens_op_mode_ != nullptr) {
    add_poll_target(RegBank::BANK_E, 0x08F7, true);
    add_poll_target(RegBank::BANK_E, 0x08F8, true);
  }
  if (tsens_rotary_knob_ != nullptr) {
    // Only poll 0x2033 on AA02; 0x2037 is broadcast passively by AA06
    add_poll_target(RegBank::BANK_E, 0x2033, false, false);
  }
  if (tsens_last_error_ != nullptr || tsens_error_history_ != nullptr) {
    // Poll all 10 error-memory slot codes (0xF80C + s*7 + 6 for s=0..9).
    // AA02 appends chronologically (Slot 1 = oldest .. Slot 10 = newest / ring buffer).
    // Timestamps (+0..+4) are fetched on demand whenever a slot holds a non-zero error code.
    for (uint16_t s = 0; s < 10; s++) {
      add_poll_target(RegBank::BANK_E, static_cast<uint16_t>(0xF80C + s * 7 + 6), false, false);
    }
  }
  if (tsens_fw_version_ != nullptr) {
    // Static hardware/firmware identity: poll once at startup (and on Refresh All)
    add_poll_target(RegBank::BANK_E, 0xF231, false, /*once=*/true);
    add_poll_target(RegBank::BANK_F, 0xF000, false, /*once=*/true);
    add_poll_target(RegBank::BANK_F, 0xF001, false, /*once=*/true);
  }
  if (tsens_sg_ready_ != nullptr) {
    add_poll_target(RegBank::BANK_E, 0x0906, true, false);
  }
  if (tsens_hygiene_reason_ != nullptr) {
    add_poll_target(RegBank::BANK_E, 0x0860, false, false);
  }
  if (tsens_weekly_sched_ != nullptr) {
    for (uint16_t r = 0x08B7; r <= 0x08CB; r++) {
      add_poll_target(RegBank::BANK_E, r, false, /*once=*/true);
    }
  }
  if (tsens_holiday_ != nullptr) {
    for (uint16_t r = 0x091E; r <= 0x0929; r++) {
      add_poll_target(RegBank::BANK_E, r, false, /*once=*/true);
    }
  }
  if (tsens_panel_ver_ != nullptr) {
    add_poll_target(RegBank::BANK_E, 0x2021, false, /*once=*/true);
    add_poll_target(RegBank::BANK_F, 0xF002, false, /*once=*/true);
    add_poll_target(RegBank::BANK_F, 0xF004, false, /*once=*/true);
    add_poll_target(RegBank::BANK_F, 0xF012, false, /*once=*/true);
  }
#endif

#ifdef USE_SWITCH
  if (expert_unlock_sw_ != nullptr) {
    expert_unlock_sw_->publish_state(false);
  }
#endif

  if (!bus_.begin(sda_pin_, scl_pin_, own_addr8_, listen_only_, ack_general_call_, hw_slave_rx_)) {
    ESP_LOGE(TAG, "Failed to initialize Stiebel Multi-Master I2C bus!");
    this->mark_failed();
    return;
  }

#ifdef USE_BINARY_SENSOR
  if (bsens_bus_online_ != nullptr) {
    bsens_bus_online_->publish_state(false);
  }
#endif
}

void StiebelWWKI2CComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "Stiebel Eltron WWK-I 300 Plus I2C (AA09 Emulator):");
  ESP_LOGCONFIG(TAG, "  SDA Pin: GPIO%d", sda_pin_);
  ESP_LOGCONFIG(TAG, "  SCL Pin: GPIO%d", scl_pin_);
  ESP_LOGCONFIG(TAG, "  Emulated 8-bit Address: 0x%02X (7-bit 0x%02X)", own_addr8_, own_addr8_ >> 1);
  ESP_LOGCONFIG(TAG, "  Listen-Only Mode: %s", YESNO(listen_only_));
  ESP_LOGCONFIG(TAG, "  ACK General Call (0x00): %s", YESNO(ack_general_call_));
  ESP_LOGCONFIG(TAG, "  Hardware I2C0 Slave RX: %s", YESNO(bus_.is_hw_slave_rx()));
  ESP_LOGCONFIG(TAG, "  Poll Targets: %u (slow=%ums, fast=%ums)",
                static_cast<unsigned>(poll_targets_.size()),
                static_cast<unsigned>(poll_interval_ms_),
                static_cast<unsigned>(fast_poll_interval_ms_));
}

void StiebelWWKI2CComponent::add_poll_target(RegBank bank, uint16_t reg, bool fast, bool once) {
  for (auto &item : poll_targets_) {
    if (item.bank == bank && item.reg == reg) {
      if (fast) {
        item.fast = true;
        item.once = false;
      } else if (!once) {
        item.once = false;
      }
      return;
    }
  }
  poll_targets_.push_back(PollItem{bank, reg, fast, once});
}

void StiebelWWKI2CComponent::enqueue_poll_unique(RegBank bank, uint16_t reg) {
  if (pending_poll_queue_.size() >= MAX_POLL_QUEUE_SIZE) {
    return;
  }
  RegKey key{bank, reg};
  for (const auto &existing : pending_poll_queue_) {
    if (existing == key) {
      return;
    }
  }
  pending_poll_queue_.push_back(key);
}

#ifdef USE_SENSOR
void StiebelWWKI2CComponent::add_register_sensor(sensor::Sensor *sens, RegBank bank, uint16_t reg,
                                                 bool is_signed, float scale, bool poll, bool fast_poll,
                                                 bool poll_once) {
  sensor_bindings_.push_back(SensorBinding{sens, bank, reg, is_signed, scale});
  if (poll || fast_poll || poll_once) {
    add_poll_target(bank, reg, fast_poll, poll_once && !fast_poll);
  }
}
#endif

#ifdef USE_BINARY_SENSOR
void StiebelWWKI2CComponent::add_register_binary_sensor(binary_sensor::BinarySensor *sens, RegBank bank,
                                                        uint16_t reg, uint16_t bitmask,
                                                        bool poll, bool fast_poll) {
  binary_sensor_bindings_.push_back(BinarySensorBinding{sens, bank, reg, bitmask});
  if (poll || fast_poll) {
    add_poll_target(bank, reg, fast_poll);
  }
}
#endif

#ifdef USE_NUMBER
void StiebelWWKI2CComponent::add_register_number(WWKNumber *num, bool poll, bool poll_once) {
  numbers_.push_back(num);
  if (poll || poll_once) {
    add_poll_target(num->bank(), num->reg(), false, poll_once);
  }
}
#endif

#ifdef USE_SWITCH
void StiebelWWKI2CComponent::add_register_switch(WWKSwitch *sw, bool poll, bool poll_once) {
  switches_.push_back(sw);
  if ((poll || poll_once) && !sw->is_bench_test() && !sw->is_expert_unlock()) {
    add_poll_target(sw->bank(), sw->reg(), false, poll_once);
  }
}
#endif

#ifdef USE_SELECT
void StiebelWWKI2CComponent::add_register_select(WWKSelect *sel, bool poll, bool poll_once) {
  selects_.push_back(sel);
  if (poll || poll_once) {
    add_poll_target(sel->bank(), sel->reg(), false, poll_once);
  }
}
#endif

bool StiebelWWKI2CComponent::get_cached_register(RegBank bank, uint16_t reg, uint16_t &out_val) const {
  auto it = reg_cache_.find(RegKey{bank, reg});
  if (it == reg_cache_.end() || !it->second.valid) {
    return false;
  }
  out_val = it->second.raw;
  return true;
}

bool StiebelWWKI2CComponent::request_read_register(RegBank bank, uint16_t reg, bool log_reply) {
  if (listen_only_) return false;
  const RegKey key{bank, reg};
  const RawFrame frame = build_read_frame(ADDR_AA02, own_addr8_, bank, reg);
  if (!log_reply) return bus_.enqueue_tx(frame, false, 2);
  for (const auto &read : pending_raw_reads_)
    if (read.key == key) return true;
  const uint32_t ticket = next_ticket();
  if (pending_raw_reads_.size() >= 32 || !bus_.enqueue_tx(frame, false, 2, 0, ticket)) {
    ESP_LOGW(TAG, "Raw read request rejected for 0x%04X", reg);
    return false;
  }
  pending_raw_reads_.push_back({key, {WritePhase::READ_TX, ticket}});
  return true;
}

bool StiebelWWKI2CComponent::write_register(RegBank bank, uint16_t reg, uint16_t value,
                                            bool one_shot, uint32_t delay_ms) {
  if (listen_only_) {
    ESP_LOGW(TAG, "Ignoring write to %c:0x%04X=0x%04X in listen_only mode",
             bank == RegBank::BANK_F ? 'F' : 'E', reg, value);
    return false;
  }
  // Defensively treat ALL known one-shot command/reset registers as never-auto-retry
  // even when invoked via raw API calls.
  if (bank == RegBank::BANK_E &&
      (reg == 0x0919 || reg == 0x0BBC || reg == 0x085C ||
       reg == 0x091A || reg == 0xFE1C || reg == 0x088A)) {
    one_shot = true;
  }
  const RegKey key{bank, reg};
  if (bank == RegBank::BANK_E &&
      ((rtc_update_.tx.phase != WritePhase::IDLE && field_index(RTC_FIELDS, reg) >= 0) ||
       (holiday_update_.tx.phase != WritePhase::IDLE && field_index(HOLIDAY_FIELDS, reg) >= 0))) {
    ESP_LOGW(TAG, "Group update still pending for 0x%04X", reg);
    return false;
  }
  const int8_t slot = stop_slot(bank, reg);
  const bool stop = slot >= 0 && value == 0;
  auto existing = std::find_if(pending_writes_.begin(), pending_writes_.end(),
                               [&](const PendingWrite &p) { return p.key == key; });
  if (existing != pending_writes_.end() && existing->stop) {
    // Do not supersede an unconfirmed OFF, even through a raw API call.
    if (!stop) ESP_LOGW(TAG, "Waiting for confirmed OFF on 0x%04X", reg);
    return stop;
  }
  if (stop) {
    bus_.cancel_activations(1U << slot);
    delay_ms = 0;
  }

  const uint32_t ticket = next_ticket();
  const RawFrame frame = build_value_frame(ADDR_BROADCAST, own_addr8_, bank, reg, value);
  PendingWrite next{key, value, one_shot && !stop, stop, {WritePhase::WRITE_TX, ticket}};
  if (!bus_.enqueue_tx(frame, false, next.one_shot ? 0 : 3, delay_ms, ticket, stop)) {
    ESP_LOGE(TAG, "TX rejected for %c:0x%04X", bank == RegBank::BANK_F ? 'F' : 'E', reg);
    if (!stop) return false;
    // Persist the OFF intent even if its dedicated queue was unavailable.
    next.tx = {WritePhase::RETRY_STOP, 0, millis()};
  }
  if (existing == pending_writes_.end()) pending_writes_.push_back(next);
  else *existing = next;
#ifdef USE_SWITCH
  for (auto *sw : switches_) {
    if (sw && sw->max_on_time_ms() && sw->bank() == bank && sw->reg() == reg && value != sw->off_val())
      sw->arm_deadman(millis());
  }
#endif
  return true;
}

void StiebelWWKI2CComponent::emergency_stop_handtests() {
  ESP_LOGW(TAG, "EMERGENCY STOP: turning OFF all relay handtests, Notbetrieb & Bench-Test and locking expert access!");
  // Revoke all queued activations before the worker can start another
  // relay while we are submitting the four individual OFF requests.
  bus_.cancel_activations(0x0F);
  set_bench_test_mode(false);
  for (const auto reg : STOP_REGS) {
    if (!write_register(RegBank::BANK_E, reg, 0))
      ESP_LOGE(TAG, "Cannot request stop for 0x%04X in passive mode", reg);
  }
#ifdef USE_SWITCH
  for (auto *sw : switches_) {
    if (sw != nullptr && sw->is_bench_test()) {
      sw->publish_state(false);
    }
  }
#endif
  set_expert_unlocked(false);
}

static uint8_t days_in_month(uint16_t year, uint8_t month);

void StiebelWWKI2CComponent::sync_rtc_time(uint16_t year, uint8_t month, uint8_t day,
                                          uint8_t hour, uint8_t minute, uint8_t second, bool force) {
  if (listen_only_ || last_aa02_rx_ms_ == 0) {
    ESP_LOGW(TAG, "Skipping RTC sync (listen_only=%d, bus_seen=%d)", listen_only_ ? 1 : 0, last_aa02_rx_ms_ != 0 ? 1 : 0);
    return;
  }
  if (year < 2024 || year > 2099 || month < 1 || month > 12 || day < 1 || day > days_in_month(year, month) ||
      hour > 23 || minute > 59 || second > 59) {
    ESP_LOGW(TAG, "Skipping RTC sync: invalid date/time %04u-%02u-%02u %02u:%02u:%02u",
             year, month, day, hour, minute, second);
    return;
  }

  uint16_t cur_yr = 0, cur_mo = 0, cur_dy = 0, cur_hr = 0, cur_mn = 0;
  uint16_t cur_sec = 0;
  bool has_cur = !rtc_sample_.mask && get_cached_register(RegBank::BANK_E, REG_RTC_SEC, cur_sec) &&
                 get_cached_register(RegBank::BANK_E, REG_RTC_YEAR, cur_yr) &&
                 get_cached_register(RegBank::BANK_E, REG_RTC_MONTH, cur_mo) &&
                 get_cached_register(RegBank::BANK_E, REG_RTC_DAY, cur_dy) &&
                 get_cached_register(RegBank::BANK_E, REG_RTC_HOUR, cur_hr) &&
                 get_cached_register(RegBank::BANK_E, REG_RTC_MIN, cur_mn);
  if (!force && has_cur) {
    int cur_total_min = static_cast<int>(cur_hr) * 60 + static_cast<int>(cur_mn);
    int new_total_min = static_cast<int>(hour) * 60 + static_cast<int>(minute);
    int drift_min = std::abs(cur_total_min - new_total_min);
    if (cur_yr == year && cur_mo == month && cur_dy == day && drift_min <= 1) {
      ESP_LOGI(TAG, "Boiler RTC already in sync (%04u-%02u-%02u %02u:%02u, drift=%d min)",
               cur_yr, cur_mo, cur_dy, cur_hr, cur_mn, drift_min);
      return;
    }
  }

  ESP_LOGI(TAG, "Syncing boiler RTC -> %04u-%02u-%02u %02u:%02u:%02u (force=%s)",
           year, month, day, hour, minute, second, force ? "true" : "false");
  WriteBatch batch{6, {}, {year, month, day, hour, minute, second}};
  std::copy_n(RTC_FIELDS, batch.count, batch.regs);
  start_batch(rtc_update_, batch);
}

void StiebelWWKI2CComponent::set_expert_unlocked(bool unlocked) {
  expert_unlocked_ = unlocked;
  if (unlocked) {
    expert_unlock_until_ms_ = millis() + EXPERT_UNLOCK_DURATION_MS;
    ESP_LOGW(TAG, "EXPERT WRITE ACCESS UNLOCKED for %u s!", static_cast<unsigned>(EXPERT_UNLOCK_DURATION_MS / 1000U));
  } else {
    expert_unlock_until_ms_ = 0;
    ESP_LOGI(TAG, "Expert write access LOCKED");
  }
#ifdef USE_SWITCH
  if (expert_unlock_sw_ != nullptr && (!expert_unlock_sw_->has_state() || expert_unlock_sw_->state != unlocked)) {
    expert_unlock_sw_->publish_state(unlocked);
  }
#endif
}

static uint8_t days_in_month(uint16_t year, uint8_t month) {
  static constexpr uint8_t DAYS[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) return 0;
  uint8_t d = DAYS[month - 1];
  if (month == 2 && ((year % 4U == 0U && year % 100U != 0U) || (year % 400U == 0U))) {
    d = 29;
  }
  return d;
}

void StiebelWWKI2CComponent::set_weekly_interval(uint8_t day_0_to_6, uint8_t slot_1_to_3,
                                                uint8_t start_h, uint8_t start_m,
                                                uint8_t end_h, uint8_t end_m) {
  if (day_0_to_6 > 6 || slot_1_to_3 < 1 || slot_1_to_3 > 3) {
    ESP_LOGW(TAG, "Invalid weekly interval day/slot: day=%u slot=%u", day_0_to_6, slot_1_to_3);
    return;
  }
  uint16_t reg = static_cast<uint16_t>(0x08B7U + day_0_to_6 * 3U + (slot_1_to_3 - 1U));
  // Explicit clear: 00:00 - 00:00 writes 0x0000
  if (start_h == 0 && start_m == 0 && end_h == 0 && end_m == 0) {
    ESP_LOGI(TAG, "Clearing weekly schedule reg E:0x%04X (day=%u slot=%u) = 0x0000",
             reg, day_0_to_6, slot_1_to_3);
    write_register(RegBank::BANK_E, reg, 0x0000U);
    return;
  }
  if (start_h > 23 || start_m > 59 || end_h > 24 || end_m > 59 || (end_h == 24 && end_m > 0)) {
    ESP_LOGW(TAG, "Rejected invalid weekly interval time: %02u:%02u-%02u:%02u",
             start_h, start_m, end_h, end_m);
    return;
  }
  uint8_t start_q = static_cast<uint8_t>((start_h * 4U) + (start_m / 15U));
  // Map 23:59 -> 24:00 (96) cleanly so HA input_datetime can represent end-of-day
  uint8_t end_q = (end_h == 23 && end_m == 59)
                      ? 96U
                      : static_cast<uint8_t>((end_h * 4U) + (end_m / 15U));
  if (start_q >= end_q || end_q > 96U) {
    ESP_LOGW(TAG, "Rejected weekly interval (start >= end after 15-min quantization: %02u:%02u-%02u:%02u; use 00:00-00:00 to clear)",
             start_h, start_m, end_h, end_m);
    return;
  }
  uint16_t raw = static_cast<uint16_t>((static_cast<uint16_t>(start_q) << 8) | end_q);
  ESP_LOGI(TAG, "Setting weekly schedule reg E:0x%04X (day=%u slot=%u) = 0x%04X (%02u:%02u-%02u:%02u)",
           reg, day_0_to_6, slot_1_to_3, raw, start_q / 4U, (start_q % 4U) * 15U, end_q / 4U, (end_q % 4U) * 15U);
  write_register(RegBank::BANK_E, reg, raw);
}

void StiebelWWKI2CComponent::set_holiday_window(uint16_t s_yr, uint8_t s_mo, uint8_t s_dy, uint8_t s_hr,
                                               uint16_t e_yr, uint8_t e_mo, uint8_t e_dy, uint8_t e_hr) {
  if (listen_only_ || last_aa02_rx_ms_ == 0) return;
  if (s_yr < 2015 || s_yr > 2099 || e_yr < 2015 || e_yr > 2099 ||
      s_mo < 1 || s_mo > 12 || e_mo < 1 || e_mo > 12 ||
      s_dy < 1 || s_dy > days_in_month(s_yr, s_mo) ||
      e_dy < 1 || e_dy > days_in_month(e_yr, e_mo) || s_hr > 23 || e_hr > 23) {
    ESP_LOGW(TAG, "Rejected invalid holiday calendar date: %04u-%02u-%02u %02u:00 -> %04u-%02u-%02u %02u:00",
             s_yr, s_mo, s_dy, s_hr, e_yr, e_mo, e_dy, e_hr);
    return;
  }
  uint64_t s_key = (static_cast<uint64_t>(s_yr) << 24) | (static_cast<uint64_t>(s_mo) << 16) |
                   (static_cast<uint64_t>(s_dy) << 8) | static_cast<uint64_t>(s_hr);
  uint64_t e_key = (static_cast<uint64_t>(e_yr) << 24) | (static_cast<uint64_t>(e_mo) << 16) |
                   (static_cast<uint64_t>(e_dy) << 8) | static_cast<uint64_t>(e_hr);
  if (s_key >= e_key) {
    ESP_LOGW(TAG, "Rejected holiday window (start >= end): %04u-%02u-%02u %02u:00 -> %04u-%02u-%02u %02u:00",
             s_yr, s_mo, s_dy, s_hr, e_yr, e_mo, e_dy, e_hr);
    return;
  }
  ESP_LOGI(TAG, "Setting holiday window: %04u-%02u-%02u %02u:00 -> %04u-%02u-%02u %02u:00",
           s_yr, s_mo, s_dy, s_hr, e_yr, e_mo, e_dy, e_hr);
  WriteBatch batch{8, {}, {s_yr, s_mo, s_dy, s_hr, e_yr, e_mo, e_dy, e_hr}};
  std::copy_n(HOLIDAY_FIELDS, batch.count, batch.regs);
  start_batch(holiday_update_, batch);
}

void StiebelWWKI2CComponent::refresh_error_timestamps() {
  for (uint16_t s = 0; s < 10; s++) {
    uint16_t base = static_cast<uint16_t>(0xF80C + s * 7);
    uint16_t code = 0;
    if (get_cached_register(RegBank::BANK_E, static_cast<uint16_t>(base + 6), code) && code != 0) {
      invalidate_timestamp(base);
      for (uint16_t r = base; r <= static_cast<uint16_t>(base + 4); r++) {
        enqueue_poll_unique(RegBank::BANK_E, r);
      }
    }
  }
}

void StiebelWWKI2CComponent::trigger_full_refresh() {
  if (listen_only_) return;
  ESP_LOGI(TAG, "Queueing full refresh of %u registers + error timestamps + RTC",
           static_cast<unsigned>(poll_targets_.size()));
  pending_poll_queue_.clear();
  for (auto &sample : runtime_samples_) sample.reset();
  holiday_sample_.reset();
  rtc_sample_.reset();
  for (const auto &item : poll_targets_) {
    enqueue_poll_unique(item.bank, item.reg);
  }
  refresh_error_timestamps();
  // Also trigger RTC batch read (E4 frame)
  bus_.enqueue_tx(build_batch_read_frame(ADDR_AA02, own_addr8_, RTC_FIELDS, 6), false, 2);
}

void StiebelWWKI2CComponent::set_bench_test_mode(bool enabled) {
  bus_.set_bench_test_ignore_nack(enabled);
  ESP_LOGW(TAG, "Bench-Test Mode (ignore NACK) %s", enabled ? "ENABLED" : "DISABLED");
}

void StiebelWWKI2CComponent::send_bench_test_burst() {
  if (listen_only_) return;
  ESP_LOGI(TAG, "Sending Bench-Test I2C burst (Beacon + 0xFBC7 + E2 0x0817) @ 15.625 kHz");
  RawFrame f1 = build_beacon_frame(own_addr8_);
  RawFrame f2 = build_value_frame(ADDR_BROADCAST, own_addr8_, RegBank::BANK_E, REG_GATEWAY_ONLINE, 0x0001);
  RawFrame f3 = build_read_frame(ADDR_AA02, own_addr8_, RegBank::BANK_E, 0x0817);
  ESP_LOGI(TAG, "  [1] %s", format_frame_hex(f1).c_str());
  ESP_LOGI(TAG, "  [2] %s", format_frame_hex(f2).c_str());
  ESP_LOGI(TAG, "  [3] %s", format_frame_hex(f3).c_str());
  bus_.enqueue_tx(f1, false, 0, 0);
  bus_.enqueue_tx(f2, false, 0, 20);
  bus_.enqueue_tx(f3, false, 0, 40);
}

void StiebelWWKI2CComponent::loop() {
  const uint32_t now = millis();
  if (last_loop_ms_ != 0) {
    uint32_t gap = now - last_loop_ms_;
    if (gap > max_loop_gap_ms_) max_loop_gap_ms_ = gap;
  }
  last_loop_ms_ = now;

  // 0) Auto-relock expert write access after 60 s + dead-man auto-off on critical relay handtests
  if (expert_unlocked_ && static_cast<int32_t>(now - expert_unlock_until_ms_) >= 0) {
    ESP_LOGI(TAG, "Expert write access auto-locked after 60 s");
    set_expert_unlocked(false);
  }
#ifdef USE_SWITCH
  for (auto *sw : switches_) {
    if (sw != nullptr) {
      sw->check_deadman(now);
    }
  }
#endif

  // TX and RX use separate bounded queues. Check completions after popping
  // each frame too, in case the worker just finished a request and its reply.
  process_completions();
  RawFrame frame{};
  for (unsigned i = 0; i < 32 && bus_.pop_rx(frame); ++i) {
    process_completions();
    handle_rx_frame(frame);
  }

  const uint32_t after_rx = millis();
  // 2) AA09 boot announcement, periodic keepalives, paced polling, write confirmations
  process_pending_writes(after_rx);
  process_batch(rtc_update_, after_rx);
  process_batch(holiday_update_, after_rx);
  process_wlan_status(after_rx);
  process_boot_handshake(after_rx);
  process_keepalives(after_rx);
  process_polling(after_rx);

  // 3) Update bus online & diagnostic sensors every 5 s
  if ((now - last_diag_ms_) >= 5000) {
    last_diag_ms_ = now;
    update_diagnostics();
  }
}

void StiebelWWKI2CComponent::handle_rx_frame(const RawFrame &frame) {
  if (frame.len < 3) return;
  const uint8_t cmd = frame.data[0];
  const uint8_t src = frame.data[1];

  if (log_raw_frames_) {
    ESP_LOGD(TAG, "RX %s", format_frame_hex(frame).c_str());
  }

  if (src == ADDR_AA02) {
    last_aa02_rx_ms_ = millis();
  }

  // Boot handshake confirmed ONLY on explicit E0 20 FD EC ACK from AA02
  if (src == ADDR_AA02 && frame.dst8 == own_addr8_) {
    if (cmd == CMD_E_ACK && frame.len == 5 && read_be16(&frame.data[2]) == REG_HANDSHAKE_SYNC) {
      if (!boot_acked_) {
        ESP_LOGI(TAG, "AA02 boot handshake confirmed (E0 20 FD EC)!");
        boot_acked_ = true;
        boot_acked_ms_ = millis();
      }
    }
  }

  // Decode Bank-E single value (broadcast or unicast)
  if (cmd == CMD_E_VALUE && frame.len == 7) {
    uint16_t reg = read_be16(&frame.data[2]);
    uint16_t val = read_be16(&frame.data[4]);
    // Track coldboot catalog/subscription bursts (FDF2/FDF3/FDF6/FDF7) so initial polling waits
    // until AA02 finishes its coldboot dump, and stop post-boot 1 Hz beacons once catalog starts.
    if (src == ADDR_AA02 &&
        (reg == REG_CATALOG_BANK_E || reg == REG_CATALOG_BANK_F ||
         reg == REG_SUBSCRIBE_BANK_E || reg == REG_SUBSCRIBE_BANK_F)) {
      last_catalog_rx_ms_ = millis();
      seen_catalog_rx_ = true;
      return;
    }
    if (reg != REG_HANDSHAKE_SYNC) {
      handle_register_update(RegBank::BANK_E, reg, val, frame);
    }
    return;
  }

  // Decode Bank-F single value (broadcast or unicast)
  if (cmd == CMD_F_VALUE && frame.len == 7) {
    uint16_t reg = read_be16(&frame.data[2]);
    uint16_t val = read_be16(&frame.data[4]);
    handle_register_update(RegBank::BANK_F, reg, val, frame);
    return;
  }

  if (valid_batch_value(frame) && (src == ADDR_AA02 || src == ADDR_AA06)) {
    // A batch represents a new sample. Apply error codes before timestamps
    // even if AA02 sent the timestamp fields first.
    bool reset_runtime[3]{};
    bool reset_error[10]{};
    for (unsigned i = 0; src == ADDR_AA02 && i < frame.data[2]; ++i) {
      const auto *p = frame.data + 3 + 4 * i;
      const uint16_t reg = read_be16(p);
      if (field_index(RTC_FIELDS, reg) >= 0) rtc_sample_.reset();
      if (field_index(HOLIDAY_FIELDS, reg) >= 0) holiday_sample_.reset();
      if (reg >= 0x0862 && reg <= 0x0867) reset_runtime[(reg - 0x0862) / 2] = true;
      if (reg >= 0xF80C && reg <= 0xF851 && (reg - 0xF80C) % 7 < 5)
        reset_error[(reg - 0xF80C) / 7] = true;
    }
    for (int i = 0; i < 3; ++i)
      if (reset_runtime[i]) runtime_samples_[i].reset();
    for (int i = 0; i < 10; ++i)
      if (reset_error[i]) invalidate_timestamp(static_cast<uint16_t>(0xF80C + 7 * i));
    for (int pass = 0; pass < 2; ++pass) {
      for (unsigned i = 0; i < frame.data[2]; ++i) {
        const auto *p = frame.data + 3 + 4 * i;
        const uint16_t reg = read_be16(p);
        const bool code = reg >= 0xF80C && reg <= 0xF851 && (reg - 0xF80C) % 7 == 6;
        if (code == (pass == 0))
          handle_register_update(RegBank::BANK_E, reg, read_be16(p + 2), frame);
      }
    }
    if (src == ADDR_AA02 && frame.dst8 == own_addr8_) {
      verify_batch(rtc_update_, frame);
      verify_batch(holiday_update_, frame);
    }
  }
}

void StiebelWWKI2CComponent::handle_register_update(RegBank bank, uint16_t reg,
                                                      uint16_t raw_val, const RawFrame &frame) {
  const uint8_t src = frame.data[1];
  // Only accept authoritative updates from AA02 (0x20) or AA06 (0x28 for knob registers 0x2033/0x2037)
  if (src != ADDR_AA02 && src != ADDR_AA06) {
    return;
  }

  // Only AA02 is authoritative for timed switches and grouped measurements.
  if (src != ADDR_AA02 && (stop_slot(bank, reg) >= 0 ||
      (bank == RegBank::BANK_E && ((reg >= 0x0862 && reg <= 0x0867) ||
       (reg >= 0xF80C && reg <= 0xF851) || field_index(RTC_FIELDS, reg) >= 0 ||
       field_index(HOLIDAY_FIELDS, reg) >= 0)))) return;
  const uint32_t now = millis();
  uint16_t prev_val = 0;
  RegKey cache_key{bank, reg};
  auto cit = reg_cache_.find(cache_key);
  bool had_prev = (cit != reg_cache_.end() && cit->second.valid);
  if (had_prev) {
    prev_val = cit->second.raw;
    cit->second = CachedReg{raw_val, now, true};
  } else if (reg_cache_.size() < MAX_REG_CACHE_SIZE) {
    reg_cache_[cache_key] = CachedReg{raw_val, now, true};
  } else if (!reg_cache_full_warned_) {
    reg_cache_full_warned_ = true;
    ESP_LOGW(TAG, "Register cache reached limit (%u entries) — ignoring uncached new register %c:0x%04X",
             static_cast<unsigned>(MAX_REG_CACHE_SIZE), bank == RegBank::BANK_F ? 'F' : 'E', reg);
  }

  if (src == ADDR_AA02 && frame.data[0] != CMD_E_BATCH_VALUE &&
      (frame.dst8 == own_addr8_ || frame.dst8 == ADDR_BROADCAST))
    observe_response(cache_key, raw_val, frame);

  // Log discrete AA02 state/relay changes (skipping 1s noisy analog streams) for live diagnostics
  if (src == ADDR_AA02 && had_prev && raw_val != prev_val) {
    bool is_noisy_analog = (bank == RegBank::BANK_E) && (
        reg == 0x30DF || reg == 0x30E0 || reg == 0x30E2 || reg == 0x30E5 ||
        reg == 0x30EE || reg == 0x30EF || reg == 0x30F0 || reg == 0x30F1 ||
        reg == 0x30F2 || reg == 0x033E || reg == 0x0340 ||
        reg == 0x0817 || reg == 0x0828 || reg == 0x0837 || reg == 0x0838 ||
        reg == 0x0841 || reg == 0x0873 || reg == 0x08E5 || reg == 0x090D ||
        reg == 0x090E || reg == 0x092A || reg == 0xF2FB || reg == 0xF2FD ||
        reg == 0xF2FE || (reg >= 0xF304 && reg <= 0xF306));
    if (!is_noisy_analog) {
      ESP_LOGI(TAG, "Reg change %c:0x%04X: %u (0x%04X) -> %u (0x%04X)",
               bank == RegBank::BANK_F ? 'F' : 'E', reg,
               static_cast<unsigned>(prev_val), static_cast<unsigned>(prev_val),
               static_cast<unsigned>(raw_val), static_cast<unsigned>(raw_val));
    }
  }

  // If any of the 10 error-memory slot codes (0xF80C + s*7 + 6) is non-zero and new/changed
  // (or its timestamp has not been fetched yet), fetch its 5 timestamp registers (+0..+4) once.
  if (bank == RegBank::BANK_E && reg >= 0xF80C && reg <= 0xF851) {
    uint16_t rel = reg - 0xF80C;
    if ((rel % 7) == 6 && raw_val != 0) {
      uint16_t base = static_cast<uint16_t>(reg - 6);
      uint16_t cached = 0;
      bool complete = error_samples_[rel / 7].mask == 0;
      for (uint16_t i = 0; i < 5 && complete; ++i)
        complete = get_cached_register(RegBank::BANK_E, base + i, cached);
      if (!had_prev || prev_val != raw_val || !complete) {
        invalidate_timestamp(base);
        for (uint16_t r = base; r <= static_cast<uint16_t>(base + 4); r++) {
          enqueue_poll_unique(RegBank::BANK_E, r);
        }
      }
    }
  }

#ifdef USE_SENSOR
  for (const auto &b : sensor_bindings_) {
    if (b.bank == bank && b.reg == reg && b.sensor != nullptr) {
      float val = b.is_signed ? static_cast<float>(static_cast<int16_t>(raw_val)) * b.scale
                              : static_cast<float>(raw_val) * b.scale;
      if (!b.sensor->has_state() || std::fabs(b.sensor->state - val) > 1e-4f) {
        b.sensor->publish_state(val);
      }
    }
  }
#endif

#ifdef USE_BINARY_SENSOR
  for (const auto &b : binary_sensor_bindings_) {
    if (b.bank == bank && b.reg == reg && b.sensor != nullptr) {
      bool st = (raw_val & b.bitmask) != 0;
      if (!b.sensor->has_state() || b.sensor->state != st) {
        b.sensor->publish_state(st);
      }
    }
  }
#endif

#ifdef USE_NUMBER
  for (auto *num : numbers_) {
    if (num != nullptr && num->bank() == bank && num->reg() == reg) {
      num->on_register_value(raw_val);
    }
  }
#endif

#ifdef USE_SWITCH
  for (auto *sw : switches_) {
    if (sw != nullptr && !sw->is_bench_test() && sw->bank() == bank && sw->reg() == reg) {
      if (sw->max_on_time_ms() || stop_slot(bank, reg) >= 0) {
        if (src != ADDR_AA02) continue;
        if (raw_val == sw->off_val() &&
            ((frame.dst8 != own_addr8_ && frame.dst8 != ADDR_BROADCAST) ||
             !sw->accepts_off(frame.ts_ms) ||
             std::any_of(pending_writes_.begin(), pending_writes_.end(),
                         [&](const PendingWrite &p) { return p.key == cache_key; }))) continue;
      }
      sw->on_register_value(raw_val);
    }
  }
#endif

#ifdef USE_SELECT
  for (auto *sel : selects_) {
    if (sel != nullptr && sel->bank() == bank && sel->reg() == reg) {
      sel->on_register_value(raw_val);
    }
  }
#endif

  if (bank == RegBank::BANK_E) {
    if (reg >= 0x0862 && reg <= 0x0867) {
      unsigned pair = (reg - 0x0862) / 2;
      if (!runtime_samples_[pair].observe(reg & 1U, 2, frame.ts_ms)) return;
    }
    int rtc = field_index(RTC_FIELDS, reg);
    if (rtc >= 0 && (!rtc_sample_.observe(rtc, 6, frame.ts_ms) ||
                     rtc_update_.tx.phase != WritePhase::IDLE)) return;
    int holiday = field_index(HOLIDAY_FIELDS, reg);
    if (holiday >= 0 && (!holiday_sample_.observe(holiday, 8, frame.ts_ms) ||
                         holiday_update_.tx.phase != WritePhase::IDLE)) return;
    if (reg >= 0xF80C && reg <= 0xF851) {
      unsigned rel = reg - 0xF80C;
      if (rel % 7 < 5 && !error_samples_[rel / 7].observe(rel % 7, 5, frame.ts_ms)) return;
    }
  }
  update_derived_entities(bank, reg);
}

void StiebelWWKI2CComponent::update_derived_entities(RegBank bank, uint16_t reg) {
#ifdef USE_SENSOR
  if (bank == RegBank::BANK_E) {
    uint16_t h = 0, d = 0;
    if (sens_comp_hours_ != nullptr && (reg == 0x0862 || reg == 0x0863) &&
        get_cached_register(RegBank::BANK_E, 0x0862, h) &&
        get_cached_register(RegBank::BANK_E, 0x0863, d)) {
      float total = static_cast<float>(d) * 24.0f + static_cast<float>(h);
      if (!sens_comp_hours_->has_state() || std::fabs(sens_comp_hours_->state - total) > 0.1f) {
        sens_comp_hours_->publish_state(total);
      }
    }
    if (sens_heater_hours_ != nullptr && (reg == 0x0864 || reg == 0x0865) &&
        get_cached_register(RegBank::BANK_E, 0x0864, h) &&
        get_cached_register(RegBank::BANK_E, 0x0865, d)) {
      float total = static_cast<float>(d) * 24.0f + static_cast<float>(h);
      if (!sens_heater_hours_->has_state() || std::fabs(sens_heater_hours_->state - total) > 0.1f) {
        sens_heater_hours_->publish_state(total);
      }
    }
    if (sens_fan_hours_ != nullptr && (reg == 0x0866 || reg == 0x0867) &&
        get_cached_register(RegBank::BANK_E, 0x0866, h) &&
        get_cached_register(RegBank::BANK_E, 0x0867, d)) {
      float total = static_cast<float>(d) * 24.0f + static_cast<float>(h);
      if (!sens_fan_hours_->has_state() || std::fabs(sens_fan_hours_->state - total) > 0.1f) {
        sens_fan_hours_->publish_state(total);
      }
    }
  }
#endif

#ifdef USE_TEXT_SENSOR
  if (tsens_op_mode_ != nullptr && bank == RegBank::BANK_E && (reg == 0x08F7 || reg == 0x08F8)) {
    uint16_t op = 0, ec = 0;
    if (get_cached_register(RegBank::BANK_E, 0x08F7, op)) {
      std::string text = operation_mode_to_str(op);
      if (get_cached_register(RegBank::BANK_E, 0x08F8, ec) && (ec == 1 || ec == 2)) {
        text += " (";
        text += eco_comfort_mode_to_str(ec);
        text += ")";
      }
      if (!tsens_op_mode_->has_state() || tsens_op_mode_->state != text) {
        tsens_op_mode_->publish_state(text);
      }
    }
  }

  if (tsens_rotary_knob_ != nullptr && bank == RegBank::BANK_E && (reg == 0x2033 || reg == 0x2037)) {
    uint16_t r33 = 0, r37 = 0;
    bool has33 = get_cached_register(RegBank::BANK_E, 0x2033, r33);
    bool has37 = get_cached_register(RegBank::BANK_E, 0x2037, r37);
    if (has33 || has37) {
      std::string text = rotary_knob_to_str(has33 ? r33 : 0xFFFF, has37 ? r37 : 0xFFFF);
      if (!tsens_rotary_knob_->has_state() || tsens_rotary_knob_->state != text) {
        tsens_rotary_knob_->publish_state(text);
      }
    }
  }

  if (tsens_led_status_ != nullptr && bank == RegBank::BANK_E && (reg == 0x2034 || reg == 0x2035)) {
    uint16_t r34 = 0, r35 = 0;
    if (get_cached_register(RegBank::BANK_E, 0x2034, r34)) {
      get_cached_register(RegBank::BANK_E, 0x2035, r35);
      std::string text = led_status_to_str(r34, r35);
      if (!tsens_led_status_->has_state() || tsens_led_status_->state != text) {
        tsens_led_status_->publish_state(text);
      }
    }
  }

  if ((tsens_last_error_ != nullptr || tsens_error_history_ != nullptr) &&
      bank == RegBank::BANK_E && reg >= 0xF80C && reg <= 0xF851) {
    bool all_ready = true;
    int best_slot = -1;
    uint16_t best_code = 0;
    uint16_t best_yr = 0, best_mo = 0, best_dy = 0, best_hr = 0, best_mn = 0;
    uint64_t best_key = 0;
    std::string history_compact;

    for (uint16_t s = 0; s < 10; s++) {
      uint16_t base = static_cast<uint16_t>(0xF80C + s * 7);
      uint16_t code = 0;
      if (!get_cached_register(RegBank::BANK_E, static_cast<uint16_t>(base + 6), code)) {
        all_ready = false;
        break;
      }
      if (code == 0) continue;
      if (error_samples_[s].mask) {
        all_ready = false;
        break;
      }

      uint16_t mn = 0, hr = 0, dy = 0, mo = 0, yr = 0;
      if (!get_cached_register(RegBank::BANK_E, base, mn) ||
          !get_cached_register(RegBank::BANK_E, static_cast<uint16_t>(base + 1), hr) ||
          !get_cached_register(RegBank::BANK_E, static_cast<uint16_t>(base + 2), dy) ||
          !get_cached_register(RegBank::BANK_E, static_cast<uint16_t>(base + 3), mo) ||
          !get_cached_register(RegBank::BANK_E, static_cast<uint16_t>(base + 4), yr)) {
        all_ready = false;
        break;
      }

      char item[40];
      std::snprintf(item, sizeof(item), "%u:%02u%02u%02u%02u%02u:%u",
                    static_cast<unsigned>(s + 1),
                    static_cast<unsigned>(yr % 100U), static_cast<unsigned>(mo),
                    static_cast<unsigned>(dy), static_cast<unsigned>(hr),
                    static_cast<unsigned>(mn), static_cast<unsigned>(code));
      if (!history_compact.empty()) history_compact += ';';
      history_compact += item;

      uint64_t ts_key = (static_cast<uint64_t>(yr) << 32) |
                        (static_cast<uint64_t>(mo) << 24) |
                        (static_cast<uint64_t>(dy) << 16) |
                        (static_cast<uint64_t>(hr) << 10) |
                        (static_cast<uint64_t>(mn) << 4) |
                        static_cast<uint64_t>(s);
      if (best_slot < 0 || ts_key >= best_key) {
        best_slot = static_cast<int>(s);
        best_code = code;
        best_yr = yr;
        best_mo = mo;
        best_dy = dy;
        best_hr = hr;
        best_mn = mn;
        best_key = ts_key;
      }
    }

    if (all_ready) {
      if (tsens_last_error_ != nullptr) {
        std::string text;
        if (best_slot < 0) {
          text = "Kein Fehler";
        } else {
          char buf[64];
          std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u — ",
                        static_cast<unsigned>(best_yr), static_cast<unsigned>(best_mo),
                        static_cast<unsigned>(best_dy), static_cast<unsigned>(best_hr),
                        static_cast<unsigned>(best_mn));
          char slot_buf[20];
          std::snprintf(slot_buf, sizeof(slot_buf), " (Slot %d)", best_slot + 1);
          text = std::string(buf) + alarm_code_to_str(best_code) + slot_buf;
        }
        if (!tsens_last_error_->has_state() || tsens_last_error_->state != text) {
          tsens_last_error_->publish_state(text);
        }
      }
      if (tsens_error_history_ != nullptr) {
        std::string hist = history_compact.empty() ? "Leer" : history_compact;
        if (!tsens_error_history_->has_state() || tsens_error_history_->state != hist) {
          tsens_error_history_->publish_state(hist);
        }
      }
    }
  }

  if (tsens_rtc_time_ != nullptr && bank == RegBank::BANK_E &&
      (reg == REG_RTC_SEC || reg == REG_RTC_MIN || reg == REG_RTC_HOUR ||
       reg == REG_RTC_DAY || reg == REG_RTC_MONTH || reg == REG_RTC_YEAR)) {
    uint16_t yr = 0, mo = 0, dy = 0, hr = 0, mn = 0, sc = 0;
    if (get_cached_register(RegBank::BANK_E, REG_RTC_YEAR, yr) &&
        get_cached_register(RegBank::BANK_E, REG_RTC_MONTH, mo) &&
        get_cached_register(RegBank::BANK_E, REG_RTC_DAY, dy) &&
        get_cached_register(RegBank::BANK_E, REG_RTC_HOUR, hr) &&
        get_cached_register(RegBank::BANK_E, REG_RTC_MIN, mn) &&
        get_cached_register(RegBank::BANK_E, REG_RTC_SEC, sc)) {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u",
                    static_cast<unsigned>(yr), static_cast<unsigned>(mo),
                    static_cast<unsigned>(dy), static_cast<unsigned>(hr),
                    static_cast<unsigned>(mn), static_cast<unsigned>(sc));
      if (!tsens_rtc_time_->has_state() || tsens_rtc_time_->state != buf)
        tsens_rtc_time_->publish_state(std::string(buf));
    }
  }

  if (tsens_fw_version_ != nullptr &&
      ((bank == RegBank::BANK_E && reg == 0xF231) ||
       (bank == RegBank::BANK_F && (reg == 0xF000 || reg == 0xF001)))) {
    uint16_t packed = 0;
    if (get_cached_register(RegBank::BANK_E, 0xF231, packed)) {
      uint8_t maj = (packed >> 12) & 0x0F;
      uint8_t min = (packed >> 8) & 0x0F;
      uint8_t rev = packed & 0xFF;
      uint16_t p0 = 0, p1 = 0;
      char buf[64];
      if (get_cached_register(RegBank::BANK_F, 0xF000, p0) &&
          get_cached_register(RegBank::BANK_F, 0xF001, p1)) {
        uint32_t pid = (static_cast<uint32_t>(p0) << 16) | p1;
        std::snprintf(buf, sizeof(buf), "AA02 SW %u.%u.%02u (PID %lu)",
                      maj, min, rev, static_cast<unsigned long>(pid));
      } else {
        std::snprintf(buf, sizeof(buf), "AA02 SW %u.%u.%02u", maj, min, rev);
      }
      std::string text(buf);
      if (!tsens_fw_version_->has_state() || tsens_fw_version_->state != text) {
        tsens_fw_version_->publish_state(text);
      }
    }
  }

  if (tsens_sg_ready_ != nullptr && bank == RegBank::BANK_E && reg == 0x0906) {
    uint16_t v = 0;
    if (get_cached_register(RegBank::BANK_E, 0x0906, v)) {
      std::string text;
      switch (v) {
        case 0: text = "Nicht aktiv (Normal)"; break;
        case 1: text = "Frostschutz / EVU-Sperre (SG1)"; break;
        case 2: text = "Wärmespeicherung effizient (SG3 · WP)"; break;
        case 3: text = "Wärmespeicherung ausgewogen (SG4 · WP+Hz)"; break;
        default: {
          char b[32];
          std::snprintf(b, sizeof(b), "SG-Stufe %u", static_cast<unsigned>(v));
          text = b;
          break;
        }
      }
      if (!tsens_sg_ready_->has_state() || tsens_sg_ready_->state != text) {
        tsens_sg_ready_->publish_state(text);
      }
    }
  }

  if (tsens_hygiene_reason_ != nullptr && bank == RegBank::BANK_E && reg == 0x0860) {
    uint16_t v = 0;
    if (get_cached_register(RegBank::BANK_E, 0x0860, v)) {
      std::string text;
      switch (v) {
        case 0: text = "Noch nicht gelaufen"; break;
        case 1: text = "Fertig"; break;
        case 2: text = "Abgebrochen, Zeitlimit erreicht"; break;
        case 3: text = "Abgebrochen, anderes Programm hatte Vorrang"; break;
        default: {
          char b[32];
          std::snprintf(b, sizeof(b), "Status %u", static_cast<unsigned>(v));
          text = b;
          break;
        }
      }
      if (!tsens_hygiene_reason_->has_state() || tsens_hygiene_reason_->state != text) {
        tsens_hygiene_reason_->publish_state(text);
      }
    }
  }

  if (tsens_weekly_sched_ != nullptr && bank == RegBank::BANK_E && reg >= 0x08B7 && reg <= 0x08CB) {
    static const char *const DAYS[7] = {"Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"};
    bool all_cached = true;
    uint16_t vals[21];
    for (uint16_t i = 0; i < 21; i++) {
      if (!get_cached_register(RegBank::BANK_E, static_cast<uint16_t>(0x08B7 + i), vals[i])) {
        all_cached = false;
        break;
      }
    }
    if (all_cached) {
      std::string day_parts[7];
      for (uint8_t d = 0; d < 7; d++) {
        for (uint8_t sl = 0; sl < 3; sl++) {
          uint16_t v = vals[d * 3 + sl];
          if (v == 0) continue;
          uint8_t sq = (v >> 8) & 0xFF;
          uint8_t eq = v & 0xFF;
          char b[24];
          std::snprintf(b, sizeof(b), "%02u:%02u-%02u:%02u",
                        sq / 4U, (sq % 4U) * 15U, eq / 4U, (eq % 4U) * 15U);
          if (!day_parts[d].empty()) day_parts[d] += ',';
          day_parts[d] += b;
        }
        if (day_parts[d].empty()) day_parts[d] = "aus";
      }
      // Group consecutive identical days (e.g. Mo-So:05:45-20:00) so full 3-slot schedules never truncate Sunday
      auto format_grouped = [&](const char *sep) {
        std::string res;
        for (uint8_t d = 0; d < 7;) {
          uint8_t end_d = d;
          while (end_d + 1 < 7 && day_parts[end_d + 1] == day_parts[d]) {
            end_d++;
          }
          if (!res.empty()) res += sep;
          res += DAYS[d];
          if (end_d > d) {
            res += '-';
            res += DAYS[end_d];
          }
          res += ':';
          res += day_parts[d];
          d = static_cast<uint8_t>(end_d + 1);
        }
        return res;
      };
      std::string out = format_grouped(" | ");
      if (out.size() > 250) {
        out = format_grouped("|");
      }
      if (out.size() > 250) {
        // HHMM-HHMM keeps even 21 distinct intervals within 230 bytes.
        for (auto &part : day_parts)
          part.erase(std::remove(part.begin(), part.end(), ':'), part.end());
        out = format_grouped("|");
      }
      if (!tsens_weekly_sched_->has_state() || tsens_weekly_sched_->state != out) {
        tsens_weekly_sched_->publish_state(out);
      }
    }
  }

  if (tsens_holiday_ != nullptr && bank == RegBank::BANK_E && field_index(HOLIDAY_FIELDS, reg) >= 0) {
    uint16_t sy = 0, sm = 0, sd = 0, sh = 0, ey = 0, em = 0, ed = 0, eh = 0;
    if (get_cached_register(RegBank::BANK_E, 0x0922, sy) &&
        get_cached_register(RegBank::BANK_E, 0x0923, sm) &&
        get_cached_register(RegBank::BANK_E, 0x0924, sd) &&
        get_cached_register(RegBank::BANK_E, 0x0925, sh) &&
        get_cached_register(RegBank::BANK_E, 0x091E, ey) &&
        get_cached_register(RegBank::BANK_E, 0x091F, em) &&
        get_cached_register(RegBank::BANK_E, 0x0920, ed) &&
        get_cached_register(RegBank::BANK_E, 0x0921, eh)) {
      char buf[96];
      std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:00 bis %04u-%02u-%02u %02u:00",
                    sy, sm, sd, sh, ey, em, ed, eh);
      std::string text(buf);
      if (!tsens_holiday_->has_state() || tsens_holiday_->state != text) {
        tsens_holiday_->publish_state(text);
      }
    }
  }

  if (tsens_panel_ver_ != nullptr &&
      ((bank == RegBank::BANK_E && reg == 0x2021) ||
       (bank == RegBank::BANK_F && (reg == 0xF002 || reg == 0xF004 || reg == 0xF012)))) {
    uint16_t sw = 0, prod = 0, fac = 0, plant = 0;
    if (get_cached_register(RegBank::BANK_E, 0x2021, sw)) {
      uint8_t maj = (sw >> 12) & 0x0F;
      uint8_t min = (sw >> 8) & 0x0F;
      uint8_t rev = sw & 0xFF;
      bool has_ids = get_cached_register(RegBank::BANK_F, 0xF002, prod) &&
                     get_cached_register(RegBank::BANK_F, 0xF004, fac) &&
                     get_cached_register(RegBank::BANK_F, 0xF012, plant);
      char buf[80];
      if (has_ids) {
        std::snprintf(buf, sizeof(buf), "AA06 SW %u.%u.%02u · Prod %u · Werk %u · Anlage %u",
                      maj, min, rev, prod, fac, plant);
      } else {
        std::snprintf(buf, sizeof(buf), "AA06 SW %u.%u.%02u", maj, min, rev);
      }
      std::string text(buf);
      if (!tsens_panel_ver_->has_state() || tsens_panel_ver_->state != text) {
        tsens_panel_ver_->publish_state(text);
      }
    }
  }
#endif
}

void StiebelWWKI2CComponent::process_boot_handshake(uint32_t now_ms) {
  if (listen_only_) return;
  if ((now_ms - boot_ms_) < 1200) return;  // Wait 1.2s after boot before announcing

  if (!boot_acked_) {
    // Retry indefinitely (every 2 s for first 30 s, then every 10 s) until AA02 sends E0 20 FD EC.
    // On simultaneous power-on, AA02 does not listen until ~7.85 s after power-up.
    uint32_t retry_interval = ((now_ms - boot_ms_) < 30000) ? 2000 : 10000;
    if (last_boot_tx_ms_ == 0 || (now_ms - last_boot_tx_ms_) >= retry_interval) {
      last_boot_tx_ms_ = now_ms;
      boot_attempts_++;
      ESP_LOGI(TAG, "Sending AA09 boot announcement (#%u): C0 Beacon + 0xFDEC=1",
               static_cast<unsigned>(boot_attempts_));
      bus_.enqueue_tx(build_beacon_frame(own_addr8_), false, 2, 0);
      bus_.enqueue_tx(build_value_frame(ADDR_AA02, own_addr8_, RegBank::BANK_E, REG_HANDSHAKE_SYNC, 0x0001),
                      false, 2, 15);
    }
    return;
  }

  // Cold boot: send 1 Hz C0 Beacons after E0 20 FD EC until
  // AA02 begins FDF2/FDF3 catalog sync (capped at 12 s so warm restarts never spam beacons).
  if (!seen_catalog_rx_ && (now_ms - boot_acked_ms_) < 12000) {
    if (last_boot_beacon_ms_ == 0 || (now_ms - last_boot_beacon_ms_) >= 1000) {
      last_boot_beacon_ms_ = now_ms;
      bus_.enqueue_tx(build_beacon_frame(own_addr8_), false, 2, 0);
    }
  }
}

void StiebelWWKI2CComponent::process_keepalives(uint32_t now_ms) {
  if (listen_only_) return;
  // Don't flood bus during Bench-Test unless connected to AA02
  if (last_aa02_rx_ms_ == 0) return;

  // Periodic Gateway-Online broadcast (E3 32 FB C7 00 01 5D every ~12 s)
  if ((now_ms - last_fbc7_ms_) >= 12000) {
    last_fbc7_ms_ = now_ms;
    bus_.enqueue_tx(build_value_frame(ADDR_BROADCAST, own_addr8_, RegBank::BANK_E, REG_GATEWAY_ONLINE, 0x0001),
                    false, 2);
  }

  // Periodic keepalive read (E2 32 08 28 3A every ~11.5 s)
  if ((now_ms - last_0828_ms_) >= 11500) {
    last_0828_ms_ = now_ms;
    bus_.enqueue_tx(build_read_frame(ADDR_AA02, own_addr8_, RegBank::BANK_E, REG_POLL_KEEPALIVE),
                    false, 2);
  }

  // Periodic RTC batch read (E4 frame every 60 s, deferred during coldboot catalog sync)
  bool catalog_quiet = (last_catalog_rx_ms_ == 0) || ((now_ms - last_catalog_rx_ms_) >= 3000);
  if (catalog_quiet && (last_rtc_poll_ms_ == 0 || (now_ms - last_rtc_poll_ms_) >= 60000)) {
    last_rtc_poll_ms_ = now_ms;
    bus_.enqueue_tx(build_batch_read_frame(ADDR_AA02, own_addr8_, RTC_FIELDS, 6), false, 2);
  }
}

void StiebelWWKI2CComponent::process_polling(uint32_t now_ms) {
  if (listen_only_ || last_aa02_rx_ms_ == 0) return;

  // Wait until coldboot FDF2/FDF3/FDF6/FDF7 sync has been quiet for at least 3 s before polling
  bool catalog_quiet = (last_catalog_rx_ms_ == 0) || ((now_ms - last_catalog_rx_ms_) >= 3000);
  if (!catalog_quiet) return;

  // Queue initial full poll once AA02 contact is established and coldboot catalog sync is idle
  if (!initial_poll_queued_ && (now_ms - boot_ms_) >= 3500) {
    initial_poll_queued_ = true;
    last_full_poll_ms_ = now_ms;
    last_fast_poll_ms_ = now_ms;
    last_err_ts_refresh_ms_ = now_ms;
    trigger_full_refresh();
    return;
  }
  if (!initial_poll_queued_) return;

  // Enqueue fast poll group (deduplicated & bounded)
  if (fast_poll_interval_ms_ > 0 && (now_ms - last_fast_poll_ms_) >= fast_poll_interval_ms_) {
    last_fast_poll_ms_ = now_ms;
    for (const auto &item : poll_targets_) {
      if (item.fast) {
        enqueue_poll_unique(item.bank, item.reg);
      }
    }
  }

  // Enqueue slow periodic poll group (skipping static once-only registers such as FW/PID/error timestamps)
  if (poll_interval_ms_ > 0 && (now_ms - last_full_poll_ms_) >= poll_interval_ms_) {
    last_full_poll_ms_ = now_ms;
    for (auto &sample : runtime_samples_) sample.reset();
    for (const auto &item : poll_targets_) {
      if (!item.once) {
        enqueue_poll_unique(item.bank, item.reg);
      }
    }
  }

  // Periodically refresh timestamps of populated error-memory slots (every 10 min) so
  // ring-buffer overwrites with the same fault code always pick up the new timestamp.
  if ((now_ms - last_err_ts_refresh_ms_) >= ERR_TS_REFRESH_INTERVAL_MS) {
    last_err_ts_refresh_ms_ = now_ms;
    refresh_error_timestamps();
  }

  // Pace outgoing E2/F2 reads gently (1 read every 120 ms) so the 15.625 kHz bus stays relaxed
  if (!pending_poll_queue_.empty() && (now_ms - last_poll_tx_ms_) >= 120) {
    last_poll_tx_ms_ = now_ms;
    RegKey next = pending_poll_queue_.front();
    if (request_read_register(next.bank, next.reg))
      pending_poll_queue_.erase(pending_poll_queue_.begin());
  }
}

void StiebelWWKI2CComponent::invalidate_timestamp(uint16_t base) {
  error_samples_[(base - 0xF80C) / 7].reset();
  for (unsigned i = 0; i < 5; ++i)
    reg_cache_.erase(RegKey{RegBank::BANK_E, static_cast<uint16_t>(base + i)});
}

void StiebelWWKI2CComponent::process_wlan_status(uint32_t now) {
#ifdef USE_WIFI
  const bool connected = wifi::global_wifi_component && wifi::global_wifi_component->is_connected();
  bus_.set_wlan_connected(connected);
  if (!connected) {
    sent_wlan_status_ = false;
    return;
  }
  if (listen_only_ || !boot_acked_ || sent_wlan_status_ || wlan_ticket_ ||
      now - boot_acked_ms_ < 250 || now - last_wlan_attempt_ms_ < 1000) return;
  last_wlan_attempt_ms_ = now;
  const uint32_t ticket = next_ticket();
  const auto status = build_value_frame(ADDR_BROADCAST, own_addr8_, RegBank::BANK_E, REG_WLAN_STATUS, 2);
  if (bus_.enqueue_tx(status, false, 2, 0, ticket)) wlan_ticket_ = ticket;
#else
  (void) now;
#endif
}

void StiebelWWKI2CComponent::process_completions() {
  TxCompletion done{};
  while (bus_.pop_completion(done)) {
    if (done.ticket == wlan_ticket_) {
      sent_wlan_status_ = done.ok;
      wlan_ticket_ = 0;
      continue;
    }
    for (auto *update : {&rtc_update_, &holiday_update_}) {
      if (done.ticket != update->tx.ticket) continue;
      if (!done.ok && update->tx.phase == WritePhase::WRITE_TX) {
        update->write_failed = true;
        ESP_LOGE(TAG, "Group write incomplete at 0x%04X, checking actual values", update->batch.regs[0]);
      } else if (!done.ok) {
        refresh_batch(*update);
        continue;
      }
      update->tx.completed(done);
    }
    for (auto it = pending_raw_reads_.begin(); it != pending_raw_reads_.end(); ++it) {
      if (it->tx.ticket != done.ticket) continue;
      if (done.ok) it->tx.completed(done);
      else pending_raw_reads_.erase(it);
      break;
    }
    for (auto it = pending_writes_.begin(); it != pending_writes_.end(); ++it) {
      if (it->tx.ticket != done.ticket) continue;
#ifdef USE_SWITCH
      if (it->tx.phase == WritePhase::WRITE_TX) {
        for (auto *sw : switches_) {
          if (sw && sw->max_on_time_ms() && sw->bank() == it->key.bank &&
              sw->reg() == it->key.reg && it->value != sw->off_val())
            sw->mark_activation_attempt(done.ts_ms);
        }
      }
#endif
      if (done.ok) {
        it->tx.completed(done);
      } else if (it->stop) {
        it->tx = {WritePhase::RETRY_STOP, 0, done.ts_ms};
      } else {
        ESP_LOGW(TAG, "Write outcome unknown at 0x%04X, no replay", it->key.reg);
        pending_writes_.erase(it);
      }
      break;
    }
  }
}

void StiebelWWKI2CComponent::observe_response(RegKey key, uint16_t value, const RawFrame &frame) {
  // Explicit reads are addressed to AA02. A periodic broadcast is not a raw-read response.
  if (frame.dst8 == own_addr8_) {
    for (auto it = pending_raw_reads_.begin(); it != pending_raw_reads_.end(); ++it) {
      if (!(it->key == key) || !it->tx.accepts(frame) || frame.ts_ms - it->tx.since >= 1200) continue;
      ESP_LOGI(TAG, "Raw read %c:0x%04X = %u (0x%04X, s16=%d)",
               key.bank == RegBank::BANK_F ? 'F' : 'E', key.reg,
               static_cast<unsigned>(value), static_cast<unsigned>(value),
               static_cast<int>(static_cast<int16_t>(value)));
      pending_raw_reads_.erase(it);
      break;
    }
  }

  for (auto it = pending_writes_.begin(); it != pending_writes_.end(); ++it) {
    if (!(it->key == key) || !it->tx.accepts(frame)) continue;
    const uint32_t age = frame.ts_ms - it->tx.since;
    const bool readback = it->tx.phase == WritePhase::READBACK;
    if (!readback && (age < 30 || value != it->value)) return;
    if (readback && (age >= 1200 || frame.dst8 != own_addr8_)) return;
    if (value != it->value) {
      ESP_LOGW(TAG, "AA02 readback mismatch at 0x%04X: got %u, expected %u", key.reg, value, it->value);
      if (it->stop) {
        it->tx = {WritePhase::RETRY_STOP, 0, frame.ts_ms};
        return;
      }
    } else {
      ESP_LOGI(TAG, "Write confirmed by AA02 at 0x%04X = %u", key.reg, value);
    }
    pending_writes_.erase(it);
    return;
  }
}

void StiebelWWKI2CComponent::process_pending_writes(uint32_t now) {
  for (auto it = pending_raw_reads_.begin(); it != pending_raw_reads_.end();) {
    if (it->tx.phase == WritePhase::READBACK && now - it->tx.since >= 1200) {
      ESP_LOGW(TAG, "Raw read timed out at 0x%04X", it->key.reg);
      it = pending_raw_reads_.erase(it);
    } else ++it;
  }

  for (auto it = pending_writes_.begin(); it != pending_writes_.end();) {
    auto &tx = it->tx;
    const auto key = it->key;
    const uint32_t elapsed = now - tx.since;
    if (tx.phase == WritePhase::RETRY_STOP && elapsed >= 1000) {
      const auto off = build_value_frame(ADDR_BROADCAST, own_addr8_, key.bank, key.reg, it->value);
      const uint32_t ticket = next_ticket();
      if (bus_.enqueue_tx(off, false, 3, 0, ticket, true))
        tx = {WritePhase::WRITE_TX, ticket};
      else
        tx.since = now;
    } else if (tx.phase == WritePhase::WAIT_ECHO && !it->one_shot && elapsed >= 700) {
      const uint32_t ticket = next_ticket();
      const auto read = build_read_frame(ADDR_AA02, own_addr8_, key.bank, key.reg);
      if (bus_.enqueue_tx(read, false, 2, 0, ticket, it->stop)) {
        tx = {WritePhase::READ_TX, ticket};
      } else if (it->stop) {
        tx = {WritePhase::RETRY_STOP, 0, now};
      } else {
        ESP_LOGW(TAG, "Cannot queue verification for 0x%04X, no replay", key.reg);
        it = pending_writes_.erase(it);
        continue;
      }
    } else if ((tx.phase == WritePhase::READBACK && elapsed >= 1200) ||
               (tx.phase == WritePhase::WAIT_ECHO && it->one_shot && elapsed >= 1500)) {
      // Never replay an ordinary write when the outcome is ambiguous.
      // An outstanding safety OFF is the only persistent desired state.
      if (it->stop) {
        ESP_LOGW(TAG, "OFF still unconfirmed at 0x%04X", key.reg);
        tx = {WritePhase::RETRY_STOP, 0, now};
      } else {
        ESP_LOGW(TAG, "No confirmation at 0x%04X, no replay", key.reg);
        it = pending_writes_.erase(it);
        continue;
      }
    }
    ++it;
  }
}

void StiebelWWKI2CComponent::start_batch(BatchUpdate &update, const WriteBatch &batch) {
  for (const auto &pending : pending_writes_) {
    if (pending.key.bank == RegBank::BANK_E &&
        std::find(batch.regs, batch.regs + batch.count, pending.key.reg) != batch.regs + batch.count) {
      ESP_LOGW(TAG, "Waiting for individual write at 0x%04X, group rejected", pending.key.reg);
      return;
    }
  }
  const uint32_t ticket = next_ticket();
  if (update.tx.phase != WritePhase::IDLE || !bus_.enqueue_batch(batch, ticket)) {
    ESP_LOGE(TAG, "Group at 0x%04X rejected before first write", batch.regs[0]);
    return;
  }
  update = {batch, {WritePhase::WRITE_TX, ticket}, false};
  (&update == &rtc_update_ ? rtc_sample_ : holiday_sample_).reset();
}

void StiebelWWKI2CComponent::process_batch(BatchUpdate &update, uint32_t now) {
  auto &tx = update.tx;
  if (tx.phase == WritePhase::WAIT_ECHO && now - tx.since >= 700) {
    const auto read = build_batch_read_frame(ADDR_AA02, own_addr8_, update.batch.regs, update.batch.count);
    const uint32_t ticket = next_ticket();
    if (bus_.enqueue_tx(read, false, 2, 0, ticket)) {
      tx = {WritePhase::READ_TX, ticket};
      return;
    }
    if (now - tx.since < 3000) return;
  } else if (tx.phase != WritePhase::READBACK || now - tx.since < 2000) {
    return;
  }
  refresh_batch(update);
}

void StiebelWWKI2CComponent::refresh_batch(BatchUpdate &update) {
  ESP_LOGE(TAG, "Group at 0x%04X unverified, requesting refresh", update.batch.regs[0]);
  (&update == &rtc_update_ ? rtc_sample_ : holiday_sample_).reset();
  for (uint8_t i = 0; i < update.batch.count; ++i) {
    const uint16_t reg = update.batch.regs[i];
    reg_cache_.erase(RegKey{RegBank::BANK_E, reg});
    enqueue_poll_unique(RegBank::BANK_E, reg);
  }
  update.tx = {};
}

// RTC writes end with seconds. Allow up to three ticks, carrying through
// month/year boundaries. A wrapped second alone is not a valid rollover.
static bool matches_readback(const WriteBatch &batch, const uint16_t *actual) {
  uint16_t expected[8]{};
  std::copy_n(batch.values, batch.count, expected);
  const unsigned ticks = batch.regs[0] == REG_RTC_YEAR ? 3 : 0;
  for (unsigned i = 0; ; ++i) {
    if (std::equal(expected, expected + batch.count, actual)) return true;
    if (i == ticks) return false;
    if (++expected[5] < 60) continue;
    expected[5] = 0;
    if (++expected[4] < 60) continue;
    expected[4] = 0;
    if (++expected[3] < 24) continue;
    expected[3] = 0;
    if (++expected[2] <= days_in_month(expected[0], expected[1])) continue;
    expected[2] = 1;
    if (++expected[1] <= 12) continue;
    expected[1] = 1;
    ++expected[0];
  }
}

void StiebelWWKI2CComponent::verify_batch(BatchUpdate &update, const RawFrame &frame) {
  const auto &batch = update.batch;
  if (update.tx.phase != WritePhase::READBACK || !update.tx.accepts(frame) ||
      frame.ts_ms - update.tx.since >= 2000 || frame.data[2] != batch.count) return;

  uint16_t actual[8]{};
  for (unsigned i = 0; i < batch.count; ++i) {
    bool found = false;
    for (unsigned j = 0; j < batch.count; ++j) {
      const auto *p = frame.data + 3 + 4 * j;
      if (read_be16(p) != batch.regs[i]) continue;
      actual[i] = read_be16(p + 2);
      found = true;
      break;
    }
    if (!found) return;
  }
  if (update.write_failed || !matches_readback(batch, actual)) {
    ESP_LOGE(TAG, "Group at 0x%04X incomplete or divergent, reporting actual state", batch.regs[0]);
  } else {
    ESP_LOGI(TAG, "Group at 0x%04X verified", batch.regs[0]);
  }
  update.tx = {};
  update_derived_entities(RegBank::BANK_E, batch.regs[0]);
}

void StiebelWWKI2CComponent::update_diagnostics() {
  const uint32_t now = millis();
  bool online = (last_aa02_rx_ms_ != 0) && ((now - last_aa02_rx_ms_) < 25000);

#ifdef USE_BINARY_SENSOR
  if (bsens_bus_online_ != nullptr && (!bsens_bus_online_->has_state() || last_bus_online_state_ != online)) {
    last_bus_online_state_ = online;
    bsens_bus_online_->publish_state(online);
  }
#endif

#ifdef USE_SENSOR
  BusStats st = bus_.get_stats();
  if (sens_rx_frames_ != nullptr) sens_rx_frames_->publish_state(st.rx_frames);
  if (sens_crc_errors_ != nullptr) sens_crc_errors_->publish_state(st.rx_crc_errors);
  if (sens_tx_frames_ != nullptr) sens_tx_frames_->publish_state(st.tx_ok);
  if (sens_tx_retries_ != nullptr) sens_tx_retries_->publish_state(st.tx_retries);
  if (sens_rx_wdg_resets_ != nullptr) sens_rx_wdg_resets_->publish_state(st.rx_watchdog_resets);
  if (sens_rx_overflows_ != nullptr) sens_rx_overflows_->publish_state(st.rx_overflows);
  if (sens_tx_arb_lost_ != nullptr) sens_tx_arb_lost_->publish_state(st.tx_arb_lost);
  if (sens_tx_nacks_ != nullptr) sens_tx_nacks_->publish_state(st.tx_nacks);
  if (sens_tx_dropped_ != nullptr) sens_tx_dropped_->publish_state(st.tx_dropped);
#endif
}

}  // namespace stiebel_wwk_i2c
}  // namespace esphome
