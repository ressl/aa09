#pragma once

namespace esphome::wifi {
struct WiFiComponent {
  bool connected{false};
  bool is_connected() const { return connected; }
};
inline WiFiComponent *global_wifi_component = nullptr;
}
