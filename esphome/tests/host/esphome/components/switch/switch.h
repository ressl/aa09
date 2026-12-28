#pragma once
#include "esphome/core/component.h"

namespace esphome::switch_ {
struct Switch : FakeEntity<bool> {
  virtual void write_state(bool) = 0;
};
}
