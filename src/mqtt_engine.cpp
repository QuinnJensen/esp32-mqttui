#include "mqtt_engine.h"
#include <WiFi.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <algorithm>
#include <TFT_eSPI.h>

static void splitSegments(const String& s, std::vector<String>& out) {
  out.clear();
  int start = 0;
  while (start <= (int)s.length()) {
    int slash = s.indexOf('/', start);
    if (slash < 0) {
      out.push_back(s.substring(start));
      break;
    }
    out.push_back(s.substring(start, slash));
    start = slash + 1;
  }
}

static bool matchWildTopic(const String& pattern, const String& topic,
                           const std::vector<int>& pathIndices, String& keyOut) {
  std::vector<String> pSegs, tSegs;
  splitSegments(pattern, pSegs);
  splitSegments(topic, tSegs);
  if (pSegs.size() != tSegs.size()) return false;
  for (size_t i = 0; i < pSegs.size(); i++) {
    if (pSegs[i] == "+" || pSegs[i] == "=") continue;
    if (pSegs[i] != tSegs[i]) return false;
  }
  keyOut = "";
  for (size_t i = 0; i < pathIndices.size(); i++) {
    int idx = pathIndices[i];
    if (idx >= 0 && idx < (int)tSegs.size()) {
      if (keyOut.length() > 0) keyOut += ":";
      keyOut += tSegs[idx];
    }
  }
  return true;
}

static JsonVariant findProperty(const String& path, JsonVariant obj) {
  if (obj.isNull() || !obj.is<JsonObject>()) return JsonVariant();

  // Try direct dotted path traversal from obj
  JsonVariant cur = obj;
  int start = 0;
  bool foundDirect = true;
  while (start <= (int)path.length()) {
    int dot = path.indexOf('.', start);
    String part = (dot < 0) ? path.substring(start) : path.substring(start, dot);
    if (!cur.is<JsonObject>() || !cur.as<JsonObject>().containsKey(part)) {
      foundDirect = false;
      break;
    }
    cur = cur[part];
    if (dot < 0) break;
    start = dot + 1;
  }
  if (foundDirect && !cur.isNull()) return cur;

  // Recursive fallback into nested objects (matches mqttui.js)
  for (JsonPair kv : obj.as<JsonObject>()) {
    if (kv.value().is<JsonObject>()) {
      JsonVariant nested = findProperty(path, kv.value());
      if (!nested.isNull()) return nested;
    }
  }
  return JsonVariant();
}

static void formatField(const AppConfig* cfg, const String& fieldSpec, const JsonVariant& val,
                        String& valOut, uint16_t& colorOut, bool& blinkOut) {
  int c1 = fieldSpec.indexOf(':');
  int c2 = (c1 >= 0) ? fieldSpec.indexOf(':', c1 + 1) : -1;
  String fmt = (c1 >= 0) ? ((c2 >= 0) ? fieldSpec.substring(c1 + 1, c2) : fieldSpec.substring(c1 + 1)) : "";
  String thresh = (c2 >= 0) ? fieldSpec.substring(c2 + 1) : "";

  bool negate = false;
  if (fmt.startsWith("-")) {
    negate = true;
    fmt = fmt.substring(1);
  }

  double numVal = 0.0;
  bool isNum = val.is<float>() || val.is<double>() || val.is<int>() || val.is<long>();
  if (isNum) {
    numVal = val.as<double>();
    if (negate) numVal = -numVal;
  } else if (val.is<bool>()) {
    isNum = true;
    numVal = val.as<bool>() ? 1.0 : 0.0;
  }

  char buf[64];
  if (fmt.length() > 1 && fmt.startsWith("%")) {
    if (isNum) {
      if (fmt.indexOf('d') >= 0 || fmt.indexOf('u') >= 0 || fmt.indexOf('x') >= 0) {
        snprintf(buf, sizeof(buf), fmt.c_str(), (long)round(numVal));
      } else {
        snprintf(buf, sizeof(buf), fmt.c_str(), numVal);
      }
      valOut = String(buf);
    } else {
      valOut = val.as<String>();
    }
  } else {
    if (val.is<bool>()) {
      valOut = val.as<bool>() ? "true" : "false";
    } else if (isNum) {
      if (val.is<int>() || val.is<long>()) {
        valOut = String((long)numVal);
      } else {
        snprintf(buf, sizeof(buf), "%.2f", numVal);
        // Trim trailing zeros if clean
        valOut = String(buf);
        if (valOut.indexOf('.') >= 0) {
          while (valOut.endsWith("0")) valOut.remove(valOut.length() - 1);
          if (valOut.endsWith(".")) valOut.remove(valOut.length() - 1);
        }
      }
    } else {
      valOut = val.as<String>();
    }
    if (fmt.length() > 0) {
      valOut += " " + fmt;
    }
  }

  colorOut = TFT_WHITE;
  blinkOut = false;
  String trailing = "";

  if (thresh.length() > 0 && cfg->thresholds.count(thresh)) {
    const auto& steps = cfg->thresholds.at(thresh);
    if (!steps.empty()) {
      colorOut = steps[0].color;
      blinkOut = steps[0].blink;
      double cmp = isNum ? numVal : val.as<String>().toDouble();
      for (size_t i = 1; i < steps.size(); i++) {
        if (cmp >= steps[i].minVal) {
          colorOut = steps[i].color;
          blinkOut = steps[i].blink;
          trailing = steps[i].trailing;
        }
      }
    }
  }
  if (trailing.length() > 0) {
    valOut += trailing;
  }
}

