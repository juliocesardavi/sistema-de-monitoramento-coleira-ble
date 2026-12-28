#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <string.h>

namespace PetGate {

// Identificador customizado do protocolo no campo BLE Manufacturer Data
static constexpr uint16_t COMPANY_ID = 0xC01E;

static constexpr uint8_t PKT_COLLAR      = 0x01; // Coleira (C3) -> Ancoras
static constexpr uint8_t PKT_ANCHOR2     = 0x02; // Ancora 2 -> Ancora 1 (Telemetria + Heartbeat)
static constexpr uint8_t PKT_ANCHOR1_SYN = 0x03; // Ancora 1 -> Ancora 2 (Heartbeat + Sync Config)

static constexpr int8_t RSSI_ABSENT = -100;

// Flags do pacote da Ancora 2
static constexpr uint8_t A2_FLAG_COLLAR_SEEN = 0x01;
static constexpr uint8_t A2_FLAG_A1_LINK_OK  = 0x02;

// Flags do pacote de sincronismo da Ancora 1
static constexpr uint8_t A1_FLAG_FILTER_HASH = 0x01;

// Pacote 0x01: Coleira (ESP32-C3) -> Ancoras (11 bytes)
struct __attribute__((packed)) CollarPacket {
  uint16_t companyId;
  uint8_t  packetType;
  uint8_t  seq;
  int8_t   txPowerDbm;
  uint16_t batteryMv;
  uint16_t nameHash;
  uint8_t  flags;
  uint8_t  crc8;
};

// Pacote 0x02: Ancora 2 (Portao) -> Ancora 1 (Quintal) (11 bytes)
struct __attribute__((packed)) Anchor2Packet {
  uint16_t companyId;
  uint8_t  packetType;
  uint8_t  seq;
  int8_t   rssiRaw;
  int8_t   rssiFilt;
  uint8_t  ageDs;        // Decimos de segundo desde o ultimo pacote da coleira (255 = ausente)
  uint16_t matchedHash;  // Hash da coleira rastreada pela A2
  uint8_t  flags;
  uint8_t  crc8;
};

// Pacote 0x03: Ancora 1 -> Ancora 2 (Heartbeat + Parametros) (10 bytes)
struct __attribute__((packed)) Anchor1SyncPacket {
  uint16_t companyId;
  uint8_t  packetType;
  uint8_t  seq;
  uint16_t targetHash;    // Hash FNV-1a 16-bit do nome da coleira (0 = aceitar qualquer coleira 0x01)
  uint8_t  emaAlphaPct;   // 10..80 (representa 0.10..0.80)
  uint8_t  lossTimeoutDs; // Decimos de segundo para considerar perda de sinal (ex: 40 = 4.0s)
  uint8_t  flags;
  uint8_t  crc8;
};

// CRC-8 (polinomio 0x07) para validar integridade do payload BLE
inline uint8_t calcCrc8(const uint8_t* data, size_t len) {
  uint8_t crc = 0x00;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; ++b) {
      if (crc & 0x80) {
        crc = (uint8_t)((crc << 1) ^ 0x07);
      } else {
        crc <<= 1;
      }
    }
  }
  return crc;
}

// Hash FNV-1a de 16 bits case-insensitive para identificar o nome da coleira
inline uint16_t hashCollarName(const char* name) {
  if (!name || name[0] == '\0') return 0;
  uint32_t h = 2166136261u;
  for (size_t i = 0; name[i] != '\0'; ++i) {
    char c = name[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    h ^= (uint8_t)c;
    h *= 16777619u;
  }
  uint16_t out = (uint16_t)((h >> 16) ^ (h & 0xFFFFu));
  return out == 0 ? 1 : out;
}

inline bool verifyCollarPacket(const uint8_t* buf, size_t len, CollarPacket& out) {
  if (len != sizeof(CollarPacket)) return false;
  memcpy(&out, buf, sizeof(CollarPacket));
  if (out.companyId != COMPANY_ID || out.packetType != PKT_COLLAR) return false;
  return out.crc8 == calcCrc8(buf, sizeof(CollarPacket) - 1);
}

inline bool verifyAnchor2Packet(const uint8_t* buf, size_t len, Anchor2Packet& out) {
  if (len != sizeof(Anchor2Packet)) return false;
  memcpy(&out, buf, sizeof(Anchor2Packet));
  if (out.companyId != COMPANY_ID || out.packetType != PKT_ANCHOR2) return false;
  return out.crc8 == calcCrc8(buf, sizeof(Anchor2Packet) - 1);
}

inline bool verifyAnchor1SyncPacket(const uint8_t* buf, size_t len, Anchor1SyncPacket& out) {
  if (len != sizeof(Anchor1SyncPacket)) return false;
  memcpy(&out, buf, sizeof(Anchor1SyncPacket));
  if (out.companyId != COMPANY_ID || out.packetType != PKT_ANCHOR1_SYN) return false;
  return out.crc8 == calcCrc8(buf, sizeof(Anchor1SyncPacket) - 1);
}

// Filtro de Mediana (3 amostras) + EMA para estabilizar RSSI
class RssiFilter {
 public:
  void reset(int8_t initial = RSSI_ABSENT) {
    count_ = 0;
    idx_ = 0;
    ema_ = (float)initial;
    lastRaw_ = initial;
    initialized_ = false;
  }

  int8_t push(int8_t rawRssi, float alpha) {
    lastRaw_ = rawRssi;
    buf_[idx_] = rawRssi;
    idx_ = (uint8_t)((idx_ + 1) % 3);
    if (count_ < 3) count_++;

    int8_t med = rawRssi;
    if (count_ == 3) {
      int8_t a = buf_[0], b = buf_[1], c = buf_[2];
      if ((a >= b && a <= c) || (a <= b && a >= c)) med = a;
      else if ((b >= a && b <= c) || (b <= a && b >= c)) med = b;
      else med = c;
    }

    if (!initialized_) {
      ema_ = (float)med;
      initialized_ = true;
    } else {
      ema_ = alpha * (float)med + (1.0f - alpha) * ema_;
    }
    return (int8_t)lroundf(ema_);
  }

  int8_t filtered() const { return (int8_t)lroundf(ema_); }
  int8_t raw() const { return lastRaw_; }
  bool hasData() const { return initialized_; }

 private:
  int8_t buf_[3] = {RSSI_ABSENT, RSSI_ABSENT, RSSI_ABSENT};
  uint8_t idx_ = 0;
  uint8_t count_ = 0;
  float ema_ = (float)RSSI_ABSENT;
  int8_t lastRaw_ = RSSI_ABSENT;
  bool initialized_ = false;
};

}  // namespace PetGate
