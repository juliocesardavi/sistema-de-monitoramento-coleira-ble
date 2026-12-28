#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <NimBLEDevice.h>
#include <ArduinoJson.h>
#include <PetGateProtocol.h>

#include "alerts.h"
#include "web_ui.h"

#ifndef LED_PIN
#define LED_PIN 2
#endif

// ============================================================================
// Configuracoes persistentes (NVS)
// ============================================================================
struct SystemConfig {
  // Padrao inicial otimizado para teste em bancada (1 metro);
  // na interface web existe o botao "Preset Quintal (6 m)" para a instalacao final.
  int8_t  a1Strong   = -56;
  int8_t  a1Weak     = -65;
  int8_t  a2Strong   = -56;
  int8_t  a2Weak     = -65;
  uint8_t emaPct     = 40;  // 0.40
  uint8_t confirmDs  = 15;  // 1.5 s
  uint8_t lossDs     = 40;  // 4.0 s

  String collarName  = "Coleira-Pet";
  String petName     = "Dog";
  bool   filterHash  = false; // false no primeiro teste facilita pareamento imediato

  String wifiSsid    = "";
  String wifiPass    = "";
  String mdnsHost    = "coleira";
};

enum class FsmState : uint8_t {
  DENTRO_QUINTAL = 0,
  SAINDO_PORTAO,
  FORA_FUGIU,
  ENTRANDO_PORTAO
};

enum class SignalLevel : uint8_t {
  WEAK = 0,
  STRONG
};

enum class AnchorZone : uint8_t {
  NONE = 0,
  A1,
  A2
};

struct NearbyCollar {
  bool     used = false;
  char     mac[18] = {0};
  char     name[24] = {0};
  uint16_t hash = 0;
  int8_t   rssi = -100;
  int8_t   txPower = 0;
  unsigned long lastSeenMs = 0;
};

struct LogEntry {
  uint32_t id = 0;
  unsigned long tsMs = 0;
  char cat[8] = {0};
  char msg[140] = {0};
};

struct GateEvent {
  char timeStr[16] = {0};
  char msg[120] = {0};
};

static constexpr unsigned long A2_OFFLINE_TIMEOUT_MS = 20000;
static constexpr unsigned long SCAN_HEAL_TIMEOUT_MS  = 6000;
static constexpr unsigned long FRESH_PACKET_MS       = 1800;
static constexpr int8_t        DOMINANCE_MARGIN_DB   = 10;
static constexpr size_t MAX_LOGS = 80;
static constexpr size_t MAX_EVENTS = 10;
static constexpr size_t MAX_NEARBY = 6;

static portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

static Preferences prefs;
static WebServer server(80);
static AlertManager alertMgr;
static SystemConfig sysCfg;
static AlertConfig alertCfg;

// Telemetria BLE protegida por gMux
static PetGate::RssiFilter a1Filter;
static unsigned long lastA1CollarSeenMs = 0;

static unsigned long lastA2SeenMs = 0;
static int8_t a2LinkRssi = PetGate::RSSI_ABSENT;
static int8_t a2CollarRaw = PetGate::RSSI_ABSENT;
static int8_t a2CollarFilt = PetGate::RSSI_ABSENT;
static uint8_t a2CollarAgeDs = 255;
static bool a2CollarSeen = false;
static bool a2WasOnline = false;

static NearbyCollar nearbyList[MAX_NEARBY];

// FSM e Trajetoria Direcional (A1 -> A2 = saindo | A2 -> A1 = entrando / dentro de casa)
static FsmState fsmState = FsmState::DENTRO_QUINTAL;
static SignalLevel a1Level = SignalLevel::WEAK;
static SignalLevel a2Level = SignalLevel::WEAK;
static AnchorZone prevZone = AnchorZone::NONE;
static AnchorZone lastZone = AnchorZone::A1;
static unsigned long weakBothSinceMs = 0;

// Logs e Eventos
static LogEntry logRing[MAX_LOGS];
static size_t logHead = 0;
static size_t logCount = 0;
static uint32_t nextLogId = 1;

static GateEvent eventRing[MAX_EVENTS];
static size_t eventCount = 0;

// BLE handles
static NimBLEAdvertising* pAdv = nullptr;
static NimBLEScan* pScan = nullptr;
static uint8_t syncSeq = 0;
static unsigned long lastFsmStepMs = 0;
static unsigned long lastBleDebugMs = 0;
static unsigned long lastScanHealMs = 0;
static bool wifiReconnectRequested = false;

static inline unsigned long elapsedMs(unsigned long now, unsigned long past) {
  if (past == 0) return 999999UL;
  if ((long)(now - past) < 0) return 0UL;
  return now - past;
}

// ============================================================================
// Utilitarios de Log e Eventos
// ============================================================================
static String formatUptime(unsigned long ms) {
  unsigned long s = ms / 1000UL;
  unsigned long hh = (s / 3600UL) % 24UL;
  unsigned long mm = (s / 60UL) % 60UL;
  unsigned long ss = s % 60UL;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", hh, mm, ss);
  return String(buf);
}

static void addLog(const char* cat, const String& msg) {
  unsigned long now = millis();
  portENTER_CRITICAL(&gMux);
  LogEntry& e = logRing[logHead];
  e.id = nextLogId++;
  e.tsMs = now;
  strlcpy(e.cat, cat, sizeof(e.cat));
  strlcpy(e.msg, msg.c_str(), sizeof(e.msg));
  logHead = (logHead + 1) % MAX_LOGS;
  if (logCount < MAX_LOGS) logCount++;
  portEXIT_CRITICAL(&gMux);

  Serial.printf("[%s][%s] %s\n", formatUptime(now).c_str(), cat, msg.c_str());
}

