#include "display_ui.h"
#include <WiFi.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <TJpg_Decoder.h>

static Preferences gPrefs;
static DisplayUI* sUiForJpg = nullptr;

static bool jpgTftOutput(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
  if (sUiForJpg) {
    sUiForJpg->pushJpgBlock(x, y, w, h, bitmap);
  }
  return true;
}

static const int PIN_BTN_LEFT  = 0;
static const int PIN_BTN_RIGHT = 35;
static const int PIN_BAT_ADC   = 34;
static const int SCR_W = 135;
static const int SCR_H = 240;
static const int ROWS_PER_PAGE = 13;

void DisplayUI::begin(AppConfig* cfg, MqttEngine* mqtt, PropcamClient* cam) {
  cfg_ = cfg;
  mqtt_ = mqtt;
  cam_ = cam;

  pinMode(PIN_BTN_LEFT, INPUT_PULLUP);
  pinMode(PIN_BTN_RIGHT, INPUT);
  analogReadResolution(12);

  gPrefs.begin("mqttui", false);
  flip_ = gPrefs.getBool("flip", false);
  autoCycleOverride_ = gPrefs.getBool("autoCycle", false);
  tft_.init();
  curRotation_ = flip_ ? 2 : 0;
  tft_.setRotation(curRotation_); // 135x240 portrait

  sUiForJpg = this;
  TJpgDec.setJpgScale(8);
  TJpgDec.setSwapBytes(true);
  TJpgDec.setCallback(jpgTftOutput);
  // Must attach LEDC *after* tft_.init() because TFT_eSPI::init() calls pinMode(TFT_BL, OUTPUT)
  ledcAttach(TFT_BL, 1000, 12);
  int savedBr = gPrefs.getInt("brightness", -1);
  if (savedBr >= 0 && savedBr <= 100) {
    setBrightness(savedBr, false);
  } else {
    setBrightness(cfg_ ? cfg_->brightness : 100, false);
  }

  spr_.setColorDepth(16);
  spr_.createSprite(SCR_W, SCR_H);
  spr_.setTextFont(2);
}

void DisplayUI::setBrightness(int pct, bool persist) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  brightness_ = pct;
  if (cfg_) cfg_->brightness = pct;
  const int minDuty = 6;   // 12-bit (0..4095) @ 1kHz: ~0.15% duty = barely visible
  const int maxDuty = 4095;
  float norm = pct / 100.0f;
  int duty = minDuty + (int)roundf(powf(norm, 2.5f) * (maxDuty - minDuty));
  if (duty < minDuty) duty = minDuty;
  if (duty > maxDuty) duty = maxDuty;
  ledcWrite(TFT_BL, (uint32_t)duty);
  if (persist) {
    brightnessDirty_ = true;
    brightnessDirtyMs_ = millis();
  }
}

void DisplayUI::showSplash(const String& line1, const String& line2) {
  applyRotation(false);
  spr_.fillSprite(TFT_BLACK);
  spr_.setTextDatum(MC_DATUM);
  spr_.setTextColor(TFT_CYAN, TFT_BLACK);
  spr_.drawString("ESP32", SCR_W / 2, 64, 4);
  spr_.drawString("MQTTUI", SCR_W / 2, 92, 4);
  spr_.setTextColor(TFT_WHITE, TFT_BLACK);
  spr_.drawString(line1, SCR_W / 2, 134, 2);
  if (line2.length() > 0) {
    spr_.setTextColor(TFT_YELLOW, TFT_BLACK);
    spr_.drawString(line2, SCR_W / 2, 158, 2);
  }
  spr_.pushSprite(0, 0);
}