void MqttEngine::begin(AppConfig* cfg) {
  cfg_ = cfg;
  if (!mutex_) mutex_ = xSemaphoreCreateMutex();
  reloadPending_ = true;
  if (!taskHandle_) {
    xTaskCreatePinnedToCore(taskEntry, "mqtt_task", 8192, this, 1, &taskHandle_, 0);
  }
}

void MqttEngine::lock() {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
}

void MqttEngine::unlock() {
  if (mutex_) xSemaphoreGive(mutex_);
}

void MqttEngine::clearBrokers() {
  for (auto* b : brokers_) {
    if (b->client) {
      b->client->disconnect();
      delete b->client;
    }
    delete b;
  }
  brokers_.clear();
}

void MqttEngine::reload() {
  reloadPending_ = true;
}

void MqttEngine::taskEntry(void* arg) {
  static_cast<MqttEngine*>(arg)->taskLoop();
}

void MqttEngine::loop() {
  // Handled asynchronously in mqtt_task on Core 0
}

void MqttEngine::loadPsk() {
  pskIdent_ = "";
  pskKey_ = "";
  if (!LittleFS.exists("/psk.json")) {
    Serial.println("[MQTT] No /psk.json found");
    return;
  }
  File f = LittleFS.open("/psk.json", "r");
  if (!f) return;
  StaticJsonDocument<512> doc;
  if (!deserializeJson(doc, f)) {
    pskIdent_ = doc["ident"] | "";
    pskKey_ = doc["key"] | "";
  }
  f.close();
  Serial.printf("[MQTT] TLS-PSK ident='%s' key_len=%u\n", pskIdent_.c_str(), (unsigned)pskKey_.length());
}

