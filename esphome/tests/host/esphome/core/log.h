#pragma once
#include <cstdio>

#define YESNO(x) ((x) ? "YES" : "NO")
#define ESP_LOGCONFIG(tag, ...) do { (void) (tag); if (false) std::printf(__VA_ARGS__); } while (false)
#define ESP_LOGI ESP_LOGCONFIG
#define ESP_LOGD ESP_LOGCONFIG
#define ESP_LOGE ESP_LOGCONFIG
#define ESP_LOGW ESP_LOGCONFIG
