#include "config_store.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>

static const char* CONFIG_PATH = "/config.json";

uint16_t colorNameTo565(const String& name) {
  if (name == "red-fg")     return TFT_RED;
  if (name == "green-fg")   return TFT_GREEN;
  if (name == "yellow-fg")  return TFT_YELLOW;
  if (name == "blue-fg")    return 0x5DFF; // readable bright blue on black
  if (name == "cyan-fg")    return TFT_CYAN;
  if (name == "magenta-fg") return TFT_MAGENTA;
  if (name == "grey-fg" || name == "gray-fg") return 0x8410;
  return TFT_WHITE;
}

static void parseThresholdStep(JsonArray arr, bool isDefault, ThresholdStep& step) {
  step.hasMin = !isDefault;
  step.color = TFT_WHITE;
  step.blink = false;
  step.trailing = "";

  size_t startIdx = 0;
  if (!isDefault && arr.size() > 0) {
    step.minVal = arr[0].as<double>();
    startIdx = 1;
  }
  for (size_t i = startIdx; i < arr.size(); i++) {
    String s = arr[i].as<String>();
    if (s.startsWith("@")) {
      step.trailing = s.substring(1);
    } else if (s == "blink") {
      step.blink = true;
    } else if (s.endsWith("-fg")) {
      step.color = colorNameTo565(s);
    } else {
      // Unicode symbol or extra prefix; skip non-ASCII on GLCD font
      bool asciiOnly = true;
      for (size_t k = 0; k < s.length(); k++) {
        if ((uint8_t)s[k] >= 0x80) { asciiOnly = false; break; }
      }
      if (asciiOnly && s.length() > 0 && step.trailing.length() == 0) {
        step.trailing = s;
      }
    }
  }
}

static void initTileRuntime(TileConfig& t) {
  t.isWild = (t.topic.indexOf('+') >= 0 || t.topic.indexOf('=') >= 0);
  t.wildPathIndices.clear();
  t.rows.clear();
  t.lastUpdateMs = 0;
  t.lastTopic = "";

  if (t.isWild) {
    int seg = 0;
    int start = 0;
    while (start <= (int)t.topic.length()) {
      int slash = t.topic.indexOf('/', start);
      String part = (slash < 0) ? t.topic.substring(start) : t.topic.substring(start, slash);
      if (part == "=") t.wildPathIndices.push_back(seg);
      if (slash < 0) break;
      start = slash + 1;
      seg++;
    }
  } else {
    for (const auto& f : t.fields) {
      int c1 = f.indexOf(':');
      String path = (c1 >= 0) ? f.substring(0, c1) : f;
      int dot = path.lastIndexOf('.');
      String label = (dot >= 0) ? path.substring(dot + 1) : path;
      TileRow r;
      r.label = label;
      r.valStr = "--";
      r.color = 0x8410;
      r.hasValue = false;
      t.rows.push_back(r);
    }
  }
}

bool loadConfigFromFS(AppConfig& cfg, String& errOut) {
  if (!LittleFS.exists(CONFIG_PATH)) {
    errOut = "Missing /config.json";
    return false;
  }
  File f = LittleFS.open(CONFIG_PATH, "r");
  if (!f) {
    errOut = "Failed to open /config.json";
    return false;
  }
  DynamicJsonDocument doc(24576);
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) {
    errOut = String("JSON parse error: ") + err.c_str();
    return false;
  }

  cfg.autoCycleSec = doc["autoCycleSec"] | 0;
  cfg.brightness = doc.containsKey("brightness") ? (int)doc["brightness"] : 100;
  if (cfg.brightness < 0) cfg.brightness = 0;
  if (cfg.brightness > 100) cfg.brightness = 100;
  cfg.brokers.clear();
  for (JsonObject b : doc["brokers"].as<JsonArray>()) {
    BrokerConfig bc;
    bc.name = b["name"] | "broker";
    if (b.containsKey("endpoints") && b["endpoints"].is<JsonArray>()) {
      for (JsonVariant ev : b["endpoints"].as<JsonArray>()) {
        BrokerEndpoint ep;
        if (ev.is<JsonObject>()) {
          ep.host = ev["host"] | "";
          ep.port = ev["port"] | 1883;
          ep.tls = ev.containsKey("tls") ? ev["tls"].as<bool>() : (ep.port == 8883);
        } else {
          String s = ev.as<String>();
          int col = s.indexOf(':');
          if (col >= 0) {
            ep.host = s.substring(0, col);
            ep.port = (uint16_t)s.substring(col + 1).toInt();
          } else {
            ep.host = s;
            ep.port = 1883;
          }
          ep.tls = (ep.port == 8883);
        }
        if (ep.host.length() > 0) bc.endpoints.push_back(ep);
      }
    }
    if (bc.endpoints.empty()) {
      String h = b["host"] | "";
      if (h.length() > 0) {
        BrokerEndpoint ep;
        ep.host = h;
        ep.port = b["port"] | 1883;
        ep.tls = b.containsKey("tls") ? b["tls"].as<bool>() : (ep.port == 8883);
        bc.endpoints.push_back(ep);
      }
    }
    for (JsonVariant s : b["subs"].as<JsonArray>()) {
      bc.subs.push_back(s.as<String>());
    }
    if (!bc.endpoints.empty()) cfg.brokers.push_back(bc);
  }

  cfg.tiles.clear();
  for (JsonObject t : doc["tiles"].as<JsonArray>()) {
    TileConfig tc;
    tc.col = t["col"] | 0;
    tc.topic = t["topic"] | "";
    tc.center = t["center"] | 0;
    for (JsonVariant fld : t["fields"].as<JsonArray>()) {
      tc.fields.push_back(fld.as<String>());
    }
    if (tc.topic.length() > 0) {
      initTileRuntime(tc);
      cfg.tiles.push_back(tc);
    }
  }

  cfg.thresholds.clear();
  JsonObject thObj = doc["thresholds"].as<JsonObject>();
  for (JsonPair kv : thObj) {
    std::vector<ThresholdStep> steps;
    JsonArray arr = kv.value().as<JsonArray>();
    for (size_t i = 0; i < arr.size(); i++) {
      ThresholdStep step;
      parseThresholdStep(arr[i].as<JsonArray>(), i == 0, step);
      steps.push_back(step);
    }
    cfg.thresholds[String(kv.key().c_str())] = steps;
  }

  cfg.propcams.clear();
  for (JsonObject pc : doc["propcams"].as<JsonArray>()) {
    PropcamConfig p;
    p.name = pc["name"] | "";
    p.url = pc["url"] | "";
    if (p.url.length() > 0) {
      if (p.name.length() == 0) p.name = "cam" + String(cfg.propcams.size() + 1);
      cfg.propcams.push_back(p);
    }
  }

  return true;
}

bool saveConfigRawToFS(const String& jsonStr, String& errOut) {
  DynamicJsonDocument doc(24576);
  DeserializationError err = deserializeJson(doc, jsonStr);
  if (err) {
    errOut = String("Invalid JSON: ") + err.c_str();
    return false;
  }
  File f = LittleFS.open(CONFIG_PATH, "w");
  if (!f) {
    errOut = "Failed to open /config.json for write";
    return false;
  }
  serializeJsonPretty(doc, f);
  f.close();
  return true;
}