void MqttEngine::taskLoop() {
  for (;;) {
    if (reloadPending_) {
      reloadPending_ = false;
      lock();
      loadPsk();
      clearBrokers();
      if (cfg_) {
        for (const auto& bc : cfg_->brokers) {
          if (bc.endpoints.empty()) continue;
          BrokerState* bs = new BrokerState();
          bs->cfg = bc;
          if (hasTlsPsk()) {
            bs->tlsNet.setPreSharedKey(pskIdent_.c_str(), pskKey_.c_str());
          }
          bs->tlsNet.setTimeout(5000);
          bs->tlsNet.setHandshakeTimeout(10);
          bs->plainNet.setTimeout(1500);
          bs->client = new PubSubClient(bs->plainNet);
          bs->client->setBufferSize(2048);
          bs->client->setSocketTimeout(1);
          bs->client->setCallback([this](char* topic, byte* payload, unsigned int len) {
            this->onMessage(topic, payload, len);
          });
          brokers_.push_back(bs);
        }
      }
      unlock();
    }

    if (WiFi.status() != WL_CONNECTED) {
      for (auto* b : brokers_) b->connected = false;
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }

    uint32_t now = millis();
    for (auto* b : brokers_) {
      if (reloadPending_) break;
      if (!b->client || b->cfg.endpoints.empty()) continue;
      if (b->client->connected()) {
        b->connected = true;
        b->client->loop();
      } else {
        b->connected = false;
        // Wait 5s only after a full round of all endpoints has been tried
        if (b->endpointIdx == 0 && b->lastRoundMs != 0 && (now - b->lastRoundMs < 5000)) {
          continue;
        }

        const auto& ep = b->cfg.endpoints[b->endpointIdx];
        if (ep.tls && !hasTlsPsk()) {
          Serial.printf("[MQTT] Skipping TLS-PSK endpoint %s:%u (missing /psk.json)\n", ep.host.c_str(), ep.port);
          b->endpointIdx = (b->endpointIdx + 1) % b->cfg.endpoints.size();
          if (b->endpointIdx == 0) b->lastRoundMs = millis();
          continue;
        }

        b->client->setClient(ep.tls ? static_cast<Client&>(b->tlsNet) : static_cast<Client&>(b->plainNet));
        b->client->setServer(ep.host.c_str(), ep.port);
        b->client->setSocketTimeout(ep.tls ? 3 : 1);

        uint64_t mac = ESP.getEfuseMac();
        char macHex[13];
        snprintf(macHex, sizeof(macHex), "%04x%08lx", (unsigned)((mac >> 32) & 0xFFFF), (unsigned long)(uint32_t)mac);
        String cid = "esp32-mqttui-" + b->cfg.name + "-" + String(macHex);
        Serial.printf("[MQTT] Trying %s -> %s:%u%s\n",
                      b->cfg.name.c_str(), ep.host.c_str(), ep.port, ep.tls ? " (TLS-PSK)" : "");
        bool tlsOk = true;
        if (ep.tls) {
          b->tlsNet.stop();
          b->tlsNet.setPlainStart();
          tlsOk = b->tlsNet.connect(ep.host.c_str(), ep.port) && b->tlsNet.startTLS();
        }
        if (tlsOk && b->client->connect(cid.c_str())) {
          b->connected = true;
          b->activeHost = ep.host;
          b->activePort = ep.port;
          b->activeTls = ep.tls;
          for (const auto& sub : b->cfg.subs) {
            b->client->subscribe(sub.c_str());
          }
          Serial.printf("[MQTT] Connected to %s (%s:%u%s)\n",
                        b->cfg.name.c_str(), ep.host.c_str(), ep.port, ep.tls ? " TLS-PSK" : "");
        } else {
          if (ep.tls) {
            char errBuf[128] = {0};
            b->tlsNet.lastError(errBuf, sizeof(errBuf));
            Serial.printf("[MQTT] TLS-PSK failed: pubsub=%d tls_err=%s\n", b->client->state(), errBuf);
          }
          b->endpointIdx = (b->endpointIdx + 1) % b->cfg.endpoints.size();
          if (b->endpointIdx == 0) b->lastRoundMs = millis();
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

bool MqttEngine::anyConnected() const {
  for (auto* b : brokers_) if (b->connected) return true;
  return false;
}

bool MqttEngine::allConnected() const {
  if (brokers_.empty()) return false;
  for (auto* b : brokers_) if (!b->connected) return false;
  return true;
}

void MqttEngine::onMessage(const char* topic, const uint8_t* payload, unsigned int length) {
  if (!cfg_) return;
  DynamicJsonDocument doc(4096);
  DeserializationError err = deserializeJson(doc, payload, length);
  if (err) return;

  JsonVariant obj = doc.as<JsonVariant>();
  String topStr(topic);
  lock();
  lastTopic_ = topStr;
  lastMsgMs_ = millis();
  totalMsgs_++;

  for (auto& tile : cfg_->tiles) {
    if (!tile.isWild && tile.topic == topStr) {
      updateExactTile(tile, topStr, obj);
    } else if (tile.isWild) {
      String key;
      if (matchWildTopic(tile.topic, topStr, tile.wildPathIndices, key)) {
        updateWildTile(tile, topStr, obj);
      }
    }
  }
  unlock();
}

void MqttEngine::updateExactTile(TileConfig& tile, const String& topic, const JsonVariant& obj) {
  uint32_t now = millis();
  tile.lastUpdateMs = now;
  tile.lastTopic = topic;

  for (size_t i = 0; i < tile.fields.size() && i < tile.rows.size(); i++) {
    int c1 = tile.fields[i].indexOf(':');
    String path = (c1 >= 0) ? tile.fields[i].substring(0, c1) : tile.fields[i];
    JsonVariant val = findProperty(path, obj);
    if (!val.isNull()) {
      formatField(cfg_, tile.fields[i], val, tile.rows[i].valStr, tile.rows[i].color, tile.rows[i].blink);
      tile.rows[i].hasValue = true;
      tile.rows[i].updatedMs = now;
    }
  }
}

void MqttEngine::updateWildTile(TileConfig& tile, const String& topic, const JsonVariant& obj) {
  if (tile.fields.empty()) return;
  const String& spec = tile.fields[0];
  int c1 = spec.indexOf(':');
  String path = (c1 >= 0) ? spec.substring(0, c1) : spec;
  JsonVariant val = findProperty(path, obj);
  if (val.isNull()) return;

  String key;
  if (!matchWildTopic(tile.topic, topic, tile.wildPathIndices, key)) return;
  if (key.length() == 0) key = topic;

  uint32_t now = millis();
  tile.lastUpdateMs = now;
  tile.lastTopic = topic;

  int foundIdx = -1;
  for (size_t i = 0; i < tile.rows.size(); i++) {
    if (tile.rows[i].label == key) {
      foundIdx = (int)i;
      break;
    }
  }
  if (foundIdx < 0) {
    if (tile.rows.size() >= 24) return; // bound memory
    TileRow r;
    r.label = key;
    tile.rows.push_back(r);
    std::sort(tile.rows.begin(), tile.rows.end(), [](const TileRow& a, const TileRow& b) {
      return a.label < b.label;
    });
    for (size_t i = 0; i < tile.rows.size(); i++) {
      if (tile.rows[i].label == key) { foundIdx = (int)i; break; }
    }
  }
  if (foundIdx >= 0) {
    formatField(cfg_, spec, val, tile.rows[foundIdx].valStr, tile.rows[foundIdx].color, tile.rows[foundIdx].blink);
    tile.rows[foundIdx].hasValue = true;
    tile.rows[foundIdx].updatedMs = now;
  }
}
