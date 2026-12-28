#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

struct AlertConfig {
  bool tgEnabled = false;
  String tgToken = "";
  String tgChatId = "";

  bool waEnabled = false;
  String waMode = "callmebot"; // "callmebot" ou "webhook"
  String waPhone = "";
  String waApiKey = "";
  String waWebhookUrl = "";

  bool notifyEscape = true;
  bool notifyReturn = true;
  bool notifyA2Offline = true;
};

struct AlertJob {
  char event[20];
  char pet[32];
  char collar[32];
  char message[220];
  int8_t rssiA1;
  int8_t rssiA2;
  uint8_t channelMask; // bit0=Telegram, bit1=WhatsApp
};

static constexpr uint8_t ALERT_CH_TELEGRAM = 0x01;
static constexpr uint8_t ALERT_CH_WHATSAPP = 0x02;
static constexpr uint8_t ALERT_CH_ALL      = 0x03;

// Callback fornecido pelo main.cpp para registrar logs no console web/serial
using AlertLogFn = void (*)(const char* cat, const String& msg);

class AlertManager {
 public:
  void begin(AlertConfig* cfg, portMUX_TYPE* cfgMux, AlertLogFn logFn) {
    cfg_ = cfg;
    cfgMux_ = cfgMux;
    logFn_ = logFn;
    queue_ = xQueueCreate(8, sizeof(AlertJob));
    if (queue_) {
      xTaskCreatePinnedToCore(taskEntry, "AlertTask", 8192, this, 1, &taskHandle_, 0);
    }
  }

  bool enqueue(const char* event, const String& pet, const String& collar,
               const String& message, int8_t rssiA1, int8_t rssiA2,
               uint8_t channelMask = ALERT_CH_ALL) {
    if (!queue_) return false;
    AlertJob job{};
    strlcpy(job.event, event, sizeof(job.event));
    strlcpy(job.pet, pet.c_str(), sizeof(job.pet));
    strlcpy(job.collar, collar.c_str(), sizeof(job.collar));
    strlcpy(job.message, message.c_str(), sizeof(job.message));
    job.rssiA1 = rssiA1;
    job.rssiA2 = rssiA2;
    job.channelMask = channelMask;
    return xQueueSend(queue_, &job, 0) == pdTRUE;
  }

 private:
  AlertConfig* cfg_ = nullptr;
  portMUX_TYPE* cfgMux_ = nullptr;
  AlertLogFn logFn_ = nullptr;
  QueueHandle_t queue_ = nullptr;
  TaskHandle_t taskHandle_ = nullptr;

