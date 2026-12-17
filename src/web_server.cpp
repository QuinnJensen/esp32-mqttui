#include "web_server.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <Update.h>
#include <esp_system.h>

static const char* resetReasonStr(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "UNKNOWN";
  }
}

void WebConfigServer::begin(AppConfig* cfg, MqttEngine* mqtt, DisplayUI* ui) {
  cfg_ = cfg;
  mqtt_ = mqtt;
  ui_ = ui;

  server_.on("/", HTTP_GET, [this]() {
    if (!LittleFS.exists("/index.html")) {
      server_.send(404, "text/plain", "Missing /index.html in LittleFS");
      return;
    }
    File f = LittleFS.open("/index.html", "r");
    server_.streamFile(f, "text/html");
    f.close();
  });

  server_.on("/api/config", HTTP_GET, [this]() {
    if (!LittleFS.exists("/config.json")) {
      server_.send(404, "application/json", "{\"error\":\"missing config.json\"}");
      return;
    }
    File f = LittleFS.open("/config.json", "r");
    server_.streamFile(f, "application/json");
    f.close();
  });

  server_.on("/api/config", HTTP_POST, [this]() {
    if (!server_.hasArg("plain")) {
      server_.send(400, "application/json", "{\"ok\":false,\"error\":\"empty body\"}");
      return;
    }
    String err;
    if (!saveConfigRawToFS(server_.arg("plain"), err)) {
      server_.send(400, "application/json", "{\"ok\":false,\"error\":\"" + err + "\"}");
      return;
    }
    mqtt_->lock();
    bool ok = loadConfigFromFS(*cfg_, err);
    mqtt_->unlock();
    if (!ok) {
      server_.send(500, "application/json", "{\"ok\":false,\"error\":\"" + err + "\"}");
      return;
    }
    mqtt_->reload();
    ui_->setBrightness(cfg_->brightness);
    if (ui_->currentTile() >= (int)cfg_->tiles.size()) {
      ui_->selectTile(0);
    }
    server_.send(200, "application/json", "{\"ok\":true}");
  });

  server_.on("/api/brightness", HTTP_POST, [this]() {
    int val = server_.hasArg("value") ? server_.arg("value").toInt() : 100;
    ui_->setBrightness(val);
    server_.send(200, "application/json", "{\"ok\":true,\"brightness\":" + String(ui_->brightness()) + "}");
  });

  server_.on("/api/flip", HTTP_POST, [this]() {
    bool f = server_.hasArg("value") ? (server_.arg("value").toInt() != 0) : !ui_->isFlipped();
    ui_->setFlip(f);
    server_.send(200, "application/json", "{\"ok\":true,\"flip\":" + String(ui_->isFlipped() ? "true" : "false") + "}");
  });

  server_.on("/api/reboot", HTTP_POST, [this]() {
    server_.send(200, "application/json", "{\"ok\":true}");
    delay(200);
    ESP.restart();
  });

  server_.on("/api/tile/select", HTTP_POST, [this]() {
    int idx = server_.hasArg("index") ? server_.arg("index").toInt() : 0;
    ui_->selectTile(idx);
    server_.send(200, "application/json", "{\"ok\":true,\"index\":" + String(ui_->currentTile()) + "}");
  });

  server_.on("/api/screenshot.bmp", HTTP_GET, [this]() {
    ui_->streamScreenshot(server_);
  });

  server_.on("/api/state", HTTP_GET, [this]() {
    DynamicJsonDocument doc(16384);
    mqtt_->lock();
    doc["activeTile"] = ui_->currentTile();
    doc["subPage"] = ui_->currentSubPage();
    doc["brightness"] = ui_->brightness();
    doc["flip"] = ui_->isFlipped();
    doc["vbat"] = roundf(ui_->readSupplyVoltage() * 100.0f) / 100.0f;
    doc["ip"] = WiFi.localIP().toString();
    doc["rssi"] = WiFi.RSSI();
    doc["heapFree"] = ESP.getFreeHeap();
    doc["uptimeSec"] = (uint32_t)(millis() / 1000UL);
    doc["resetReason"] = resetReasonStr(esp_reset_reason());
    doc["totalMsgs"] = mqtt_->totalMsgs();
    doc["lastTopic"] = mqtt_->lastTopic();

    JsonArray bArr = doc.createNestedArray("brokers");
    for (auto* b : mqtt_->brokers()) {
      JsonObject bo = bArr.createNestedObject();
      bo["name"] = b->cfg.name;
      bo["host"] = b->connected ? b->activeHost : (b->cfg.endpoints.empty() ? "" : b->cfg.endpoints[b->endpointIdx].host);
      bo["port"] = b->connected ? b->activePort : (b->cfg.endpoints.empty() ? 1883 : b->cfg.endpoints[b->endpointIdx].port);
      bo["tls"] = b->connected ? b->activeTls : false;
      bo["connected"] = b->connected;
    }

    JsonArray tArr = doc.createNestedArray("tiles");
    for (const auto& t : cfg_->tiles) {
      JsonObject to = tArr.createNestedObject();
      to["topic"] = t.topic;
      to["ageSec"] = (t.lastUpdateMs > 0) ? (int)((millis() - t.lastUpdateMs) / 1000) : -1;
      JsonArray rArr = to.createNestedArray("rows");
      for (const auto& r : t.rows) {
        JsonObject ro = rArr.createNestedObject();
        ro["label"] = r.label;
        ro["val"] = r.valStr;
        ro["blink"] = r.blink;
        ro["hasValue"] = r.hasValue;
      }
    }
    mqtt_->unlock();

    String out;
    serializeJson(doc, out);
    server_.send(200, "application/json", out);
  });

  Update.onProgress([this](size_t progress, size_t total) {
    size_t effectiveTotal = total;
    int contentLen = server_.clientContentLength();
    if (contentLen > 0 && (effectiveTotal == 0 || (size_t)contentLen < effectiveTotal)) {
      effectiveTotal = (size_t)contentLen;
    }
    ui_->showOtaProgress(progress, effectiveTotal);
  });
  httpUpdater_.setup(&server_, "/update");
  server_.begin();
  Serial.println("[WEB] HTTP server started on port 80");
}

void WebConfigServer::loop() {
  server_.handleClient();
}
