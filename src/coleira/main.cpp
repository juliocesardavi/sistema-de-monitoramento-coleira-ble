#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <PetGateProtocol.h>

#ifndef LED_PIN
#define LED_PIN 8
#endif

#ifndef LED_ACTIVE_LOW
#define LED_ACTIVE_LOW 1
#endif

static Preferences prefs;
static NimBLEAdvertising* pAdv = nullptr;

static String collarName = "Coleira-Pet";
static int8_t txPowerDbm = 9; // +9 dBm recomendado para antena ceramica do ESP32-C3 Super Mini
static uint8_t pktSeq = 0;

static unsigned long lastAdvUpdateMs = 0;
static unsigned long lastLedMs = 0;
static bool ledState = false;
static String serialBuf;

static void setLed(bool on) {
#if LED_ACTIVE_LOW
  digitalWrite(LED_PIN, on ? LOW : HIGH);
#else
  digitalWrite(LED_PIN, on ? HIGH : LOW);
#endif
}

static esp_power_level_t dbmToPowerLevel(int8_t dbm) {
  if (dbm <= -11) return ESP_PWR_LVL_N12;
  if (dbm <= -8)  return ESP_PWR_LVL_N9;
  if (dbm <= -5)  return ESP_PWR_LVL_N6;
  if (dbm <= -2)  return ESP_PWR_LVL_N3;
  if (dbm <= 1)   return ESP_PWR_LVL_N0;
  if (dbm <= 4)   return ESP_PWR_LVL_P3;
  if (dbm <= 7)   return ESP_PWR_LVL_P6;
  return ESP_PWR_LVL_P9;
}

static int8_t normalizeDbm(int8_t dbm) {
  if (dbm <= -11) return -12;
  if (dbm <= -8)  return -9;
  if (dbm <= -5)  return -6;
  if (dbm <= -2)  return -3;
  if (dbm <= 1)   return 0;
  if (dbm <= 4)   return 3;
  if (dbm <= 7)   return 6;
  return 9;
}

static uint16_t readBatteryMv() {
  // Opcional: conecte divisor resistivo 100k/100k no GPIO0 para medir LiPo 3.7V.
  // Sem divisor conectado, retorna 0 (indica alimentacao USB/nao medido).
  return 0;
}

static void updateAdvertisingPacket() {
  if (!pAdv) return;

  PetGate::CollarPacket pkt{};
  pkt.companyId  = PetGate::COMPANY_ID;
  pkt.packetType = PetGate::PKT_COLLAR;
  pkt.seq        = pktSeq++;
  pkt.txPowerDbm = txPowerDbm;
  pkt.batteryMv  = readBatteryMv();
  pkt.nameHash   = PetGate::hashCollarName(collarName.c_str());
  pkt.flags      = 0x01;
  pkt.crc8       = PetGate::calcCrc8(reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt) - 1);

  NimBLEAdvertisementData advData;
  advData.setFlags(0x06); // LE General Discoverable + BR/EDR Not Supported
  advData.setManufacturerData(std::string(reinterpret_cast<const char*>(&pkt), sizeof(pkt)));
  // Inclui nome curto no pacote principal para ser lido tambem por scan passivo
  String shortNm = collarName.substring(0, 11);
  advData.setShortName(shortNm.c_str());

  pAdv->stop();
  pAdv->setAdvertisementData(advData);
  pAdv->start();
}

static void applyTxPower() {
  txPowerDbm = normalizeDbm(txPowerDbm);
  NimBLEDevice::setPower(dbmToPowerLevel(txPowerDbm), ESP_BLE_PWR_TYPE_ADV);
  NimBLEDevice::setPower(dbmToPowerLevel(txPowerDbm), ESP_BLE_PWR_TYPE_DEFAULT);
}

static void printStatus() {
  Serial.println("=== COLEIRA BLE (ESP32-C3 Super Mini) ===");
  Serial.printf("Nome BLE : %s (Hash: 0x%04X)\n", collarName.c_str(), PetGate::hashCollarName(collarName.c_str()));
  Serial.printf("MAC BLE  : %s\n", NimBLEDevice::getAddress().toString().c_str());
  Serial.printf("TxPower  : %d dBm\n", txPowerDbm);
  Serial.printf("Seq      : %u\n", pktSeq);
  Serial.println("Comandos : NAME=<nome> | TX=<-12,-9,-6,-3,0,3,6,9> | STATUS");
}

static void handleSerialLine(String line) {
  line.trim();
  if (line.length() == 0) return;

  if (line.equalsIgnoreCase("STATUS") || line.equalsIgnoreCase("HELP")) {
    printStatus();
    return;
  }

  if (line.startsWith("NAME=") || line.startsWith("name=")) {
    String newName = line.substring(5);
    newName.trim();
    if (newName.length() >= 1 && newName.length() <= 20) {
      collarName = newName;
      prefs.putString("name", collarName);
      updateAdvertisingPacket();
      Serial.printf("[OK] Nome alterado para: %s (Hash: 0x%04X)\n",
                    collarName.c_str(), PetGate::hashCollarName(collarName.c_str()));
    } else {
      Serial.println("[ERRO] Nome deve ter entre 1 e 20 caracteres.");
    }
    return;
  }

  if (line.startsWith("TX=") || line.startsWith("tx=")) {
    int val = line.substring(3).toInt();
    txPowerDbm = normalizeDbm((int8_t)val);
    prefs.putChar("tx", txPowerDbm);
    applyTxPower();
    updateAdvertisingPacket();
    Serial.printf("[OK] TxPower ajustado para: %d dBm\n", txPowerDbm);
    return;
  }

  Serial.println("[INFO] Comando desconhecido. Use: NAME=<nome>, TX=<dBm> ou STATUS");
}

void setup() {
  pinMode(LED_PIN, OUTPUT);
  setLed(false);

  Serial.begin(115200);
  delay(600);

  prefs.begin("petgate_c3", false);
  collarName = prefs.getString("name", "Coleira-Pet");
  txPowerDbm = normalizeDbm((int8_t)prefs.getChar("tx", 9));

  NimBLEDevice::init(collarName.c_str());
  applyTxPower();

  pAdv = NimBLEDevice::getAdvertising();
  // Intervalo ~200 ms (unidades de 0.625 ms: 320 * 0.625 = 200 ms)
  pAdv->setMinInterval(280);
  pAdv->setMaxInterval(340);
  pAdv->setScanResponse(false);

  updateAdvertisingPacket();
  printStatus();
}

void loop() {
  unsigned long now = millis();

  // Hardware BLE transmite continuamente a cada ~200 ms; atualiza seq/bateria a cada 2 s
  if (now - lastAdvUpdateMs >= 2000) {
    lastAdvUpdateMs = now;
    updateAdvertisingPacket();
  }

  // Heartbeat visual rapido no LED da placa C3 (pisca 30 ms a cada 2 s)
  if (!ledState && (now - lastLedMs >= 1970)) {
    ledState = true;
    lastLedMs = now;
    setLed(true);
  } else if (ledState && (now - lastLedMs >= 30)) {
    ledState = false;
    lastLedMs = now;
    setLed(false);
  }

  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialBuf.length() > 0) {
        handleSerialLine(serialBuf);
        serialBuf = "";
      }
    } else if (serialBuf.length() < 64) {
      serialBuf += c;
    }
  }

  delay(10);
}