  static String urlEncode(const String& s) {
    String out;
    out.reserve(s.length() * 2);
    const char* hex = "0123456789ABCDEF";
    for (size_t i = 0; i < s.length(); ++i) {
      uint8_t c = (uint8_t)s[i];
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
        out += (char)c;
      } else if (c == ' ') {
        out += "%20";
      } else {
        out += '%';
        out += hex[(c >> 4) & 0x0F];
        out += hex[c & 0x0F];
      }
    }
    return out;
  }

  void log(const char* cat, const String& msg) {
    if (logFn_) logFn_(cat, msg);
  }

  void sendTelegram(const AlertConfig& c, const AlertJob& job) {
    if (c.tgToken.length() < 10 || c.tgChatId.length() < 2) {
      log("ALERT", "Telegram ignorado: Token ou Chat ID nao configurados.");
      return;
    }

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(8000);

    String url = "https://api.telegram.org/bot" + c.tgToken + "/sendMessage";
    if (!http.begin(client, url)) {
      log("ALERT", "Telegram erro: falha ao iniciar conexao HTTPS.");
      return;
    }
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    String body = "chat_id=" + urlEncode(c.tgChatId) + "&text=" + urlEncode(String(job.message));
    int code = http.POST(body);
    http.end();

    if (code >= 200 && code < 300) {
      log("ALERT", "Telegram enviado com sucesso (HTTP " + String(code) + ").");
    } else {
      log("ALERT", "Telegram falhou (HTTP " + String(code) + "). Verifique Token/ChatID e Wi-Fi.");
    }
  }

  void sendWhatsApp(const AlertConfig& c, const AlertJob& job) {
    WiFiClientSecure tlsClient;
    tlsClient.setInsecure();
    WiFiClient plainClient;
    HTTPClient http;
    http.setTimeout(8000);

    if (c.waMode == "webhook") {
      if (c.waWebhookUrl.length() < 8) {
        log("ALERT", "WhatsApp Webhook ignorado: URL nao configurada.");
        return;
      }
      bool isHttps = c.waWebhookUrl.startsWith("https://");
      bool ok = isHttps ? http.begin(tlsClient, c.waWebhookUrl)
                        : http.begin(plainClient, c.waWebhookUrl);
      if (!ok) {
        log("ALERT", "WhatsApp Webhook erro ao abrir URL.");
        return;
      }
      http.addHeader("Content-Type", "application/json");
      if (c.waApiKey.length() > 0) {
        http.addHeader("apikey", c.waApiKey);
        http.addHeader("Authorization", "Bearer " + c.waApiKey);
      }

      JsonDocument doc;
      doc["event"]   = job.event;
      doc["pet"]     = job.pet;
      doc["collar"]  = job.collar;
      doc["phone"]   = c.waPhone;
      doc["message"] = job.message;
      doc["rssi_a1"] = job.rssiA1;
      doc["rssi_a2"] = job.rssiA2;
      String payload;
      serializeJson(doc, payload);

      int code = http.POST(payload);
      http.end();
      if (code >= 200 && code < 300) {
        log("ALERT", "WhatsApp Webhook enviado (HTTP " + String(code) + ").");
      } else {
        log("ALERT", "WhatsApp Webhook falhou (HTTP " + String(code) + ").");
      }
      return;
    }

    // Padrao: CallMeBot (https://www.callmebot.com/blog/free-api-whatsapp-messages/)
    if (c.waPhone.length() < 8 || c.waApiKey.length() < 3) {
      log("ALERT", "WhatsApp CallMeBot ignorado: Telefone ou API Key nao configurados.");
      return;
    }

    String url = "https://api.callmebot.com/whatsapp.php?phone=" + urlEncode(c.waPhone) +
                 "&text=" + urlEncode(String(job.message)) +
                 "&apikey=" + urlEncode(c.waApiKey);
    if (!http.begin(tlsClient, url)) {
      log("ALERT", "WhatsApp CallMeBot erro ao iniciar HTTPS.");
      return;
    }
    int code = http.GET();
    http.end();
    if (code >= 200 && code < 300) {
      log("ALERT", "WhatsApp (CallMeBot) enviado com sucesso (HTTP " + String(code) + ").");
    } else {
      log("ALERT", "WhatsApp (CallMeBot) falhou (HTTP " + String(code) + ").");
    }
  }

  void processJob(const AlertJob& job) {
    if (WiFi.status() != WL_CONNECTED) {
      log("ALERT", "Sem Wi-Fi STA conectado: alerta nao enviado (" + String(job.event) + ").");
      return;
    }

    // Copia segura da configuracao atual
    AlertConfig snap;
    if (cfgMux_) portENTER_CRITICAL(cfgMux_);
    snap = *cfg_;
    if (cfgMux_) portEXIT_CRITICAL(cfgMux_);

    if ((job.channelMask & ALERT_CH_TELEGRAM) && (snap.tgEnabled || job.channelMask == ALERT_CH_TELEGRAM)) {
      sendTelegram(snap, job);
    }
    if ((job.channelMask & ALERT_CH_WHATSAPP) && (snap.waEnabled || job.channelMask == ALERT_CH_WHATSAPP)) {
      sendWhatsApp(snap, job);
    }
  }

  static void taskEntry(void* arg) {
    auto* self = static_cast<AlertManager*>(arg);
    AlertJob job{};
    for (;;) {
      if (xQueueReceive(self->queue_, &job, portMAX_DELAY) == pdTRUE) {
        self->processJob(job);
      }
    }
  }
};
