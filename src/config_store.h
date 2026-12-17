#pragma once
#include <Arduino.h>
#include <vector>
#include <map>

struct BrokerEndpoint {
  String host;
  uint16_t port = 1883;
  bool tls = false;
};

struct BrokerConfig {
  String name;
  std::vector<BrokerEndpoint> endpoints;
  std::vector<String> subs;
};

struct TileRow {
  String label;
  String valStr;
  uint16_t color = 0xFFFF; // TFT_WHITE
  bool blink = false;
  bool hasValue = false;
  uint32_t updatedMs = 0;
};

struct TileConfig {
  int col = 0;
  String topic;
  int center = 0;
  std::vector<String> fields;
  bool isWild = false;
  std::vector<int> wildPathIndices; // indices of '=' segments in topic
  // Runtime state
  uint32_t lastUpdateMs = 0;
  String lastTopic;
  std::vector<TileRow> rows;
};

struct ThresholdStep {
  bool hasMin = false;
  double minVal = 0.0;
  uint16_t color = 0xFFFF;
  bool blink = false;
  String trailing;
};

struct PropcamConfig {
  String name;
  String url;
};

struct AppConfig {
  int autoCycleSec = 0;
  int brightness = 100;
  std::vector<BrokerConfig> brokers;
  std::vector<TileConfig> tiles;
  std::map<String, std::vector<ThresholdStep>> thresholds;
  std::vector<PropcamConfig> propcams;
};

uint16_t colorNameTo565(const String& name);
bool loadConfigFromFS(AppConfig& cfg, String& errOut);
bool saveConfigRawToFS(const String& jsonStr, String& errOut);