static void addGateEvent(const String& msg) {
  String ts = formatUptime(millis());
  for (size_t i = MAX_EVENTS - 1; i > 0; --i) {
    eventRing[i] = eventRing[i - 1];
  }
  strlcpy(eventRing[0].timeStr, ts.c_str(), sizeof(eventRing[0].timeStr));
  strlcpy(eventRing[0].msg, msg.c_str(), sizeof(eventRing[0].msg));
  if (eventCount < MAX_EVENTS) eventCount++;
}

static const char* fsmToStr(FsmState st) {
  switch (st) {
    case FsmState::DENTRO_QUINTAL:  return "DENTRO_QUINTAL";
    case FsmState::SAINDO_PORTAO:   return "SAINDO_PORTAO";
    case FsmState::FORA_FUGIU:      return "FORA_FUGIU";
    case FsmState::ENTRANDO_PORTAO: return "ENTRANDO_PORTAO";
  }
  return "DENTRO_QUINTAL";
}

static const char* zoneToStr(AnchorZone z) {
  switch (z) {
    case AnchorZone::A1: return "A1";
    case AnchorZone::A2: return "A2";
    default:             return "--";
  }
}

static String trajectoryStr() {
  if (prevZone != AnchorZone::NONE && lastZone != AnchorZone::NONE) {
    return String(zoneToStr(prevZone)) + " -> " + String(zoneToStr(lastZone));
  }
  return String(zoneToStr(lastZone));
}

// ============================================================================
// Persistencia NVS
// ============================================================================
static void loadConfig() {
  prefs.begin("petgate_a1", true);
  sysCfg.a1Strong   = (int8_t)prefs.getChar("a1s", -56);
  sysCfg.a1Weak     = (int8_t)prefs.getChar("a1w", -65);
  sysCfg.a2Strong   = (int8_t)prefs.getChar("a2s", -56);
  sysCfg.a2Weak     = (int8_t)prefs.getChar("a2w", -65);
  sysCfg.emaPct     = prefs.getUChar("ema", 40);
  sysCfg.confirmDs  = prefs.getUChar("conf", 15);
  sysCfg.lossDs     = prefs.getUChar("loss", 40);
  sysCfg.collarName = prefs.getString("cname", "Coleira-Pet");
  sysCfg.petName    = prefs.getString("pname", "Dog");
  sysCfg.filterHash = prefs.getBool("fhash", false);
  sysCfg.wifiSsid   = prefs.getString("ssid", "");
  sysCfg.wifiPass   = prefs.getString("wpass", "");
  sysCfg.mdnsHost   = prefs.getString("mdns", "coleira");

  alertCfg.tgEnabled       = prefs.getBool("tgEn", false);
  alertCfg.tgToken         = prefs.getString("tgTok", "");
  alertCfg.tgChatId        = prefs.getString("tgChat", "");
  alertCfg.waEnabled       = prefs.getBool("waEn", false);
  alertCfg.waMode          = prefs.getString("waMode", "callmebot");
  alertCfg.waPhone         = prefs.getString("waPh", "");
  alertCfg.waApiKey        = prefs.getString("waKey", "");
  alertCfg.waWebhookUrl    = prefs.getString("waUrl", "");
  alertCfg.notifyEscape    = prefs.getBool("nEsc", true);
  alertCfg.notifyReturn    = prefs.getBool("nRet", true);
  alertCfg.notifyA2Offline = prefs.getBool("nA2", true);
  prefs.end();
}

static void saveConfig() {
  prefs.begin("petgate_a1", false);
  prefs.putChar("a1s", sysCfg.a1Strong);
  prefs.putChar("a1w", sysCfg.a1Weak);
  prefs.putChar("a2s", sysCfg.a2Strong);
  prefs.putChar("a2w", sysCfg.a2Weak);
  prefs.putUChar("ema", sysCfg.emaPct);
  prefs.putUChar("conf", sysCfg.confirmDs);
  prefs.putUChar("loss", sysCfg.lossDs);
  prefs.putString("cname", sysCfg.collarName);
  prefs.putString("pname", sysCfg.petName);
  prefs.putBool("fhash", sysCfg.filterHash);
  prefs.putString("ssid", sysCfg.wifiSsid);
  prefs.putString("wpass", sysCfg.wifiPass);
  prefs.putString("mdns", sysCfg.mdnsHost);

  prefs.putBool("tgEn", alertCfg.tgEnabled);
  prefs.putString("tgTok", alertCfg.tgToken);
  prefs.putString("tgChat", alertCfg.tgChatId);
  prefs.putBool("waEn", alertCfg.waEnabled);
  prefs.putString("waMode", alertCfg.waMode);
  prefs.putString("waPh", alertCfg.waPhone);
  prefs.putString("waKey", alertCfg.waApiKey);
  prefs.putString("waUrl", alertCfg.waWebhookUrl);
  prefs.putBool("nEsc", alertCfg.notifyEscape);
  prefs.putBool("nRet", alertCfg.notifyReturn);
  prefs.putBool("nA2", alertCfg.notifyA2Offline);
  prefs.end();
}

