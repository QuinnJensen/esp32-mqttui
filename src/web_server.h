#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <HTTPUpdateServer.h>
#include "config_store.h"
#include "mqtt_engine.h"
#include "display_ui.h"

class WebConfigServer {
public:
  void begin(AppConfig* cfg, MqttEngine* mqtt, DisplayUI* ui);
  void loop();

private:
  AppConfig* cfg_ = nullptr;
  MqttEngine* mqtt_ = nullptr;
  DisplayUI* ui_ = nullptr;
  WebServer server_{80};
  HTTPUpdateServer httpUpdater_;
};