void DisplayUI::showOtaProgress(size_t current, size_t total) {
  static uint32_t lastDrawMs = 0;
  static int lastPct = -1;
  int pct = (total > 0) ? (int)((current * 100ULL) / total) : 0;
  if (pct > 100) pct = 100;
  uint32_t now = millis();
  if (pct != 0 && pct != 100 && (pct - lastPct < 2) && (now - lastDrawMs < 150)) {
    return;
  }
  lastPct = pct;
  lastDrawMs = now;

  applyRotation(false);
  spr_.fillSprite(TFT_BLACK);
  spr_.fillRect(0, 0, SCR_W, 20, 0x10A2);
  spr_.setTextDatum(MC_DATUM);
  spr_.setTextColor(TFT_CYAN, 0x10A2);
  spr_.drawString("OTA UPDATE", SCR_W / 2, 10, 2);

  spr_.setTextColor(TFT_WHITE, TFT_BLACK);
  spr_.drawString(String(pct) + "%", SCR_W / 2, 82, 4);

  spr_.drawRect(10, 114, SCR_W - 20, 16, 0x4208);
  int fillW = ((SCR_W - 24) * pct) / 100;
  if (fillW > 0) spr_.fillRect(12, 116, fillW, 12, TFT_CYAN);

  spr_.setTextColor(0xBDF7, TFT_BLACK);
  if (total > 0) {
    spr_.drawString(String(current / 1024) + " / " + String(total / 1024) + " KB", SCR_W / 2, 148, 2);
  } else {
    spr_.drawString(String(current / 1024) + " KB", SCR_W / 2, 148, 2);
  }
  spr_.setTextColor(0x8410, TFT_BLACK);
  spr_.drawString("Do not unplug", SCR_W / 2, 186, 2);
  spr_.pushSprite(0, 0);
}

void DisplayUI::streamScreenshot(WebServer& server) {
  const int rowStride = ((SCR_W * 3 + 3) / 4) * 4; // 408 bytes
  const uint32_t imgSize = (uint32_t)rowStride * SCR_H;
  const uint32_t fileSize = 54 + imgSize;

  uint8_t hdr[54] = {0};
  hdr[0] = 'B'; hdr[1] = 'M';
  memcpy(&hdr[2], &fileSize, 4);
  uint32_t offset = 54;
  memcpy(&hdr[10], &offset, 4);
  uint32_t dibSize = 40;
  memcpy(&hdr[14], &dibSize, 4);
  int32_t w = SCR_W;
  int32_t h = -SCR_H; // top-down
  memcpy(&hdr[18], &w, 4);
  memcpy(&hdr[22], &h, 4);
  uint16_t planes = 1;
  uint16_t bpp = 24;
  memcpy(&hdr[26], &planes, 2);
  memcpy(&hdr[28], &bpp, 2);
  memcpy(&hdr[34], &imgSize, 4);

  server.setContentLength(fileSize);
  server.send(200, "image/bmp", "");
  WiFiClient client = server.client();
  client.write(hdr, 54);

  uint8_t row[408];
  memset(row, 0, sizeof(row));
  for (int y = 0; y < SCR_H; y++) {
    for (int x = 0; x < SCR_W; x++) {
      uint16_t c = spr_.readPixel(x, y);
      row[x * 3 + 0] = (uint8_t)((c & 0x1F) * 255 / 31);
      row[x * 3 + 1] = (uint8_t)(((c >> 5) & 0x3F) * 255 / 63);
      row[x * 3 + 2] = (uint8_t)(((c >> 11) & 0x1F) * 255 / 31);
    }
    client.write(row, rowStride);
  }
}

int DisplayUI::totalSlides() const {
  return (cfg_ ? (int)cfg_->tiles.size() : 0) + (cam_ ? cam_->count() : 0);
}

bool DisplayUI::isCamSlide() const {
  int tiles = cfg_ ? (int)cfg_->tiles.size() : 0;
  return cam_ && tileIdx_ >= tiles && tileIdx_ < tiles + cam_->count();
}

void DisplayUI::applyRotation(bool landscape) {
  uint8_t rot = landscape ? (flip_ ? 3 : 1) : (flip_ ? 2 : 0);
  if (rot != curRotation_) {
    curRotation_ = rot;
    tft_.setRotation(curRotation_);
  }
}

