#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>
#include <WebServer.h>
#include "config_store.h"
#include "mqtt_engine.h"
#include "propcam.h"

class DisplayUI {
public:
  void begin(AppConfig* cfg, MqttEngine* mqtt, PropcamClient* cam = nullptr);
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
  void pushJpgBlock(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
    tft_.pushImage(x, y, w, h, bitmap);
  }

private:
  void handleButtons();
  void nextStep();
  void prevStep();
  void render();
  void renderStatusOverlay();
  void renderCamSlide(int camIdx);
  int totalSlides() const;
  bool isCamSlide() const;
  void applyRotation(bool landscape);

  AppConfig* cfg_ = nullptr;
  MqttEngine* mqtt_ = nullptr;
  PropcamClient* cam_ = nullptr;
  TFT_eSPI tft_;
  TFT_eSprite spr_ = TFT_eSprite(&tft_);

  int tileIdx_ = 0;
  int subPage_ = 0;
  int brightness_ = 100;
  bool flip_ = false;
  uint8_t curRotation_ = 0;
  int lastRenderedCamIdx_ = -1;
  bool lastRenderedCamFlip_ = false;
  bool brightnessDirty_ = false;
  uint32_t brightnessDirtyMs_ = 0;
  bool statusOverlay_ = false;
  bool autoCycleOverride_ = false;
  uint32_t lastCycleMs_ = 0;
  uint32_t lastRenderMs_ = 0;
  bool blinkPhase_ = false;
};
