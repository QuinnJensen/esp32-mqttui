#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>
#include <WebServer.h>
#include "config_store.h"
#include "mqtt_engine.h"

class DisplayUI {
public:
  void begin(AppConfig* cfg, MqttEngine* mqtt);
  void showSplash(const String& line1, const String& line2 = "");
  void showOtaProgress(size_t current, size_t total);
  void streamScreenshot(WebServer& server);
  void loop();

  void selectTile(int index);
  void setBrightness(int pct, bool persist = true);
  int brightness() const { return brightness_; }
  void setFlip(bool flip, bool persist = true);
  bool isFlipped() const { return flip_; }
  float readSupplyVoltage() const;
  int currentTile() const { return tileIdx_; }
  int currentSubPage() const { return subPage_; }

private:
  void handleButtons();
  void nextStep();
  void prevStep();
  void render();
  void renderStatusOverlay();

  AppConfig* cfg_ = nullptr;
  MqttEngine* mqtt_ = nullptr;
  TFT_eSPI tft_;
  TFT_eSprite spr_ = TFT_eSprite(&tft_);

  int tileIdx_ = 0;
  int subPage_ = 0;
  int brightness_ = 100;
  bool flip_ = false;
  bool brightnessDirty_ = false;
  uint32_t brightnessDirtyMs_ = 0;
  bool statusOverlay_ = false;
  bool autoCycleOverride_ = false;
  uint32_t lastCycleMs_ = 0;
  uint32_t lastRenderMs_ = 0;
  bool blinkPhase_ = false;
};
