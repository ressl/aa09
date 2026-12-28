#pragma once
#include "esphome/core/component.h"

namespace esphome::number {
struct Number : FakeEntity<float> {
  virtual void control(float) = 0;
};
}
