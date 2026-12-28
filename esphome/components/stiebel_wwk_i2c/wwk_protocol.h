#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace esphome {
namespace stiebel_wwk_i2c {

// 8-bit I2C write addresses (7-bit address << 1)
static constexpr uint8_t ADDR_BROADCAST = 0x00;
static constexpr uint8_t ADDR_AA02 = 0x20;  // 7-bit 0x10 (Hauptsteuerung STM32L496)
static constexpr uint8_t ADDR_AA06 = 0x28;  // 7-bit 0x14 (Bedienteil STM8L052)
static constexpr uint8_t ADDR_AA09 = 0x32;  // 7-bit 0x19 (WLAN-Modul, emuliert durch ESP32)

// AA09 Discovery Beacon constants: C0 32 78 30 02 00 DB
static constexpr uint16_t AA09_DEV_ID = 0x7830;
static constexpr uint16_t AA09_PROTO_VER = 0x0200;

// Protocol commands
static constexpr uint8_t CMD_BEACON = 0xC0;
static constexpr uint8_t CMD_DISCOVERY = 0xC1;

static constexpr uint8_t CMD_E_ACK = 0xE0;
static constexpr uint8_t CMD_E_EVENT1 = 0xE1;
static constexpr uint8_t CMD_E_READ = 0xE2;
static constexpr uint8_t CMD_E_VALUE = 0xE3;
static constexpr uint8_t CMD_E_BATCH_READ = 0xE4;
static constexpr uint8_t CMD_E_BATCH_VALUE = 0xE5;
static constexpr uint8_t CMD_E_BATCH_ACK = 0xE6;

static constexpr uint8_t CMD_F_ACK = 0xF0;
static constexpr uint8_t CMD_F_READ = 0xF2;
static constexpr uint8_t CMD_F_VALUE = 0xF3;

// Key protocol control registers (Bank 0xE)
static constexpr uint16_t REG_HANDSHAKE_SYNC = 0xFDEC;
static constexpr uint16_t REG_CATALOG_BANK_E = 0xFDF2;
static constexpr uint16_t REG_CATALOG_BANK_F = 0xFDF3;
static constexpr uint16_t REG_SUBSCRIBE_BANK_E = 0xFDF6;
static constexpr uint16_t REG_SUBSCRIBE_BANK_F = 0xFDF7;
static constexpr uint16_t REG_GATEWAY_ONLINE = 0xFBC7;
static constexpr uint16_t REG_WLAN_STATUS = 0xFA03;
static constexpr uint16_t REG_POLL_KEEPALIVE = 0x0828;

// RTC registers (Bank 0xE)
static constexpr uint16_t REG_RTC_SEC = 0xF2FD;
static constexpr uint16_t REG_RTC_MIN = 0xF2FE;
static constexpr uint16_t REG_RTC_HOUR = 0xF2FF;
static constexpr uint16_t REG_RTC_DAY = 0xF301;
static constexpr uint16_t REG_RTC_MONTH = 0xF302;
static constexpr uint16_t REG_RTC_YEAR = 0xF303;

static constexpr uint16_t RTC_FIELDS[] = {
    REG_RTC_YEAR, REG_RTC_MONTH, REG_RTC_DAY, REG_RTC_HOUR, REG_RTC_MIN, REG_RTC_SEC};
static constexpr uint16_t HOLIDAY_FIELDS[] = {
    0x0922, 0x0923, 0x0924, 0x0925, 0x091E, 0x091F, 0x0920, 0x0921};

template<size_t N> inline int field_index(const uint16_t (&fields)[N], uint16_t reg) {
  for (size_t i = 0; i < N; ++i)
    if (fields[i] == reg) return static_cast<int>(i);
  return -1;
}

// An incomplete sample must not borrow a field from an earlier poll.
struct SampleWindow {
  uint32_t started{0};
  uint8_t mask{0};

  void reset() { mask = 0; }