// ============================================================================
// BLE Scan Callback (Coleira 0x01 + Ancora 2 0x02)
// ============================================================================
static void recordNearbyCollar(const char* mac, const char* name, uint16_t hash, int8_t rssi, int8_t tx) {
  unsigned long now = millis();
  int slot = -1;
  int oldestIdx = 0;
  unsigned long oldestMs = ULONG_MAX;

  for (size_t i = 0; i < MAX_NEARBY; ++i) {
    if (nearbyList[i].used && strcmp(nearbyList[i].mac, mac) == 0) {
      slot = (int)i;
      break;
    }
    if (!nearbyList[i].used && slot < 0) {
      slot = (int)i;
    }
    if (nearbyList[i].used && nearbyList[i].lastSeenMs < oldestMs) {
      oldestMs = nearbyList[i].lastSeenMs;
      oldestIdx = (int)i;
    }
  }
  if (slot < 0) slot = oldestIdx;

  NearbyCollar& n = nearbyList[slot];
  n.used = true;
  strlcpy(n.mac, mac, sizeof(n.mac));
  if (name && name[0] != '\0') strlcpy(n.name, name, sizeof(n.name));
  n.hash = hash;
  n.rssi = rssi;
  n.txPower = tx;
  n.lastSeenMs = now;
}

class Anchor1ScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice* dev) override {
    if (!dev || !dev->haveManufacturerData()) return;
    std::string mfg = dev->getManufacturerData();
    const uint8_t* data = reinterpret_cast<const uint8_t*>(mfg.data());
    size_t len = mfg.size();
    int8_t rssi = (int8_t)dev->getRSSI();

    // 1) Pacote da Coleira (0x01)
    PetGate::CollarPacket cpkt{};
    if (PetGate::verifyCollarPacket(data, len, cpkt)) {
      std::string macStr = dev->getAddress().toString();
      std::string devName = dev->haveName() ? dev->getName() : "";
      uint16_t targetHash = PetGate::hashCollarName(sysCfg.collarName.c_str());

      portENTER_CRITICAL(&gMux);
      recordNearbyCollar(macStr.c_str(), devName.c_str(), cpkt.nameHash, rssi, cpkt.txPowerDbm);
      bool matches = (!sysCfg.filterHash) || (targetHash == 0) || (cpkt.nameHash == targetHash);
      if (matches) {
        float alpha = (float)sysCfg.emaPct / 100.0f;
        a1Filter.push(rssi, alpha);
        lastA1CollarSeenMs = millis();
      }
      portEXIT_CRITICAL(&gMux);
      return;
    }

    // 2) Pacote Telemetria da Ancora 2 (0x02)
    PetGate::Anchor2Packet a2pkt{};
    if (PetGate::verifyAnchor2Packet(data, len, a2pkt)) {
      portENTER_CRITICAL(&gMux);
      lastA2SeenMs = millis();
      a2LinkRssi = rssi;
      a2CollarRaw = a2pkt.rssiRaw;
      a2CollarFilt = a2pkt.rssiFilt;
      a2CollarAgeDs = a2pkt.ageDs;
      a2CollarSeen = (a2pkt.flags & PetGate::A2_FLAG_COLLAR_SEEN) != 0;
      portEXIT_CRITICAL(&gMux);
    }
  }
};

static Anchor1ScanCallbacks a1ScanCallbacks;

static void updateSyncAdvertising() {
  if (!pAdv) return;

  PetGate::Anchor1SyncPacket spkt{};
  spkt.companyId     = PetGate::COMPANY_ID;
  spkt.packetType    = PetGate::PKT_ANCHOR1_SYN;
  spkt.seq           = syncSeq++;
  spkt.targetHash    = PetGate::hashCollarName(sysCfg.collarName.c_str());
  spkt.emaAlphaPct   = sysCfg.emaPct;
  spkt.lossTimeoutDs = sysCfg.lossDs;
  spkt.flags         = sysCfg.filterHash ? PetGate::A1_FLAG_FILTER_HASH : 0;
  spkt.crc8          = PetGate::calcCrc8(reinterpret_cast<const uint8_t*>(&spkt), sizeof(spkt) - 1);

  NimBLEAdvertisementData advData;
  advData.setFlags(0x06);
  advData.setManufacturerData(std::string(reinterpret_cast<const char*>(&spkt), sizeof(spkt)));

  pAdv->stop();
  pAdv->setAdvertisementData(advData);
  pAdv->start();
}

// ============================================================================
// Maquina de Estados (FSM)
// ============================================================================
static SignalLevel evalHysteresis(SignalLevel cur, int8_t rssi, int8_t strongThr, int8_t weakThr) {
  if (rssi >= strongThr) return SignalLevel::STRONG;
  if (rssi <= weakThr) return SignalLevel::WEAK;
  return cur;
}

