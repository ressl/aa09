#pragma once
#include "esphome/core/component.h"
#include <string>

namespace esphome::text_sensor {
using TextSensor = FakeEntity<std::string>;
}