  bool observe(unsigned index, unsigned count, uint32_t now) {
    if (index >= count || count > 8) return false;
    const unsigned bit = 1U << index;
    if ((mask & bit) || now - started > 5000U) reset();
    if (!mask) started = now;
    mask |= bit;
    if (mask != (1U << count) - 1U) return false;
    reset();
    return true;
  }
};

// Maximum payload bytes per I2C frame (excluding leading address byte)
static constexpr size_t MAX_FRAME_DATA = 48;

enum class RegBank : uint8_t {
  BANK_E = 0,
  BANK_F = 1,
};

// Relays and emergency mode have a dedicated OFF path, including raw API writes.
static constexpr uint16_t STOP_REGS[] = {0x08EB, 0x08EC, 0x1061, 0x092D};

inline int8_t stop_slot(RegBank bank, uint16_t reg) {
  if (bank == RegBank::BANK_E)
    for (int8_t i = 0; i < 4; ++i)
      if (STOP_REGS[i] == reg) return i;
  return -1;
}

struct RawFrame {
  uint8_t dst8{0};                     // 8-bit I2C destination address (0x00, 0x20, 0x28, 0x32)
  uint8_t len{0};                      // Number of payload bytes in data[] (including trailing CRC-8)
  uint8_t data[MAX_FRAME_DATA]{};      // Payload bytes D[0..len-1]
  uint32_t ts_ms{0};                   // Timestamp in ms
  uint32_t rx_seq{0};                  // ISR ring position, retained through the application queue
};

/// Stiebel Eltron I2C CRC-8: Polynomial 0x49, Init 0x00, XorOut 0x00, MSB-first.
/// Calculated over all payload bytes D[0..len-1] (excluding the leading I2C address byte).
inline uint8_t stiebel_crc8(const uint8_t *data, size_t len) {
  uint8_t crc = 0x00;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x80U) ? static_cast<uint8_t>((crc << 1) ^ 0x49U)
                          : static_cast<uint8_t>(crc << 1);
    }
  }
  return crc;
}

inline bool validate_frame_crc(const RawFrame &frame) {
  if (frame.len < 3 || frame.len > MAX_FRAME_DATA) {
    return false;
  }
  return stiebel_crc8(frame.data, frame.len - 1) == frame.data[frame.len - 1];
}

// A CRC-8 codeword including its checksum has remainder zero. A concatenation
// of valid frames therefore also passes a checksum over the entire buffer.
inline size_t protocol_length(const uint8_t *data, size_t available) {
  if (available < 3) return 0;
  switch (data[0]) {
    case CMD_DISCOVERY:
      return 3;
    case CMD_E_ACK:
    case CMD_F_ACK:
    case CMD_E_READ:
    case CMD_F_READ:
    case CMD_E_BATCH_ACK:
      return 5;
    case CMD_E_VALUE:
    case CMD_F_VALUE:
    case CMD_BEACON:
      return 7;
    case CMD_E_BATCH_READ:
      return data[2] ? 4U + 2U * data[2] : 0;
    case CMD_E_BATCH_VALUE:
      return data[2] ? 4U + 4U * data[2] : 0;
    default:
      return 0;
  }
}

inline bool valid_batch_value(const RawFrame &frame) {
  return frame.len >= 8 && frame.len <= MAX_FRAME_DATA && frame.data[0] == CMD_E_BATCH_VALUE &&
         frame.len == protocol_length(frame.data, frame.len);
}

template<typename Accept>
bool decode_rx(const RawFrame &frame, bool allow_split, Accept accept) {
  if (frame.len < 3 || frame.len > MAX_FRAME_DATA) return false;
  const size_t expected = protocol_length(frame.data, frame.len);
  if (expected == frame.len || (expected == 0 && frame.data[0] != CMD_E_BATCH_VALUE &&
                                frame.data[0] != CMD_E_BATCH_READ)) {
    // Preserve opaque, CRC-valid traffic for diagnostics, e.g. E1.
    if (!validate_frame_crc(frame)) return false;
    accept(frame);
    return true;
  }
  if (!allow_split || !expected || expected >= frame.len) return false;
  // Validate the entire buffer before publishing even the first frame.
  for (size_t pos = 0; pos < frame.len;) {
    const auto *data = frame.data + pos;
    const size_t n = protocol_length(data, frame.len - pos);
    if (!n || pos + n > frame.len || stiebel_crc8(data, n - 1) != data[n - 1]) return false;
    pos += n;
  }
  for (size_t pos = 0; pos < frame.len;) {
    RawFrame part{};
    part.dst8 = ADDR_BROADCAST;  // Unicast destinations are ambiguous after concatenation.
    part.ts_ms = frame.ts_ms;
    part.rx_seq = frame.rx_seq;
    part.len = static_cast<uint8_t>(protocol_length(frame.data + pos, frame.len - pos));
    std::memcpy(part.data, frame.data + pos, part.len);
    accept(part);
    pos += part.len;
  }
  return true;
}