void DisplayUI::selectTile(int index) {
  if (index < 0) {
    statusOverlay_ = true;
    render();
    return;
  }
  int total = totalSlides();
  if (total <= 0) return;
  if (index >= total) index = total - 1;
  tileIdx_ = index;
  subPage_ = 0;
  statusOverlay_ = false;
  lastCycleMs_ = millis();
  render();
}

void DisplayUI::nextStep() {
  int total = totalSlides();
  if (total <= 0) return;
  int tileCount = cfg_ ? (int)cfg_->tiles.size() : 0;
  if (tileIdx_ < tileCount) {
    const auto& t = cfg_->tiles[tileIdx_];
    int totalPages = max(1, (int)((t.rows.size() + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE));
    if (subPage_ + 1 < totalPages) {
      subPage_++;
    } else {
      tileIdx_ = (tileIdx_ + 1) % total;
      subPage_ = 0;
    }
  } else {
    tileIdx_ = (tileIdx_ + 1) % total;
    subPage_ = 0;
  }
  lastCycleMs_ = millis();
}

void DisplayUI::prevStep() {
  int total = totalSlides();
  if (total <= 0) return;
  if (subPage_ > 0) {
    subPage_--;
  } else {
    tileIdx_ = (tileIdx_ - 1 + total) % total;
    int tileCount = cfg_ ? (int)cfg_->tiles.size() : 0;
    if (tileIdx_ < tileCount) {
      const auto& t = cfg_->tiles[tileIdx_];
      int totalPages = max(1, (int)((t.rows.size() + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE));
      subPage_ = totalPages - 1;
    } else {
      subPage_ = 0;
    }
  }
  lastCycleMs_ = millis();
}

void DisplayUI::handleButtons() {
  struct BtnState {
    int pin;
    bool down = false;
    uint32_t downMs = 0;
    bool longFired = false;
  };
  static BtnState left{PIN_BTN_LEFT}, right{PIN_BTN_RIGHT};

  auto poll = [&](BtnState& b, bool isS1) {
    bool pressed = (digitalRead(b.pin) == LOW);
    uint32_t now = millis();
    if (pressed && !b.down) {
      b.down = true;
      b.downMs = now;
      b.longFired = false;
    } else if (pressed && b.down && !b.longFired && (now - b.downMs > 650)) {
      b.longFired = true;
      if (statusOverlay_) {
        if (isS1) {
          setFlip(!flip_, true);
        } else {
          statusOverlay_ = false;
          render();
        }
      } else if (isS1) {
        autoCycleOverride_ = !autoCycleOverride_;
        gPrefs.putBool("autoCycle", autoCycleOverride_);
        lastCycleMs_ = now;
        render();
      } else {
        statusOverlay_ = true;
        render();
      }
    } else if (!pressed && b.down) {
      if (!b.longFired && (now - b.downMs > 30)) {
        if (statusOverlay_) {
          setBrightness(brightness_ + ((isS1 ^ flip_) ? -10 : 10));
        } else if (isS1 ^ flip_) {
          prevStep();
        } else {
          nextStep();
        }
        render();
      }
      b.down = false;
    }
  };

  poll(left, true);
  poll(right, false);
}

void DisplayUI::loop() {
  handleButtons();

  uint32_t now = millis();
  if (brightnessDirty_ && (now - brightnessDirtyMs_ >= 1000)) {
    brightnessDirty_ = false;
    gPrefs.putInt("brightness", brightness_);
  }
  int cycleSec = autoCycleOverride_ ? 5 : (cfg_ ? cfg_->autoCycleSec : 0);
  if (cycleSec > 0 && !statusOverlay_ && totalSlides() > 0) {
    if (now - lastCycleMs_ >= (uint32_t)cycleSec * 1000) {
      nextStep();
      render();
    }
  }

  if (cam_ && cam_->consumeUpdated() && !statusOverlay_ && isCamSlide()) {
    lastRenderedCamIdx_ = -1;
    render();
  }

  if (now - lastRenderMs_ >= 250) {
    lastRenderMs_ = now;
    blinkPhase_ = ((now / 500) % 2) == 0;
    if (statusOverlay_ || !isCamSlide()) {
      render();
    }
  }
}

static String shortTopic(const String& top, int maxChars) {
  if ((int)top.length() <= maxChars) return top;
  int idx = top.length() - maxChars;
  int slash = top.indexOf('/', idx);
  if (slash >= 0 && slash + 1 < (int)top.length()) {
    return top.substring(slash + 1);
  }
  return top.substring(top.length() - maxChars);
}

void DisplayUI::setFlip(bool flip, bool persist) {
  flip_ = flip;
  lastRenderedCamIdx_ = -1;
  applyRotation(!statusOverlay_ && isCamSlide());
  if (persist) {
    gPrefs.putBool("flip", flip_);
  }
  render();
}

float DisplayUI::readSupplyVoltage() const {
  uint32_t sumMv = 0;
  for (int i = 0; i < 16; i++) {
    sumMv += analogReadMilliVolts(PIN_BAT_ADC);
  }
  float rawV = ((sumMv / 16.0f) * 2.0f) / 1000.0f;
  // On USB power (above 4.2V 1S Li-Ion max), compensate ~0.40V Schottky diode drop at ~150mA load
  if (rawV > 4.30f) {
    rawV += 0.40f;
  }
  return rawV;
}

void DisplayUI::renderStatusOverlay() {
  spr_.fillSprite(TFT_BLACK);
  spr_.fillRect(0, 0, SCR_W, 20, 0x10A2);
  spr_.setTextDatum(ML_DATUM);
  spr_.setTextColor(TFT_CYAN, 0x10A2);
  spr_.drawString("STATUS", 6, 10, 2);

  spr_.setTextColor(TFT_WHITE, TFT_BLACK);
  String ipStr = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "Disconnected";
  spr_.drawString("Web UI:", 4, 28, 2);
  spr_.setTextColor(TFT_CYAN, TFT_BLACK);
  spr_.drawString(ipStr, 4, 42, 2);

  spr_.setTextColor(TFT_WHITE, TFT_BLACK);
  spr_.drawString("WiFi: " + WiFi.SSID(), 4, 57, 2);
  spr_.drawString("RSSI: " + String(WiFi.RSSI()) + " dBm", 4, 71, 2);

  int y = 87;
  if (mqtt_) {
    mqtt_->lock();
    for (auto* b : mqtt_->brokers()) {
      spr_.setTextColor(b->connected ? TFT_GREEN : TFT_RED, TFT_BLACK);
      spr_.drawString(b->cfg.name + ": " + (b->connected ? "OK" : "DOWN"), 4, y, 2);
      y += 14;
      spr_.setTextColor(0x8410, TFT_BLACK);
      String epStr = b->connected ? (b->activeHost + ":" + String(b->activePort) + (b->activeTls ? "*" : "")) :
                     (b->cfg.endpoints.empty() ? "-" : b->cfg.endpoints[b->endpointIdx].host);
      spr_.drawString(" " + epStr, 4, y, 2);
      y += 14;
      if (y > 132) break;
    }
    uint32_t msgs = mqtt_->totalMsgs();
    mqtt_->unlock();
    spr_.setTextColor(0xBDF7, TFT_BLACK);
    spr_.drawString("Heap:" + String(ESP.getFreeHeap() / 1024) + "K Msgs:" + String(msgs), 4, 144, 2);
  }
  float v = readSupplyVoltage();
  spr_.setTextColor(TFT_GREEN, TFT_BLACK);
  spr_.drawString((v > 4.30f ? "Vusb: " : "Vbat: ") + String(v, 2) + " V", 4, 158, 2);

  // Flash capacity bar (sketch vs OTA partition size)
  static uint32_t sketchBytes = ESP.getSketchSize();
  static uint32_t slotBytes = ESP.getFreeSketchSpace();
  int flashPct = (slotBytes > 0) ? (int)((sketchBytes * 100ULL) / slotBytes) : 0;
  if (flashPct > 100) flashPct = 100;
  uint16_t flashCol = (flashPct >= 90) ? TFT_RED : (flashPct >= 75) ? TFT_YELLOW : TFT_GREEN;
  spr_.setTextColor(0xBDF7, TFT_BLACK);
  spr_.drawString("Flash: " + String(flashPct) + "% " +
                  String(sketchBytes / (1024.0f * 1024.0f), 1) + "/" +
                  String(slotBytes / (1024.0f * 1024.0f), 1) + "M", 4, 173, 2);
  spr_.drawRect(4, 183, 127, 9, 0x4208);
  int flashFillW = (123 * flashPct) / 100;
  if (flashFillW > 0) spr_.fillRect(6, 185, flashFillW, 5, flashCol);

  // Brightness bar + hint
  spr_.setTextColor(TFT_YELLOW, TFT_BLACK);
  spr_.drawString("Backlight: " + String(brightness_) + "%", 4, 200, 2);
  spr_.drawRect(4, 210, 127, 9, 0x4208);
  int fillW = (123 * brightness_) / 100;
  if (fillW > 0) spr_.fillRect(6, 212, fillW, 5, TFT_CYAN);
  spr_.setTextColor(0x8410, TFT_BLACK);
  spr_.drawString("1/2:Dim H1:Flip H2:Ex", 4, 229, 2);
  spr_.pushSprite(0, 0);
}

void DisplayUI::renderCamSlide(int camIdx) {
  applyRotation(true);
  if (lastRenderedCamIdx_ == camIdx && lastRenderedCamFlip_ == flip_) {
    return;
  }
  lastRenderedCamIdx_ = camIdx;
  lastRenderedCamFlip_ = flip_;

  if (cam_ && cam_->hasImage(camIdx)) {
    cam_->lock();
    JRESULT res = TJpgDec.drawFsJpg(0, 0, cam_->fsPath(camIdx), LittleFS);
    cam_->unlock();
    if (res != JDR_OK) {
      tft_.fillScreen(TFT_BLACK);
      tft_.setTextDatum(MC_DATUM);
      tft_.setTextColor(TFT_RED, TFT_BLACK);
      tft_.drawString(String("JPG err ") + String((int)res), 120, 67, 2);
    }
  } else {
    tft_.fillScreen(TFT_BLACK);
    tft_.setTextDatum(MC_DATUM);
    tft_.setTextColor(TFT_YELLOW, TFT_BLACK);
    tft_.drawString(String("Fetching ") + (cam_ ? cam_->name(camIdx) : "cam") + "...", 120, 67, 2);
  }
}

void DisplayUI::render() {
  if (statusOverlay_) {
    lastRenderedCamIdx_ = -1;
    applyRotation(false);
    renderStatusOverlay();
    return;
  }

  if (isCamSlide()) {
    int camIdx = tileIdx_ - (cfg_ ? (int)cfg_->tiles.size() : 0);
    renderCamSlide(camIdx);
    return;
  }

  lastRenderedCamIdx_ = -1;
  applyRotation(false);

  spr_.fillSprite(TFT_BLACK);
  spr_.fillRect(0, 0, SCR_W, 20, 0x10A2);

  if (mqtt_) mqtt_->lock();

  if (!cfg_ || cfg_->tiles.empty()) {
    if (mqtt_) mqtt_->unlock();
    spr_.setTextDatum(MC_DATUM);
    spr_.setTextColor(TFT_YELLOW, TFT_BLACK);
    spr_.drawString("No tiles", SCR_W / 2, SCR_H / 2, 2);
    spr_.pushSprite(0, 0);
    return;
  }

  if (tileIdx_ >= (int)cfg_->tiles.size()) tileIdx_ = 0;
  const auto& tile = cfg_->tiles[tileIdx_];
  int totalPages = max(1, (int)((tile.rows.size() + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE));
  if (subPage_ >= totalPages) subPage_ = 0;

  // Status dot (WiFi + MQTT)
  uint16_t dotCol = TFT_RED;
  if (WiFi.status() == WL_CONNECTED) {
    dotCol = (mqtt_ && mqtt_->allConnected()) ? TFT_GREEN : ((mqtt_ && mqtt_->anyConnected()) ? TFT_YELLOW : TFT_ORANGE);
  }
  spr_.fillCircle(7, 10, 4, dotCol);

  // Tile title (compact for 135px width)
  spr_.setTextDatum(ML_DATUM);
  spr_.setTextColor(TFT_WHITE, 0x10A2);
  String titleSrc = tile.lastTopic.length() > 0 ? tile.lastTopic : tile.topic;
  spr_.drawString(shortTopic(titleSrc, 11), 14, 10, 2);

  // Page badge on right
  spr_.setTextDatum(MR_DATUM);
  spr_.setTextColor(TFT_CYAN, 0x10A2);
  String pg = String(tileIdx_ + 1);
  if (totalPages > 1) pg += "." + String(subPage_ + 1);
  pg += "/" + String(totalSlides());
  if (autoCycleOverride_ || cfg_->autoCycleSec > 0) pg = "A" + pg;
  spr_.drawString(pg, SCR_W - 3, 10, 2);

  // Body rows (13 rows * 15px = 195px)
  int startRow = subPage_ * ROWS_PER_PAGE;
  int y = 29;
  if (tile.rows.empty()) {
    spr_.setTextDatum(MC_DATUM);
    spr_.setTextColor(0x8410, TFT_BLACK);
    spr_.drawString("Waiting MQTT...", SCR_W / 2, 115, 2);
  } else {
    for (int i = 0; i < ROWS_PER_PAGE && (startRow + i) < (int)tile.rows.size(); i++) {
      const auto& r = tile.rows[startRow + i];
      spr_.setTextDatum(ML_DATUM);
      spr_.setTextColor(0xBDF7, TFT_BLACK);
      String lbl = r.label;
      if (lbl.length() > 9) lbl = lbl.substring(0, 9);
      spr_.drawString(lbl, 3, y, 2);

      spr_.setTextDatum(MR_DATUM);
      if (r.blink && blinkPhase_) {
        uint16_t bg = (r.color == TFT_WHITE) ? TFT_DARKGREY : r.color;
        spr_.fillRect(66, y - 7, 67, 14, bg);
        spr_.setTextColor(TFT_BLACK, bg);
        spr_.drawString(r.valStr, SCR_W - 3, y, 2);
      } else {
        spr_.setTextColor(r.color, TFT_BLACK);
        spr_.drawString(r.valStr, SCR_W - 2, y, 2);
      }
      y += 15;
    }
  }

  uint32_t lastUpd = tile.lastUpdateMs;
  if (mqtt_) mqtt_->unlock();

  // Footer bar
  spr_.drawFastHLine(0, 221, SCR_W, 0x2104);
  spr_.setTextDatum(ML_DATUM);
  spr_.setTextColor(0x8410, TFT_BLACK);
  if (lastUpd > 0) {
    uint32_t ageSec = (millis() - lastUpd) / 1000;
    spr_.drawString(String(ageSec) + "s", 3, 231, 2);
  } else {
    spr_.drawString("--", 3, 231, 2);
  }

  spr_.setTextDatum(MR_DATUM);
  if (WiFi.status() == WL_CONNECTED) {
    spr_.drawString(WiFi.localIP().toString(), SCR_W - 2, 231, 2);
  } else {
    spr_.drawString("No WiFi", SCR_W - 2, 231, 2);
  }

  spr_.pushSprite(0, 0);
}
