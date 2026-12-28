#include <Arduino.h>
#include <NimBLEDevice.h>
#include <PetGateProtocol.h>

#ifndef LED_PIN
#define LED_PIN 2
#endif

// Intervalos de pisca do LED D2 (GPIO 2) na Ancora 2:
// - Sem conexao com Ancora 1 -> pisca lento (850 ms)
// - Conectado a Ancora 1     -> pisca rapido (140 ms)
static constexpr unsigned long LED_BLINK_SLOW_MS  = 850;
static constexpr unsigned long LED_BLINK_FAST_MS  = 140;
static constexpr unsigned long A1_LINK_TIMEOUT_MS = 4500;

static portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

static PetGate::RssiFilter collarFilter;
static volatile unsigned long lastCollarSeenMs = 0;
static volatile uint16_t lastMatchedHash = 0;

// Sincronizado via BLE a partir da Ancora 1 (Pacote 0x03)
static volatile unsigned long lastA1SeenMs = 0;
static volatile int8_t a1LinkRssi = PetGate::RSSI_ABSENT;
static volatile uint16_t targetCollarHash = 0;     // 0 = aceita qualquer coleira 0x01
static volatile bool filterByHash = false;
static volatile float emaAlpha = 0.40f;
static volatile unsigned long lossTimeoutMs = 4000;

static NimBLEAdvertising* pAdv = nullptr;
static NimBLEScan* pScan = nullptr;
static uint8_t relaySeq = 0;

static unsigned long lastAdvUpdateMs = 0;
static unsigned long lastLedToggleMs = 0;
static unsigned long lastSerialLogMs = 0;
static int8_t lastSentFilt = PetGate::RSSI_ABSENT;
static bool lastSentCollarAlive = false;
static bool lastSentA1Conn = false;
static bool ledState = false;

class Anchor2ScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice* dev) override {
    if (!dev || !dev->haveManufacturerData()) return;

    std::string mfg = dev->getManufacturerData();
    const uint8_t* data = reinterpret_cast<const uint8_t*>(mfg.data());
    size_t len = mfg.size();
    int8_t rssi = (int8_t)dev->getRSSI();

    // 1) Pacote da Coleira (0x01)
    PetGate::CollarPacket cpkt{};
    if (PetGate::verifyCollarPacket(data, len, cpkt)) {
      portENTER_CRITICAL(&gMux);
      bool matches = (!filterByHash) || (targetCollarHash == 0) || (cpkt.nameHash == targetCollarHash);
      if (matches) {
        collarFilter.push(rssi, emaAlpha);
        lastCollarSeenMs = millis();
        lastMatchedHash = cpkt.nameHash;
      }
      portEXIT_CRITICAL(&gMux);
      return;
    }

    // 2) Pacote Heartbeat + Sync da Ancora 1 (0x03)
    PetGate::Anchor1SyncPacket spkt{};
    if (PetGate::verifyAnchor1SyncPacket(data, len, spkt)) {
      portENTER_CRITICAL(&gMux);
      lastA1SeenMs = millis();
      a1LinkRssi = rssi;
      targetCollarHash = spkt.targetHash;
      filterByHash = (spkt.flags & PetGate::A1_FLAG_FILTER_HASH) != 0;
      if (spkt.emaAlphaPct >= 10 && spkt.emaAlphaPct <= 90) {
        emaAlpha = (float)spkt.emaAlphaPct / 100.0f;
      }
      if (spkt.lossTimeoutDs >= 15 && spkt.lossTimeoutDs <= 150) {
        lossTimeoutMs = (unsigned long)spkt.lossTimeoutDs * 100UL;
      }
      portEXIT_CRITICAL(&gMux);
    }
  }
};

static inline unsigned long elapsedMs(unsigned long now, unsigned long past) {
  if (past == 0) return 999999UL;
  if ((long)(now - past) < 0) return 0UL;
  return now - past;
}

static Anchor2ScanCallbacks scanCallbacks;