static void stepFsm(unsigned long /*unusedNow*/) {
  unsigned long lossMs = (unsigned long)sysCfg.lossDs * 100UL;
  unsigned long confirmMs = (unsigned long)sysCfg.confirmDs * 100UL;

  portENTER_CRITICAL(&gMux);
  unsigned long now = millis();
  unsigned long a1AgeMs = elapsedMs(now, lastA1CollarSeenMs);
  bool a1Seen = (lastA1CollarSeenMs > 0) && (a1AgeMs <= lossMs);
  if (!a1Seen && a1Filter.hasData()) a1Filter.reset(PetGate::RSSI_ABSENT);
  int8_t rA1 = a1Seen ? a1Filter.filtered() : PetGate::RSSI_ABSENT;

  unsigned long a2LinkAgeMs = elapsedMs(now, lastA2SeenMs);
  bool a2Online = (lastA2SeenMs > 0) && (a2LinkAgeMs <= A2_OFFLINE_TIMEOUT_MS);
  bool a2Seen = a2Online && a2CollarSeen;
  unsigned long a2AgeMs = a2Seen ? ((unsigned long)a2CollarAgeDs * 100UL + a2LinkAgeMs) : 999999UL;
  if (a2AgeMs > lossMs) a2Seen = false;
  int8_t rA2 = a2Seen ? a2CollarFilt : PetGate::RSSI_ABSENT;
  portEXIT_CRITICAL(&gMux);

  // Monitoramento de conexao com a Ancora 2
  if (a2Online && !a2WasOnline) {
    a2WasOnline = true;
    addLog("BLE", "Ancora 2 (Portao) CONECTADA via BLE (Link: " + String(a2LinkRssi) + " dBm).");
    addGateEvent("Ancora 2 conectada via BLE.");
  } else if (!a2Online && a2WasOnline) {
    a2WasOnline = false;
    addLog("ALERT", "Ancora 2 (Portao) ficou OFFLINE (sem heartbeat BLE).");
    addGateEvent("AVISO: Ancora 2 ficou offline!");
    if (alertCfg.notifyA2Offline) {
      alertMgr.enqueue("A2_OFFLINE", sysCfg.petName, sysCfg.collarName,
                       "AVISO PetGate: Ancora 2 (Portao) perdeu conexao BLE com a Ancora 1!",
                       rA1, PetGate::RSSI_ABSENT, ALERT_CH_ALL);
    }
  }

  a1Level = evalHysteresis(a1Level, rA1, sysCfg.a1Strong, sysCfg.a1Weak);
  a2Level = a2Online ? evalHysteresis(a2Level, rA2, sysCfg.a2Strong, sysCfg.a2Weak) : SignalLevel::WEAK;

  if (!a2Online) {
    weakBothSinceMs = 0;
    return;
  }

  // Determina a zona dominante ATUAL usando apenas pacotes FRESCOS (< 1.8s),
  // evitando que uma ancora congelada no timeout sobrescreva a trajetoria real.
  bool a1Fresh = a1Seen && (a1AgeMs <= FRESH_PACKET_MS);
  bool a2Fresh = a2Seen && (a2AgeMs <= FRESH_PACKET_MS);

  AnchorZone curZone = AnchorZone::NONE;
  if (a1Fresh && !a2Fresh) {
    curZone = AnchorZone::A1;
  } else if (a2Fresh && !a1Fresh) {
    curZone = AnchorZone::A2;
  } else if (a1Fresh && a2Fresh) {
    if (a1Level == SignalLevel::STRONG && a2Level == SignalLevel::WEAK) {
      curZone = AnchorZone::A1;
    } else if (a2Level == SignalLevel::STRONG && a1Level == SignalLevel::WEAK) {
      curZone = AnchorZone::A2;
    } else if (rA1 >= (int8_t)(rA2 + DOMINANCE_MARGIN_DB)) {
      curZone = AnchorZone::A1;
    } else if (rA2 >= (int8_t)(rA1 + DOMINANCE_MARGIN_DB)) {
      curZone = AnchorZone::A2;
    }
  }

  // Atualiza historico direcional (A1 -> A2 ou A2 -> A1) sempre que mudar de ancora dominante
  if (curZone != AnchorZone::NONE && curZone != lastZone) {
    prevZone = lastZone;
    lastZone = curZone;
    addLog("FSM", "Trajetoria: " + trajectoryStr() + " (A1=" + String(rA1) + " A2=" + String(rA2) + ")");
  }

  bool pathA1toA2 = (prevZone == AnchorZone::A1 && lastZone == AnchorZone::A2);
  bool bothGone   = (a1Level == SignalLevel::WEAK && a2Level == SignalLevel::WEAK && !a1Fresh && !a2Fresh);

  if (fsmState == FsmState::DENTRO_QUINTAL) {
    if (pathA1toA2 && curZone == AnchorZone::A2) {
      // Caminho A1 -> A2 detectado: cao foi em direcao ao portao
      fsmState = FsmState::SAINDO_PORTAO;
      weakBothSinceMs = 0;
      addLog("FSM", "DENTRO -> SAINDO_PORTAO (Trajetoria A1 -> A2)");
      addGateEvent(sysCfg.petName + " foi de A1 para A2 (portao).");
    } else if (pathA1toA2 && bothGone) {
      // Passou rapido A1 -> A2 e desapareceu
      if (weakBothSinceMs == 0) weakBothSinceMs = now;
      if (now - weakBothSinceMs >= confirmMs) {
        fsmState = FsmState::FORA_FUGIU;
        weakBothSinceMs = 0;
        String msg = "ALERTA FUGA! " + sysCfg.petName + " (" + sysCfg.collarName + ") fez A1 -> A2 e sumiu! A1=" + String(rA1) + "dBm A2=" + String(rA2) + "dBm";
        addLog("ALERT", msg);
        addGateEvent("FUGIU: " + sysCfg.petName + " (A1 -> A2 -> sumiu)!");
        if (alertCfg.notifyEscape) {
          alertMgr.enqueue("FUGIU", sysCfg.petName, sysCfg.collarName, msg, rA1, rA2, ALERT_CH_ALL);
        }
      }
    } else {
      // Se lastZone == A1 (ex: A2 -> A1 -> sumiu dentro de casa, ou ficou em A1 e sumiu),
      // permanece DENTRO_QUINTAL e nunca dispara fuga!
      weakBothSinceMs = 0;
    }
  } else if (fsmState == FsmState::SAINDO_PORTAO) {
    if (curZone == AnchorZone::A1) {
      // Caminho inverteu para A2 -> A1: voltou para dentro de casa/quintal!
      fsmState = FsmState::DENTRO_QUINTAL;
      weakBothSinceMs = 0;
      addLog("FSM", "Saida cancelada (A2 -> A1): " + sysCfg.petName + " voltou para dentro.");
      addGateEvent(sysCfg.petName + " voltou de A2 para A1 (dentro).");
    } else if (bothGone && lastZone == AnchorZone::A2) {
      // Estava em A1 -> A2 e desapareceu -> FUGIU!
      if (weakBothSinceMs == 0) weakBothSinceMs = now;
      if (now - weakBothSinceMs >= confirmMs) {
        fsmState = FsmState::FORA_FUGIU;
        weakBothSinceMs = 0;
        String msg = "ALERTA FUGA! " + sysCfg.petName + " (" + sysCfg.collarName + ") saiu pelo portao (A1 -> A2 -> sumiu)!";
        addLog("ALERT", msg);
        addGateEvent("FUGIU: " + sysCfg.petName + " saiu pelo portao!");
        if (alertCfg.notifyEscape) {
          alertMgr.enqueue("FUGIU", sysCfg.petName, sysCfg.collarName, msg, rA1, rA2, ALERT_CH_ALL);
        }
      }
    } else {
      weakBothSinceMs = 0;
    }
  } else if (fsmState == FsmState::FORA_FUGIU) {
    if (curZone == AnchorZone::A2) {
      fsmState = FsmState::ENTRANDO_PORTAO;
      weakBothSinceMs = 0;
      addLog("FSM", "FORA -> ENTRANDO_PORTAO (detectado em A2=" + String(rA2) + ")");
      addGateEvent(sysCfg.petName + " detectado na A2 (retornando).");
    } else if (curZone == AnchorZone::A1) {
      fsmState = FsmState::DENTRO_QUINTAL;
      weakBothSinceMs = 0;
      String msg = "RETORNO: " + sysCfg.petName + " voltou para dentro (A1=" + String(rA1) + "dBm).";
      addLog("FSM", msg);
      addGateEvent("ENTROU: " + sysCfg.petName + " voltou para dentro.");
      if (alertCfg.notifyReturn) {
        alertMgr.enqueue("ENTROU", sysCfg.petName, sysCfg.collarName, msg, rA1, rA2, ALERT_CH_ALL);
      }
    }
  } else if (fsmState == FsmState::ENTRANDO_PORTAO) {
    if (curZone == AnchorZone::A1) {
      // Caminho A2 -> A1 confirmado: ENTROU! (Se sumir depois, lastZone==A1 -> dentro de casa!)
      fsmState = FsmState::DENTRO_QUINTAL;
      weakBothSinceMs = 0;
      String msg = "RETORNO CONFIRMADO: " + sysCfg.petName + " (" + sysCfg.collarName + ") entrou (A2 -> A1)!";
      addLog("FSM", msg);
      addGateEvent("ENTROU: " + sysCfg.petName + " (A2 -> A1)!");
      if (alertCfg.notifyReturn) {
        alertMgr.enqueue("ENTROU", sysCfg.petName, sysCfg.collarName, msg, rA1, rA2, ALERT_CH_ALL);
      }
    } else if (bothGone) {
      if (weakBothSinceMs == 0) weakBothSinceMs = now;
      if (now - weakBothSinceMs >= confirmMs) {
        fsmState = FsmState::FORA_FUGIU;
        weakBothSinceMs = 0;
        addLog("FSM", "Retorno cancelado: passou em A2 e afastou-se.");
      }
    } else {
      weakBothSinceMs = 0;
    }
  }
}