inline uint16_t read_be16(const uint8_t *p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

inline RawFrame build_beacon_frame(uint8_t src8 = ADDR_AA09,
                                   uint16_t dev_id = AA09_DEV_ID,
                                   uint16_t proto_ver = AA09_PROTO_VER) {
  RawFrame f{};
  f.dst8 = ADDR_BROADCAST;
  f.len = 7;
  f.data[0] = CMD_BEACON;
  f.data[1] = src8;
  f.data[2] = static_cast<uint8_t>(dev_id >> 8);
  f.data[3] = static_cast<uint8_t>(dev_id & 0xFF);
  f.data[4] = static_cast<uint8_t>(proto_ver >> 8);
  f.data[5] = static_cast<uint8_t>(proto_ver & 0xFF);
  f.data[6] = stiebel_crc8(f.data, 6);
  return f;
}

inline RawFrame build_read_frame(uint8_t dst8, uint8_t src8, RegBank bank, uint16_t reg) {
  RawFrame f{};
  f.dst8 = dst8;
  f.len = 5;
  f.data[0] = (bank == RegBank::BANK_F) ? CMD_F_READ : CMD_E_READ;
  f.data[1] = src8;
  f.data[2] = static_cast<uint8_t>(reg >> 8);
  f.data[3] = static_cast<uint8_t>(reg & 0xFF);
  f.data[4] = stiebel_crc8(f.data, 4);
  return f;
}

inline RawFrame build_value_frame(uint8_t dst8, uint8_t src8, RegBank bank, uint16_t reg, uint16_t val) {
  RawFrame f{};
  f.dst8 = dst8;
  f.len = 7;
  f.data[0] = (bank == RegBank::BANK_F) ? CMD_F_VALUE : CMD_E_VALUE;
  f.data[1] = src8;
  f.data[2] = static_cast<uint8_t>(reg >> 8);
  f.data[3] = static_cast<uint8_t>(reg & 0xFF);
  f.data[4] = static_cast<uint8_t>(val >> 8);
  f.data[5] = static_cast<uint8_t>(val & 0xFF);
  f.data[6] = stiebel_crc8(f.data, 6);
  return f;
}

inline RawFrame build_ack_frame(uint8_t dst8, uint8_t src8, RegBank bank, uint16_t reg) {
  RawFrame f{};
  f.dst8 = dst8;
  f.len = 5;
  f.data[0] = (bank == RegBank::BANK_F) ? CMD_F_ACK : CMD_E_ACK;
  f.data[1] = src8;
  f.data[2] = static_cast<uint8_t>(reg >> 8);
  f.data[3] = static_cast<uint8_t>(reg & 0xFF);
  f.data[4] = stiebel_crc8(f.data, 4);
  return f;
}

inline RawFrame build_batch_read_frame(uint8_t dst8, uint8_t src8, const uint16_t *regs, uint8_t count) {
  RawFrame f{};
  if (count > 10) count = 10;
  f.dst8 = dst8;
  f.data[0] = CMD_E_BATCH_READ;
  f.data[1] = src8;
  f.data[2] = count;
  size_t idx = 3;
  for (uint8_t i = 0; i < count; i++) {
    f.data[idx++] = static_cast<uint8_t>(regs[i] >> 8);
    f.data[idx++] = static_cast<uint8_t>(regs[i] & 0xFF);
  }
  f.data[idx] = stiebel_crc8(f.data, idx);
  f.len = static_cast<uint8_t>(idx + 1);
  return f;
}

inline RawFrame build_batch_ack_frame(uint8_t dst8, uint8_t src8, uint16_t first_reg) {
  RawFrame f{};
  f.dst8 = dst8;
  f.len = 5;
  f.data[0] = CMD_E_BATCH_ACK;
  f.data[1] = src8;
  f.data[2] = static_cast<uint8_t>(first_reg >> 8);
  f.data[3] = static_cast<uint8_t>(first_reg & 0xFF);
  f.data[4] = stiebel_crc8(f.data, 4);
  return f;
}

/// Text for the operating mode in register E:0x08F7.
inline const char *operation_mode_to_str(uint16_t val) {
  switch (val) {
    case 0: return "Erste Inbetriebnahme";
    case 1: return "Service";
    case 2: return "Reserve";
    case 3: return "Notbetrieb";
    case 4: return "Frostschutz / Urlaub";
    case 5: return "Hygiene";
    case 6: return "Von Hand";
    case 7: return "Komfort (WLAN)";
    case 8: return "Extra Warmwasser";
    case 9: return "SG Ready";
    case 10: return "Eco";
    case 11: return "Boost";
    default: return "Unbekannt";
  }
}

/// Text for the active weekly program level in register E:0x08F8.
inline const char *eco_comfort_mode_to_str(uint16_t val) {
  switch (val) {
    case 0: return "Keine Vorgabe";
    case 1: return "Eco";
    case 2: return "Komfort";
    default: return "Unbekannt";
  }
}

/// Short explanation of a fault code. The codes are stored in E:0xF80C..0xF851.
inline std::string alarm_code_to_str(uint16_t code) {
  switch (code) {
    case 0: return "Kein Fehler";
    case 10003: return "10003: Druck im Kältekreis zu niedrig";
    case 10004: return "10004: Druck im Kältekreis zu hoch, abgeschaltet";
    case 10028: return "10028: Überhitzung lässt sich nicht regeln";
    case 20271: return "20271: Betrieb ausserhalb des erlaubten Bereichs";
    case 20274: return "20274: Heissgas zu heiss (Integral über 52 °C)";
    case 30016: return "30016: Sensor für Heissgas (BT40) gestört";
    case 30265: return "30265: Sensor oben im Speicher (BT21) gestört";
    case 30266: return "30266: Sensor für das Integral (BT22) gestört";
    case 30272: return "30272: Ein Gerät am I2C-Bus fehlt";
    case 30273: return "30273: Abtauen hat zu lange gedauert";
    case 50003: return "50003: Gesperrt, Druck fünfmal zu niedrig";
    case 50004: return "50004: Gesperrt, Druck fünfmal zu hoch";
    case 50011: return "50011: Sensor für Sauggas gestört";
    case 50026: return "50026: Drucksensor (BP03) gestört";
    case 50028: return "50028: Gesperrt, Überhitzung lässt sich nicht regeln";
    case 50267: return "50267: Sensor am Verdampfer gestört";
    case 50268: return "50268: Sensor für die Zuluft (BT31) gestört";
    case 50275: return "50275: Heissgas zu heiss (Integral unter 52 °C)";
    case 50276: return "50276: Sensor für Warmwasser gestört";
    default: {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "Fehler %u", static_cast<unsigned>(code));
      return std::string(buf);
    }
  }
}

