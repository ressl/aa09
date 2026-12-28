#pragma once

namespace esphome {
namespace setup_priority {
constexpr float DATA = 0;
}
class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return 0; }
  void mark_failed() { failed = true; }
  bool failed{false};
};

template<class Value> struct FakeEntity {
  Value state{};
  unsigned published{0};
  bool has_state() const { return published != 0; }
  void publish_state(Value value) {
    state = value;
    ++published;
  }
};
}  // namespace esphome
