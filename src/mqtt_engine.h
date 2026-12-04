#pragma once
#include <Arduino.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config_store.h"
#include <vector>

struct BrokerState {
  BrokerConfig cfg;
  WiFiClient plainNet;
  WiFiClientSecure tlsNet;
  PubSubClient* client = nullptr;
  size_t endpointIdx = 0;
  String activeHost;
  uint16_t activePort = 0;
  bool activeTls = false;
  uint32_t lastRoundMs = 0;
  bool connected = false;
  uint32_t msgCount = 0;
};

class MqttEngine {
public:
  void begin(AppConfig* cfg);
  void reload();
  void loop(); // no-op when background task is running

  void lock();
  void unlock();

  const std::vector<BrokerState*>& brokers() const { return brokers_; }
  String lastTopic() const { return lastTopic_; }
  uint32_t lastMsgMs() const { return lastMsgMs_; }
  uint32_t totalMsgs() const { return totalMsgs_; }
  bool anyConnected() const;
  bool allConnected() const;
  bool hasTlsPsk() const { return pskIdent_.length() > 0 && pskKey_.length() > 0; }

private:
  static void taskEntry(void* arg);
  void taskLoop();
  void loadPsk();
  void clearBrokers();
  void onMessage(const char* topic, const uint8_t* payload, unsigned int length);
  void updateExactTile(TileConfig& tile, const String& topic, const JsonVariant& obj);
  void updateWildTile(TileConfig& tile, const String& topic, const JsonVariant& obj);

  AppConfig* cfg_ = nullptr;
  std::vector<BrokerState*> brokers_;
  String pskIdent_;
  String pskKey_;
  SemaphoreHandle_t mutex_ = nullptr;
  TaskHandle_t taskHandle_ = nullptr;
  volatile bool reloadPending_ = false;
  String lastTopic_;
  uint32_t lastMsgMs_ = 0;
  uint32_t totalMsgs_ = 0;
};