/// Decodes front panel AA06 rotary knob position from E:0x2033 (sector) & E:0x2037 (angle 0..120).
/// Pass 0xFFFF for either parameter if that register has not been observed yet.
inline std::string rotary_knob_to_str(uint16_t reg2033, uint16_t reg2037) {
  const bool has_sector = (reg2033 != 0xFFFF);
  const bool has_angle = (reg2037 != 0xFFFF);
  if ((has_sector && reg2033 == 110) || (has_angle && reg2037 <= 20)) {
    return "WLAN (ESP32)";
  }
  if ((has_sector && reg2033 == 120) || (has_angle && reg2037 >= 30 && reg2037 <= 55)) {
    return "AUS (Standby)";
  }
  if (has_sector && reg2033 == 1) {
    return "ECO (Manuell)";
  }
  if ((has_sector && reg2033 == 16) || (has_angle && reg2037 >= 115)) {
    return "65 °C (Max)";
  }
  if ((has_sector && reg2033 == 4) || (has_angle && reg2037 > 55 && reg2037 < 115)) {
    if (has_angle) {
      char buf[40];
      std::snprintf(buf, sizeof(buf), "Manuell (Pos %u)", static_cast<unsigned>(reg2037));
      return std::string(buf);
    }
    return "Manuell";
  }
  char buf[40];
  if (has_sector && has_angle) {
    std::snprintf(buf, sizeof(buf), "Sektor %u / Pos %u",
                  static_cast<unsigned>(reg2033), static_cast<unsigned>(reg2037));
  } else if (has_sector) {
    std::snprintf(buf, sizeof(buf), "Sektor %u", static_cast<unsigned>(reg2033));
  } else if (has_angle) {
    std::snprintf(buf, sizeof(buf), "Pos %u", static_cast<unsigned>(reg2037));
  } else {
    return "Unbekannt";
  }
  return std::string(buf);
}

/// Decodes AA06 LED ring status from E:0x2034 & E:0x2035
inline std::string led_status_to_str(uint16_t reg2034, uint16_t reg2035) {
  if (reg2034 == 0x4001) return "AUS";
  if (reg2034 == 0x4000) return "WLAN Standby";
  if (reg2034 == 0x4050) return "Verdichter heizt";
  if (reg2034 == 0x4160) return "Verdichter + E-Heizstab heizen";
  if (reg2034 == 0x4090) return "Heizanforderung / Sperrzeit";
  if (reg2034 == 0x0000 && reg2035 == 0x0008) return "Initialisierung / Boot";
  char buf[32];
  std::snprintf(buf, sizeof(buf), "0x%04X / 0x%04X",
                static_cast<unsigned>(reg2034), static_cast<unsigned>(reg2035));
  return std::string(buf);
}

inline std::string format_frame_hex(const RawFrame &f) {
  std::string out;
  out.reserve(f.len * 3 + 12);
  char buf[16];
  std::snprintf(buf, sizeof(buf), "dst=%02X [", f.dst8);
  out += buf;
  for (uint8_t i = 0; i < f.len; i++) {
    std::snprintf(buf, sizeof(buf), i + 1 < f.len ? "%02X " : "%02X", f.data[i]);
    out += buf;
  }
  out += "]";
  return out;
}

}  // namespace stiebel_wwk_i2c
}  // namespace esphome
