#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <WiFiManager.h>
#include "config_store.h"
#include "mqtt_engine.h"
#include "display_ui.h"
#include "web_server.h"
#include "propcam.h"

AppConfig gConfig;
MqttEngine gMqtt;
PropcamClient gCam;
DisplayUI gDisplay;
WebConfigServer gWeb;

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== ESP32 MQTTUI Boot ===");

  gDisplay.begin(&gConfig, &gMqtt, &gCam);
  gDisplay.showSplash("Mounting LittleFS...");

  if (!LittleFS.begin(true)) {
    gDisplay.showSplash("LittleFS FAILED!");
    Serial.println("[FS] LittleFS mount failed");
    return;
  }

  String err;
  if (!loadConfigFromFS(gConfig, err)) {
    Serial.printf("[CFG] %s\n", err.c_str());
    gDisplay.showSplash("Config error:", err);
  } else {
    Serial.printf("[CFG] Loaded %u brokers, %u tiles\n",
                  (unsigned)gConfig.brokers.size(), (unsigned)gConfig.tiles.size());
  }

  gDisplay.showSplash("Connecting WiFi...", "Portal AP: ESP32-MQTTUI");
  WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
      Serial.printf("[WIFI] Disconnected reason=%d\n", info.wifi_sta_disconnected.reason);
    }
  });

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.setMinSecurity(WIFI_AUTH_WPA_PSK);
  {
    wifi_config_t conf;
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK && conf.sta.ssid[0] != 0) {
      Serial.printf("[WIFI] Saved SSID='%s' old authmode_thresh=%d -> setting WPA_PSK\n",
                    (char*)conf.sta.ssid, conf.sta.threshold.authmode);
      conf.sta.threshold.authmode = WIFI_AUTH_WPA_PSK;
      esp_wifi_set_config(WIFI_IF_STA, &conf);
    }
  }

  WiFiManager wm;
  wm.setConnectTimeout(15);
  wm.setConnectRetries(2);
  wm.setConfigPortalTimeout(180);
  wm.setAPCallback([](WiFiManager* myWm) {
    gDisplay.showSplash("WiFi Setup Portal", "AP: ESP32-MQTTUI");
  });

  if (!wm.autoConnect("ESP32-MQTTUI")) {
    Serial.println("[WIFI] Portal timeout, continuing offline/retry");
  } else {
    Serial.printf("[WIFI] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
    WiFi.setSleep(false);
    WiFi.setAutoReconnect(true);
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
    gDisplay.showSplash("WiFi Connected", WiFi.localIP().toString());
    delay(700);
  }

  gMqtt.begin(&gConfig);
  gCam.begin(&gConfig);
  gWeb.begin(&gConfig, &gMqtt, &gDisplay);
}

void loop() {
  static uint32_t wifiDownSinceMs = 0;
  static uint32_t lastWifiRetryMs = 0;
  uint32_t now = millis();
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiDownSinceMs == 0) wifiDownSinceMs = now;
    if (now - lastWifiRetryMs >= 10000) {
      lastWifiRetryMs = now;
      if (now - wifiDownSinceMs >= 60000) {
        Serial.println("[WIFI] Still down >=60s, forcing full reconnect");
        WiFi.disconnect(false, false);
        WiFi.begin();
        wifiDownSinceMs = now;
      } else {
        Serial.println("[WIFI] Disconnected, calling WiFi.reconnect()");
        WiFi.reconnect();
      }
    }
  } else {
    wifiDownSinceMs = 0;
  }

  gMqtt.loop();
  gWeb.loop();
  gDisplay.loop();
}