static void updateRelayAdvertising(unsigned long now, bool force = false) {
  if (!pAdv) return;

  unsigned long cSeen, a1Seen, lTimeout;
  int8_t rRaw, rFilt;
  uint16_t mHash;

  portENTER_CRITICAL(&gMux);
  now = millis();
  cSeen = lastCollarSeenMs;
  a1Seen = lastA1SeenMs;
  lTimeout = lossTimeoutMs;
  mHash = lastMatchedHash;
  unsigned long cAgeMs = elapsedMs(now, cSeen);
  bool collarAlive = (cSeen > 0) && (cAgeMs <= lTimeout);
  if (!collarAlive && collarFilter.hasData()) {
    collarFilter.reset(PetGate::RSSI_ABSENT);
  }
  rRaw = collarAlive ? collarFilter.raw() : PetGate::RSSI_ABSENT;
  rFilt = collarAlive ? collarFilter.filtered() : PetGate::RSSI_ABSENT;
  portEXIT_CRITICAL(&gMux);

  bool a1Connected = (a1Seen > 0) && (elapsedMs(now, a1Seen) <= A1_LINK_TIMEOUT_MS);

  // Evita parar/reiniciar o advertising quando nada mudou (o hardware ja transmite a cada ~120 ms!)
  bool changed = force ||
                 (collarAlive != lastSentCollarAlive) ||
                 (a1Connected != lastSentA1Conn) ||
                 (abs((int)rFilt - (int)lastSentFilt) >= 1);
  if (!changed && (now - lastAdvUpdateMs) < 1500) {
    return;
  }
  lastAdvUpdateMs = now;
  lastSentFilt = rFilt;
  lastSentCollarAlive = collarAlive;
  lastSentA1Conn = a1Connected;

  uint8_t ageDs = 255;
  if (cSeen > 0) {
    ageDs = (cAgeMs >= 25500UL) ? 255 : (uint8_t)(cAgeMs / 100UL);
  }

  PetGate::Anchor2Packet pkt{};
  pkt.companyId   = PetGate::COMPANY_ID;
  pkt.packetType  = PetGate::PKT_ANCHOR2;
  pkt.seq         = relaySeq++;
  pkt.rssiRaw     = rRaw;
  pkt.rssiFilt    = rFilt;
  pkt.ageDs       = ageDs;
  pkt.matchedHash = mHash;
  pkt.flags       = (collarAlive ? PetGate::A2_FLAG_COLLAR_SEEN : 0) |
                    (a1Connected ? PetGate::A2_FLAG_A1_LINK_OK : 0);
  pkt.crc8        = PetGate::calcCrc8(reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt) - 1);

  NimBLEAdvertisementData advData;
  advData.setFlags(0x06);
  advData.setManufacturerData(std::string(reinterpret_cast<const char*>(&pkt), sizeof(pkt)));

  pAdv->stop();
  pAdv->setAdvertisementData(advData);
  pAdv->start();
}

void setup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  Serial.begin(115200);
  delay(400);
  Serial.println("\n=== ANCORA 2 - PORTAO (SOMENTE BLE) ===");

  NimBLEDevice::init("Ancora2-Portao");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9, ESP_BLE_PWR_TYPE_ADV);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9, ESP_BLE_PWR_TYPE_DEFAULT);

  pAdv = NimBLEDevice::getAdvertising();
  pAdv->setMinInterval(160); // 100 ms
  pAdv->setMaxInterval(220); // 137 ms
  pAdv->setScanResponse(false);

  pScan = NimBLEDevice::getScan();
  pScan->setAdvertisedDeviceCallbacks(&scanCallbacks, true);
  pScan->setActiveScan(false);
  pScan->setInterval(80);
  pScan->setWindow(60);
  pScan->setDuplicateFilter(false);
  pScan->setMaxResults(0); // Nao acumular dispositivos em RAM

  updateRelayAdvertising(millis(), true);
  pScan->start(0, nullptr, false);

  Serial.printf("MAC BLE Ancora 2: %s\n", NimBLEDevice::getAddress().toString().c_str());
  Serial.println("LED D2: piscando lento = sem conexao com Ancora 1 | piscando rapido = conectado");
}

void loop() {
  unsigned long now = millis();

  // Garante que o scan continuo continue ativo
  if (pScan && !pScan->isScanning()) {
    pScan->start(0, nullptr, false);
  }

  // Atualiza payload BLE para a Ancora 1 somente quando RSSI/estado muda (min 350 ms) ou heartbeat 1.5s
  if (now - lastAdvUpdateMs >= 350) {
    updateRelayAdvertising(now, false);
  }

  // Controle do LED D2 conforme status da conexao BLE com a Ancora 1
  unsigned long a1Seen, nowLed;
  portENTER_CRITICAL(&gMux);
  nowLed = millis();
  a1Seen = lastA1SeenMs;
  portEXIT_CRITICAL(&gMux);

  bool connectedToA1 = (a1Seen > 0) && (elapsedMs(nowLed, a1Seen) <= A1_LINK_TIMEOUT_MS);
  unsigned long blinkPeriod = connectedToA1 ? LED_BLINK_FAST_MS : LED_BLINK_SLOW_MS;
  if (now - lastLedToggleMs >= blinkPeriod) {
    lastLedToggleMs = now;
    ledState = !ledState;
    digitalWrite(LED_PIN, ledState ? HIGH : LOW);
  }

  // Log serial a cada 1 segundo para depuracao em bancada
  if (now - lastSerialLogMs >= 1000) {
    lastSerialLogMs = now;
    portENTER_CRITICAL(&gMux);
    unsigned long nowLog = millis();
    unsigned long cSeen = lastCollarSeenMs;
    int8_t rFilt = collarFilter.filtered();
    int8_t rRaw = collarFilter.raw();
    int8_t linkRssi = a1LinkRssi;
    uint16_t tHash = targetCollarHash;
    bool fHash = filterByHash;
    portEXIT_CRITICAL(&gMux);

    bool cAlive = (cSeen > 0) && (elapsedMs(nowLog, cSeen) <= lossTimeoutMs);
    Serial.printf("[A2] Link A1: %s (%d dBm) | Coleira: %s (Filt:%d Raw:%d) | FiltroHash:%s(0x%04X)\n",
                  connectedToA1 ? "CONECTADO" : "AGUARDANDO",
                  connectedToA1 ? linkRssi : -100,
                  cAlive ? "OK" : "AUSENTE",
                  cAlive ? rFilt : -100,
                  cAlive ? rRaw : -100,
                  fHash ? "ON" : "OFF",
                  tHash);
  }

  delay(10);
}
