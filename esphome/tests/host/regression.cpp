// Compile as a single C++17 translation unit with -Itests/host.
// The hub and protocol are production code. No ESP-IDF or real bus is used.
#define USE_SWITCH
#define USE_NUMBER
#define USE_SENSOR
#define USE_TEXT_SENSOR
#define USE_WIFI
#include "../../components/stiebel_wwk_i2c/stiebel_wwk_i2c.cpp"

#include <cassert>
#include <deque>
#include <limits>

namespace esphome::stiebel_wwk_i2c {

constexpr RegBank E = RegBank::BANK_E;

struct FakeBus {
  bool ready{true};
  bool reject{false};
  bool reject_stop{false};
  uint8_t cancelled{0};
  std::vector<TxRequest> sent;
  std::deque<TxCompletion> results;
  std::deque<RawFrame> received;
} fake;

bool StiebelI2CMultiMaster::begin(int, int, uint8_t, bool, bool, bool) { return fake.ready; }
void StiebelI2CMultiMaster::set_listen_only(bool v) { listen_only_.store(v); }
void StiebelI2CMultiMaster::cancel_activations(uint8_t mask) { fake.cancelled |= mask; }
BusStats StiebelI2CMultiMaster::get_stats() const { return {}; }

bool StiebelI2CMultiMaster::enqueue_tx(const RawFrame &frame, bool, uint8_t retries,
                                       uint32_t delay, uint32_t ticket, bool priority) {
  assert(!is_listen_only());
  if (priority ? fake.reject_stop : fake.reject) return false;
  fake.sent.push_back({frame, retries, test_ms + delay, ticket});
  return true;
}

bool StiebelI2CMultiMaster::enqueue_batch(const WriteBatch &batch, uint32_t ticket) {
  if (fake.reject) return false;
  TxRequest req{};
  req.ticket = ticket;
  req.batch = batch;
  fake.sent.push_back(req);
  return true;
}

bool StiebelI2CMultiMaster::pop_completion(TxCompletion &out) {
  if (fake.results.empty()) return false;
  out = fake.results.front();
  fake.results.pop_front();
  return true;
}

bool StiebelI2CMultiMaster::pop_rx(RawFrame &out) {
  if (fake.received.empty()) return false;
  ++test_ms;  // A millisecond can elapse between loop entry and RX processing.
  out = fake.received.front();
  fake.received.pop_front();
  return true;
}

struct Hub : StiebelWWKI2CComponent {
  Hub() {
    fake = {};
    test_ms = 5000;
    wifi::global_wifi_component = nullptr;
  }
  using StiebelWWKI2CComponent::handle_rx_frame;
  using StiebelWWKI2CComponent::process_pending_writes;
  using StiebelWWKI2CComponent::process_wlan_status;
  using StiebelWWKI2CComponent::process_batch;
  using StiebelWWKI2CComponent::pending_writes_;
  using StiebelWWKI2CComponent::pending_raw_reads_;
  using StiebelWWKI2CComponent::pending_poll_queue_;
  using StiebelWWKI2CComponent::rtc_update_;
  using StiebelWWKI2CComponent::holiday_update_;
  using StiebelWWKI2CComponent::initial_poll_queued_;
  using StiebelWWKI2CComponent::sent_wlan_status_;
  void finish(uint32_t ticket, bool ok = true, uint32_t first = 10) {
    fake.results.push_back({ticket, test_ms, first, ok});
    process_completions();
  }
  void value(uint16_t reg, uint16_t raw, uint32_t seq = 10,
             uint8_t dest = ADDR_AA09, uint8_t src = ADDR_AA02) {
    RawFrame f = build_value_frame(dest, src, E, reg, raw);
    f.ts_ms = test_ms;
    f.rx_seq = seq;
    handle_rx_frame(f);
  }
};

struct Relay : WWKSwitch {
  using WWKSwitch::write_state;
  bool armed() const { return on_timer_active_; }
};

static void test_emergency_stop() {
  Hub hub;
  hub.set_expert_unlocked(true);
  hub.set_bench_test_mode(true);
  for (auto r : STOP_REGS) assert(hub.write_register(E, r, 1));
  fake.reject = true;
  hub.emergency_stop_handtests();
  assert(!hub.is_expert_unlocked() && fake.cancelled == 15);
  assert(fake.sent.size() == 8 && hub.pending_writes_.size() == 4);
  for (unsigned i = 0; i < 4; ++i) {
    const auto &frame = fake.sent[4 + i].frame;
    assert(read_be16(frame.data + 2) == STOP_REGS[i] && read_be16(frame.data + 4) == 0);
    hub.finish(fake.sent[i].ticket);  // Old ON completion must be ignored.
    assert(hub.pending_writes_[i].stop);
  }
  fake.reject = false;
  assert(!hub.write_register(E, STOP_REGS[0], 1));
  hub.finish(fake.sent[4].ticket, false);
  test_ms += 1000;
  hub.process_pending_writes(test_ms);
  assert(fake.sent.size() == 9 && read_be16(fake.sent.back().frame.data + 4) == 0);
}

static void test_deadman() {
  Hub hub;
  Relay relay;
  const uint16_t reg = STOP_REGS[0];
  relay.configure_register(&hub, E, reg, 1, 0, true, 120000);
  hub.add_register_switch(&relay, true);
  hub.set_expert_unlocked(true);
  relay.write_state(true);
  assert(relay.armed());
  test_ms += 119999;
  assert(hub.write_register(E, reg, 1));
  fake.reject_stop = true;
  relay.check_deadman(++test_ms);
  assert(hub.pending_writes_[0].stop && relay.armed());
  relay.write_state(false);
  hub.value(reg, 0);
  assert(relay.armed());
  fake.reject_stop = false;
  test_ms += 1000;
  hub.process_pending_writes(test_ms);
  hub.finish(fake.sent.back().ticket);
  test_ms += 40;
  hub.value(reg, 0, 9);
  hub.value(reg, 0, 10, ADDR_AA09, ADDR_AA06);
  hub.value(reg, 0, 10, ADDR_AA06);
  assert(relay.armed());
  hub.value(reg, 0);
  assert(!relay.armed() && hub.pending_writes_.empty());

  assert(hub.write_register(E, reg, 1));
  auto old_off = build_value_frame(ADDR_AA09, ADDR_AA02, E, reg, 0);
  old_off.ts_ms = test_ms;
  test_ms += 5;
  hub.finish(fake.sent.back().ticket, false);
  hub.handle_rx_frame(old_off);
  assert(relay.armed());  // An unsuccessful TX may still have reached AA02.
}

static void test_write_lifecycle() {
  Hub hub;
  assert(hub.write_register(E, 0x0815, 500));
  test_ms += 6000;
  hub.value(0x0815, 500);
  hub.process_pending_writes(test_ms);
  assert(fake.sent.size() == 1 && hub.pending_writes_.size() == 1);
  hub.finish(fake.sent.front().ticket);
  test_ms += 700;
  hub.process_pending_writes(test_ms);
  assert(fake.sent.size() == 2 && fake.sent.back().frame.data[0] == CMD_E_READ);
  hub.finish(fake.sent.back().ticket);
  hub.value(0x0815, 501);
  hub.process_pending_writes(test_ms + 4000);
  assert(hub.pending_writes_.empty() && fake.sent.size() == 2);

  for (uint16_t reg : {0x0919, 0x0BBC, 0x085C, 0x091A, 0xFE1C, 0x088A}) {
    assert(hub.write_register(E, reg, 1));
    assert(fake.sent.back().max_retries == 0);
    hub.finish(fake.sent.back().ticket, false);
  }
  hub.process_pending_writes(test_ms + 5000);
  assert(hub.pending_writes_.empty() && fake.sent.size() == 8);
}

static void test_raw_read() {
  Hub hub;
  fake.reject = true;
  assert(!hub.request_read_register(E, 42, true) && hub.pending_raw_reads_.empty());
  fake.reject = false;
  assert(hub.request_read_register(E, 42, true));
  hub.value(42, 1);
  assert(hub.pending_raw_reads_.size() == 1);
  test_ms = UINT32_MAX - 100;
  hub.finish(fake.sent.back().ticket);
  hub.value(42, 1, 9);
  hub.value(42, 1, 10, ADDR_BROADCAST);
  hub.process_pending_writes(test_ms + 1199);
  assert(hub.pending_raw_reads_.size() == 1);
  hub.process_pending_writes(test_ms + 1200);
  assert(hub.pending_raw_reads_.empty());
  assert(hub.request_read_register(E, 42, true));
  hub.finish(fake.sent.back().ticket, false);
  assert(hub.pending_raw_reads_.empty());
  assert(hub.request_read_register(E, 42, true));
  hub.finish(fake.sent.back().ticket);
  hub.value(42, 1);
  assert(hub.pending_raw_reads_.empty());
}

static RawFrame batch_reply(const WriteBatch &batch) {
  RawFrame f{};
  f.dst8 = ADDR_AA09;
  f.ts_ms = test_ms;
  f.rx_seq = 10;
  f.data[0] = CMD_E_BATCH_VALUE;
  f.data[1] = ADDR_AA02;
  f.data[2] = batch.count;
  f.len = 3;
  // Replies may list the fields in a different order.
  for (int i = batch.count - 1; i >= 0; --i) {
    for (auto v : {batch.regs[i], batch.values[i]}) {
      f.data[f.len++] = v >> 8;
      f.data[f.len++] = v & 0xff;
    }
  }
  f.data[f.len] = stiebel_crc8(f.data, f.len);
  ++f.len;
  return f;
}

static void test_batches() {
  Hub hub;
  text_sensor::TextSensor rtc;
  hub.set_rtc_time_text_sensor(&rtc);
  hub.value(1, 0);
  fake.reject = true;
  hub.sync_rtc_time(2026, 12, 31, 23, 59, 59, true);
  assert(fake.sent.empty() && hub.rtc_update_.tx.phase == WritePhase::IDLE);
  fake.reject = false;
  hub.sync_rtc_time(2026, 12, 31, 23, 59, 59, true);
  assert(fake.sent.size() == 1 && fake.sent.front().batch.count == 6);
  assert(!hub.write_register(E, REG_RTC_MIN, 42));
  hub.finish(fake.sent.front().ticket);
  test_ms += 700;
  hub.process_batch(hub.rtc_update_, test_ms);
  assert(fake.sent.size() == 2 && fake.sent.back().frame.data[0] == CMD_E_BATCH_READ);
  hub.finish(fake.sent.back().ticket);
  WriteBatch actual{6, {}, {2027, 1, 1, 0, 0, 0}};
  std::copy_n(RTC_FIELDS, 6, actual.regs);
  assert(matches_readback(fake.sent.front().batch, actual.values));
  actual.values[0] = 2026;
  assert(!matches_readback(fake.sent.front().batch, actual.values));
  actual.values[0] = 2027;
  auto stale = batch_reply(actual);
  stale.rx_seq = 9;
  hub.handle_rx_frame(stale);
  assert(!rtc.has_state());
  hub.handle_rx_frame(batch_reply(actual));
  assert(hub.rtc_update_.tx.phase == WritePhase::IDLE);
  assert(rtc.state == "2027-01-01 00:00:00");
  actual.values[5] = 12;
  hub.handle_rx_frame(batch_reply(actual));
  assert(rtc.state == "2027-01-01 00:00:12");

  hub.set_holiday_window(2027, 2, 1, 1, 2027, 2, 3, 4);
  assert(fake.sent.back().batch.count == 8);
  hub.finish(fake.sent.back().ticket, false);
  test_ms += 700;
  hub.process_batch(hub.holiday_update_, test_ms);
  assert(fake.sent.back().frame.data[0] == CMD_E_BATCH_READ);
  hub.finish(fake.sent.back().ticket, false);
  assert(hub.pending_poll_queue_.size() == 8);
}

static void test_frames() {
  const auto a = build_value_frame(ADDR_AA09, ADDR_AA02, E, 1, 2);
  const auto b = build_value_frame(ADDR_AA09, ADDR_AA02, E, 3, 4);
  RawFrame both = a;
  std::memcpy(both.data + a.len, b.data, b.len);
  both.len += b.len;
  assert(validate_frame_crc(both));
  std::vector<RawFrame> out;
  auto receive = [&](const RawFrame &f) { out.push_back(f); };
  assert(!decode_rx(both, false, receive) && out.empty());
  assert(decode_rx(both, true, receive) && out.size() == 2);
  assert(read_be16(out[1].data + 2) == 3 && out[1].dst8 == ADDR_BROADCAST);
  out.clear();
  both.data[both.len - 1] ^= 1;
  assert(!decode_rx(both, true, receive) && out.empty());
  RawFrame invalid = batch_reply(WriteBatch{1, {1}, {1}});
  invalid.data[2] = 2;
  invalid.data[invalid.len - 1] = stiebel_crc8(invalid.data, invalid.len - 1);
  assert(!decode_rx(invalid, true, receive) && out.empty());
}

static void test_samples() {
  Hub hub;
  sensor::Sensor runtime;
  hub.set_compressor_hours_sensor(&runtime);
  hub.value(0x0862, 23);
  hub.value(0x0863, 1);
  assert(runtime.state == 47);
  hub.value(0x0862, 0);
  assert(runtime.published == 1);
  test_ms += 5001;
  hub.value(0x0863, 2);
  assert(runtime.published == 1);
  hub.value(0x0862, 0);
  assert(runtime.published == 2 && runtime.state == 48);

  text_sensor::TextSensor history;
  hub.set_error_history_text_sensor(&history);
  for (unsigned i = 0; i < 10; ++i) hub.value(0xF812 + 7 * i, i ? 0 : 1);
  const uint16_t stamp[] = {42, 12, 24, 12, 2026};
  for (unsigned i = 0; i < 5; ++i) hub.value(0xF80C + i, stamp[i]);
  assert(history.state == "1:2612241242:1");
  hub.value(0xF812, 2);
  hub.value(0xF80C, 43);
  assert(history.published == 1);
  for (unsigned i = 1; i < 5; ++i) hub.value(0xF80C + i, stamp[i]);
  assert(history.state == "1:2612241243:2");

  text_sensor::TextSensor schedule;
  hub.set_weekly_schedule_text_sensor(&schedule);
  for (unsigned i = 0; i < 21; ++i) hub.value(0x08B7 + i, (i << 8) | (i + 1));
  assert(schedule.state.size() <= 250 && schedule.state.find("So:") != std::string::npos);
  assert(schedule.state.substr(schedule.state.size() - 9) == "0500-0515");
}

static void test_modes() {
  Hub hub;
  fake.ready = false;
  hub.setup();
  assert(hub.failed);
  Hub passive;
  passive.set_listen_only(true);
  passive.send_bench_test_burst();
  assert(!passive.write_register(E, 1, 1));
  assert(!passive.request_read_register(E, 1, true));
  assert(fake.sent.empty());

  Hub active;
  fake.received.push_back(build_value_frame(ADDR_AA09, ADDR_AA02, E, REG_CATALOG_BANK_E, 1));
  active.loop();
  assert(!active.initial_poll_queued_);
  wifi::WiFiComponent wifi_state;
  wifi::global_wifi_component = &wifi_state;
  active.handle_rx_frame(build_ack_frame(ADDR_AA09, ADDR_AA02, E, REG_HANDSHAKE_SYNC));
  const size_t before = fake.sent.size();
  test_ms += 1000;
  active.process_wlan_status(test_ms);
  assert(fake.sent.size() == before);
  wifi_state.connected = true;
  active.process_wlan_status(test_ms);
  assert(fake.sent.size() == before + 1 && !active.sent_wlan_status_);
  active.finish(fake.sent.back().ticket, false);
  test_ms += 1000;
  active.process_wlan_status(test_ms);
  assert(fake.sent.size() == before + 2);
  active.finish(fake.sent.back().ticket);
  assert(active.sent_wlan_status_);
  wifi_state.connected = false;
  active.process_wlan_status(test_ms);
  assert(!active.sent_wlan_status_);
  wifi::global_wifi_component = nullptr;
}

static void test_numbers() {
  Hub hub;
  struct Number : WWKNumber { using WWKNumber::control; } number;
  number.configure(&hub, E, 123, false, 1);
  number.control(-1);
  number.control(65536);
  number.control(std::numeric_limits<float>::quiet_NaN());
  number.configure(&hub, E, 123, true, 0);
  number.control(1);
  assert(fake.sent.empty());
  number.configure(&hub, E, 123, true, 0.1f);
  number.control(-10);
  assert(fake.sent.size() == 1);
  assert(read_be16(fake.sent.back().frame.data + 4) == static_cast<uint16_t>(-100));
}

}  // namespace esphome::stiebel_wwk_i2c

int main() {
  using namespace esphome::stiebel_wwk_i2c;
  test_emergency_stop();
  test_deadman();
  test_write_lifecycle();
  test_raw_read();
  test_batches();
  test_frames();
  test_samples();
  test_modes();
  test_numbers();
}