// ============================================================================
// Wi-Fi STA + AP Fallback
// ============================================================================
static void connectWifi() {
  WiFi.disconnect(true, false);
  delay(150);

  if (sysCfg.wifiSsid.length() > 0) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(sysCfg.wifiSsid.c_str(), sysCfg.wifiPass.c_str());
    addLog("SYS", "Conectando ao Wi-Fi: " + sysCfg.wifiSsid);

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - start) < 12000) {
      delay(250);
    }

    if (WiFi.status() == WL_CONNECTED) {
      addLog("SYS", "Wi-Fi conectado! IP: " + WiFi.localIP().toString());
      if (sysCfg.mdnsHost.length() > 0 && MDNS.begin(sysCfg.mdnsHost.c_str())) {
        addLog("SYS", "mDNS ativo: http://" + sysCfg.mdnsHost + ".local");
      }
      return;
    }
    addLog("SYS", "Falha no Wi-Fi STA. Ativando AP de configuracao...");
  }

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("Coleira-Ancora1", "12345678");
  addLog("SYS", "AP ativo: SSID=Coleira-Ancora1 | Senha=12345678 | IP=" + WiFi.softAPIP().toString());
}

// ============================================================================
// Rotas HTTP (Web UI + API REST)
// ============================================================================
static void setupWebServer() {
  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
  });

  server.on("/api/status", HTTP_GET, []() {
    unsigned long now = millis();
    unsigned long lossMs = (unsigned long)sysCfg.lossDs * 100UL;

    JsonDocument doc;
    doc["fsm"] = fsmToStr(fsmState);
    doc["traj"] = trajectoryStr();
    doc["lastZone"] = zoneToStr(lastZone);
    doc["pet"] = sysCfg.petName;
    doc["collar"] = sysCfg.collarName;
    doc["wifiOk"] = (WiFi.status() == WL_CONNECTED);
    doc["wifiRssi"] = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -100;
    doc["ip"] = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : WiFi.softAPIP().toString();

    portENTER_CRITICAL(&gMux);
    now = millis();
    unsigned long a1Age = elapsedMs(now, lastA1CollarSeenMs);
    bool a1Seen = (lastA1CollarSeenMs > 0) && (a1Age <= lossMs);
    int8_t rA1f = a1Seen ? a1Filter.filtered() : PetGate::RSSI_ABSENT;
    int8_t rA1r = a1Seen ? a1Filter.raw() : PetGate::RSSI_ABSENT;

    unsigned long a2LinkAge = elapsedMs(now, lastA2SeenMs);
    bool a2On = (lastA2SeenMs > 0) && (a2LinkAge <= A2_OFFLINE_TIMEOUT_MS);
    bool a2S = a2On && a2CollarSeen;
    int8_t rA2f = a2S ? a2CollarFilt : PetGate::RSSI_ABSENT;
    int8_t rA2r = a2S ? a2CollarRaw : PetGate::RSSI_ABSENT;
    unsigned long a2Age = (unsigned long)a2CollarAgeDs * 100UL;
    int8_t linkR = a2LinkRssi;

    NearbyCollar nCopy[MAX_NEARBY];
    memcpy(nCopy, nearbyList, sizeof(nearbyList));
    portEXIT_CRITICAL(&gMux);

    JsonObject a1 = doc["a1"].to<JsonObject>();
    a1["seen"] = a1Seen;
    a1["filt"] = rA1f;
    a1["raw"] = rA1r;
    a1["ageMs"] = a1Age;
    a1["level"] = (a1Level == SignalLevel::STRONG) ? "FORTE" : "FRACA";

    JsonObject a2 = doc["a2"].to<JsonObject>();
    a2["online"] = a2On;
    a2["seen"] = a2S;
    a2["filt"] = rA2f;
    a2["raw"] = rA2r;
    a2["ageMs"] = a2Age;
    a2["linkRssi"] = linkR;
    a2["level"] = (a2Level == SignalLevel::STRONG) ? "FORTE" : "FRACA";

    JsonObject thr = doc["thr"].to<JsonObject>();
    thr["a1s"] = sysCfg.a1Strong;
    thr["a1w"] = sysCfg.a1Weak;
    thr["a2s"] = sysCfg.a2Strong;
    thr["a2w"] = sysCfg.a2Weak;

    JsonArray evs = doc["events"].to<JsonArray>();
    for (size_t i = 0; i < eventCount; ++i) {
      JsonObject o = evs.add<JsonObject>();
      o["t"] = eventRing[i].timeStr;
      o["m"] = eventRing[i].msg;
    }

    JsonArray nbs = doc["nearby"].to<JsonArray>();
    for (size_t i = 0; i < MAX_NEARBY; ++i) {
      if (nCopy[i].used && elapsedMs(now, nCopy[i].lastSeenMs) < 15000) {
        JsonObject o = nbs.add<JsonObject>();
        char hbuf[8];
        snprintf(hbuf, sizeof(hbuf), "%04X", nCopy[i].hash);
        o["mac"] = nCopy[i].mac;
        o["name"] = nCopy[i].name;
        o["hash"] = hbuf;
        o["rssi"] = nCopy[i].rssi;
        o["tx"] = nCopy[i].txPower;
      }
    }

    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.on("/api/config", HTTP_GET, []() {
    JsonDocument doc;
    doc["a1Strong"] = sysCfg.a1Strong;
    doc["a1Weak"] = sysCfg.a1Weak;
    doc["a2Strong"] = sysCfg.a2Strong;
    doc["a2Weak"] = sysCfg.a2Weak;
    doc["emaPct"] = sysCfg.emaPct;
    doc["confirmDs"] = sysCfg.confirmDs;
    doc["lossDs"] = sysCfg.lossDs;
    doc["collarName"] = sysCfg.collarName;
    doc["petName"] = sysCfg.petName;
    doc["filterHash"] = sysCfg.filterHash;
    doc["ssid"] = sysCfg.wifiSsid;
    doc["mdns"] = sysCfg.mdnsHost;

    doc["tgEnabled"] = alertCfg.tgEnabled;
    doc["tgToken"] = alertCfg.tgToken;
    doc["tgChatId"] = alertCfg.tgChatId;
    doc["waEnabled"] = alertCfg.waEnabled;
    doc["waMode"] = alertCfg.waMode;
    doc["waPhone"] = alertCfg.waPhone;
    doc["waApiKey"] = alertCfg.waApiKey;
    doc["waWebhookUrl"] = alertCfg.waWebhookUrl;
    doc["notifyEscape"] = alertCfg.notifyEscape;
    doc["notifyReturn"] = alertCfg.notifyReturn;
    doc["notifyA2Offline"] = alertCfg.notifyA2Offline;

    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.on("/api/config/rssi", HTTP_POST, []() {
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain")) == DeserializationError::Ok) {
      sysCfg.a1Strong  = (int8_t)(doc["a1Strong"] | sysCfg.a1Strong);
      sysCfg.a1Weak    = (int8_t)(doc["a1Weak"] | sysCfg.a1Weak);
      sysCfg.a2Strong  = (int8_t)(doc["a2Strong"] | sysCfg.a2Strong);
      sysCfg.a2Weak    = (int8_t)(doc["a2Weak"] | sysCfg.a2Weak);
      sysCfg.emaPct    = (uint8_t)(doc["emaPct"] | sysCfg.emaPct);
      sysCfg.confirmDs = (uint8_t)(doc["confirmDs"] | sysCfg.confirmDs);
      sysCfg.lossDs    = (uint8_t)(doc["lossDs"] | sysCfg.lossDs);
      saveConfig();
      updateSyncAdvertising();
      addLog("SYS", "RSSI salvo: A1(" + String(sysCfg.a1Strong) + "/" + String(sysCfg.a1Weak) +
                    ") A2(" + String(sysCfg.a2Strong) + "/" + String(sysCfg.a2Weak) + ")");
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/config/collar", HTTP_POST, []() {
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain")) == DeserializationError::Ok) {
      String cn = doc["collarName"] | sysCfg.collarName;
      String pn = doc["petName"] | sysCfg.petName;
      if (cn.length() > 0) sysCfg.collarName = cn;
      if (pn.length() > 0) sysCfg.petName = pn;
      sysCfg.filterHash = doc["filterHash"] | sysCfg.filterHash;
      saveConfig();
      updateSyncAdvertising();
      addLog("SYS", "Coleira atualizada: " + sysCfg.collarName + " (Pet: " + sysCfg.petName + ")");
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/config/network", HTTP_POST, []() {
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain")) == DeserializationError::Ok) {
      sysCfg.wifiSsid = String((const char*)(doc["ssid"] | sysCfg.wifiSsid.c_str()));
      String newPass = String((const char*)(doc["pass"] | ""));
      if (newPass.length() > 0) sysCfg.wifiPass = newPass;
      String md = String((const char*)(doc["mdns"] | sysCfg.mdnsHost.c_str()));
      if (md.length() > 0) sysCfg.mdnsHost = md;
      saveConfig();
      wifiReconnectRequested = true;
      addLog("SYS", "Wi-Fi salvo. Reconectando em " + sysCfg.wifiSsid);
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/config/alerts", HTTP_POST, []() {
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain")) == DeserializationError::Ok) {
      portENTER_CRITICAL(&gMux);
      alertCfg.tgEnabled       = doc["tgEnabled"] | alertCfg.tgEnabled;
      alertCfg.tgToken         = String((const char*)(doc["tgToken"] | alertCfg.tgToken.c_str()));
      alertCfg.tgChatId        = String((const char*)(doc["tgChatId"] | alertCfg.tgChatId.c_str()));
      alertCfg.waEnabled       = doc["waEnabled"] | alertCfg.waEnabled;
      alertCfg.waMode          = String((const char*)(doc["waMode"] | alertCfg.waMode.c_str()));
      alertCfg.waPhone         = String((const char*)(doc["waPhone"] | alertCfg.waPhone.c_str()));
      alertCfg.waApiKey        = String((const char*)(doc["waApiKey"] | alertCfg.waApiKey.c_str()));
      alertCfg.waWebhookUrl    = String((const char*)(doc["waWebhookUrl"] | alertCfg.waWebhookUrl.c_str()));
      alertCfg.notifyEscape    = doc["notifyEscape"] | alertCfg.notifyEscape;
      alertCfg.notifyReturn    = doc["notifyReturn"] | alertCfg.notifyReturn;
      alertCfg.notifyA2Offline = doc["notifyA2Offline"] | alertCfg.notifyA2Offline;
      portEXIT_CRITICAL(&gMux);
      saveConfig();
      addLog("SYS", "Configuracoes de Alertas (Telegram/WhatsApp) salvas.");
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/alerts/test", HTTP_POST, []() {
    JsonDocument doc;
    uint8_t ch = ALERT_CH_ALL;
    if (deserializeJson(doc, server.arg("plain")) == DeserializationError::Ok) {
      String c = String((const char*)(doc["channel"] | "all"));
      if (c == "telegram") ch = ALERT_CH_TELEGRAM;
      else if (c == "whatsapp") ch = ALERT_CH_WHATSAPP;
    }
    String msg = "Teste PetGate BLE: Ancora 1 online monitorando " + sysCfg.petName + " (" + sysCfg.collarName + ").";
    alertMgr.enqueue("TESTE", sysCfg.petName, sysCfg.collarName, msg, a1Filter.filtered(), a2CollarFilt, ch);
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/fsm/set", HTTP_POST, []() {
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain")) == DeserializationError::Ok) {
      String st = String((const char*)(doc["state"] | ""));
      if (st == "DENTRO_QUINTAL") {
        fsmState = FsmState::DENTRO_QUINTAL;
        prevZone = AnchorZone::NONE;
        lastZone = AnchorZone::A1;
      } else if (st == "FORA_FUGIU") {
        fsmState = FsmState::FORA_FUGIU;
        prevZone = AnchorZone::NONE;
        lastZone = AnchorZone::NONE;
      }
      weakBothSinceMs = 0;
      addLog("FSM", "Estado ajustado manualmente para: " + String(fsmToStr(fsmState)));
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/logs", HTTP_GET, []() {
    uint32_t since = server.hasArg("since") ? (uint32_t)server.arg("since").toInt() : 0;
    JsonDocument doc;
    JsonArray items = doc["items"].to<JsonArray>();

    portENTER_CRITICAL(&gMux);
    size_t start = (logCount == MAX_LOGS) ? logHead : 0;
    for (size_t i = 0; i < logCount; ++i) {
      const LogEntry& e = logRing[(start + i) % MAX_LOGS];
      if (e.id > since) {
        JsonObject o = items.add<JsonObject>();
        o["id"] = e.id;
        o["t"] = formatUptime(e.tsMs);
        o["c"] = e.cat;
        o["m"] = e.msg;
      }
    }
    portEXIT_CRITICAL(&gMux);

    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.begin();
}

// ============================================================================
// Setup & Loop
// ============================================================================
void setup() {
  // Requisito: LED D2 (GPIO 2) da Ancora 1 sempre ligado!
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);

  Serial.begin(115200);
  delay(400);
  Serial.println("\n=== ANCORA 1 - QUINTAL / MASTER (COM19) ===");

  loadConfig();
  alertMgr.begin(&alertCfg, &gMux, addLog);

  // Inicializa Wi-Fi (STA ou fallback AP Coleira-Ancora1)
  connectWifi();
  setupWebServer();

  // Inicializa NimBLE com coexistencia Wi-Fi + BLE equilibrada
  NimBLEDevice::init("Ancora1-Quintal");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9, ESP_BLE_PWR_TYPE_ADV);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9, ESP_BLE_PWR_TYPE_DEFAULT);

  pAdv = NimBLEDevice::getAdvertising();
  pAdv->setMinInterval(160); // 100 ms (transmissao continua em hardware)
  pAdv->setMaxInterval(220); // 137 ms
  pAdv->setScanResponse(false);

  pScan = NimBLEDevice::getScan();
  pScan->setAdvertisedDeviceCallbacks(&a1ScanCallbacks, true);
  pScan->setActiveScan(false);  // Scan passivo: evita colisoes TX BLE x Wi-Fi
  pScan->setInterval(100);      // 62.5 ms — equilibrado para coexistir com Wi-Fi
  pScan->setWindow(50);         // 50% duty cycle
  pScan->setDuplicateFilter(false);
  pScan->setMaxResults(0);

  updateSyncAdvertising();
  pScan->start(0, nullptr, false);

  addLog("SYS", "Ancora 1 pronta! LED D2 ligado. BLE Scan + Sync ativos.");
  addGateEvent("Ancora 1 inicializada (Modo Teste 1m).");
}

void loop() {
  unsigned long now = millis();

  server.handleClient();

  if (wifiReconnectRequested) {
    wifiReconnectRequested = false;
    connectWifi();
  }

  // Garante scan BLE continuo + auto-recuperacao caso coexistencia Wi-Fi/TLS pause o scan
  if (pScan && !pScan->isScanning()) {
    pScan->start(0, nullptr, false);
  }
  portENTER_CRITICAL(&gMux);
  unsigned long nowChk = millis();
  unsigned long a2SilenceMs = (lastA2SeenMs > 0) ? elapsedMs(nowChk, lastA2SeenMs) : nowChk;
  portEXIT_CRITICAL(&gMux);
  if (pScan && a2SilenceMs >= SCAN_HEAL_TIMEOUT_MS && (nowChk - lastScanHealMs) >= SCAN_HEAL_TIMEOUT_MS) {
    lastScanHealMs = nowChk;
    pScan->stop();
    pScan->start(0, nullptr, false);
  }

  // Executa a Maquina de Estados a cada 150 ms
  if (now - lastFsmStepMs >= 150) {
    lastFsmStepMs = now;
    stepFsm(now);
  }

  // Log periodico BLE a cada 2 segundos para depuracao
  if (now - lastBleDebugMs >= 2000) {
    lastBleDebugMs = now;
    unsigned long lossMs = (unsigned long)sysCfg.lossDs * 100UL;
    portENTER_CRITICAL(&gMux);
    unsigned long nowLog = millis();
    bool a1S = (lastA1CollarSeenMs > 0) && (elapsedMs(nowLog, lastA1CollarSeenMs) <= lossMs);
    int8_t r1 = a1S ? a1Filter.filtered() : PetGate::RSSI_ABSENT;
    bool a2On = (lastA2SeenMs > 0) && (elapsedMs(nowLog, lastA2SeenMs) <= A2_OFFLINE_TIMEOUT_MS);
    int8_t r2 = (a2On && a2CollarSeen) ? a2CollarFilt : PetGate::RSSI_ABSENT;
    portEXIT_CRITICAL(&gMux);

    addLog("BLE", "A1=" + String(r1) + "dBm(" + String(a1Level == SignalLevel::STRONG ? "FORTE" : "FRACA") +
                  ") | A2=" + (a2On ? (String(r2) + "dBm(" + String(a2Level == SignalLevel::STRONG ? "FORTE" : "FRACA") + ")") : "OFFLINE") +
                  " | Traj=" + trajectoryStr() + " | FSM=" + String(fsmToStr(fsmState)));
  }

  delay(5);
}
