#include "propcam.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <LittleFS.h>

void PropcamClient::begin(const AppConfig* cfg) {
  mutex_ = xSemaphoreCreateMutex();
  lock();
  cams_.clear();
  if (cfg) {
    for (size_t i = 0; i < cfg->propcams.size(); i++) {
      PropcamEntry e;
      e.name = cfg->propcams[i].name;
      e.url = cfg->propcams[i].url;
      e.fsPath = "/cam_" + String(i) + ".jpg";
      e.hasFile = LittleFS.exists(e.fsPath);
      cams_.push_back(e);
    }
  }
  unlock();
  if (!cams_.empty()) {
    xTaskCreatePinnedToCore(taskEntry, "propcam_task", 6144, this, 1, nullptr, 0);
  }
}

void PropcamClient::lock() {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
}

void PropcamClient::unlock() {
  if (mutex_) xSemaphoreGive(mutex_);
}

const char* PropcamClient::name(int idx) const {
  return (idx >= 0 && idx < (int)cams_.size()) ? cams_[idx].name.c_str() : "";
}

const char* PropcamClient::fsPath(int idx) const {
  return (idx >= 0 && idx < (int)cams_.size()) ? cams_[idx].fsPath.c_str() : "";
}

bool PropcamClient::hasImage(int idx) {
  if (idx < 0 || idx >= (int)cams_.size()) return false;
  lock();
  bool ok = cams_[idx].hasFile;
  unlock();
  return ok;
}

String PropcamClient::lastModified(int idx) {
  if (idx < 0 || idx >= (int)cams_.size()) return "";
  lock();
  String lm = cams_[idx].lastModified;
  unlock();
  return lm;
}

bool PropcamClient::consumeUpdated() {
  bool u = updated_;
  updated_ = false;
  return u;
}

void PropcamClient::taskEntry(void* arg) {
  static_cast<PropcamClient*>(arg)->taskLoop();
}

bool PropcamClient::fetchIfChanged(int idx) {
  if (WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  http.setTimeout(8000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  const char* hdrs[] = {"Last-Modified"};
  http.collectHeaders(hdrs, 1);

  if (!http.begin(cams_[idx].url)) return false;
  int code = http.sendRequest("HEAD");
  String lm = http.header("Last-Modified");
  http.end();

  if (code != HTTP_CODE_OK) {
    Serial.printf("[CAM] HEAD %s -> %d\n", cams_[idx].name.c_str(), code);
    return false;
  }

  lock();
  bool same = cams_[idx].hasFile && lm.length() > 0 && lm == cams_[idx].lastModified;
  unlock();
  if (same) return false;

  if (!http.begin(cams_[idx].url)) return false;
  http.collectHeaders(hdrs, 1);
  code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[CAM] GET %s -> %d\n", cams_[idx].name.c_str(), code);
    http.end();
    return false;
  }
  String getLm = http.header("Last-Modified");
  if (getLm.length() > 0) lm = getLm;

  int total = http.getSize();
  String tmpPath = cams_[idx].fsPath + ".tmp";
  File f = LittleFS.open(tmpPath, "w");
  if (!f) {
    http.end();
    return false;
  }

  WiFiClient* stream = http.getStreamPtr();
  uint8_t buf[1024];
  int written = 0;
  uint32_t lastDataMs = millis();
  while (http.connected() && (total < 0 || written < total)) {
    size_t avail = stream->available();
    if (avail > 0) {
      int toRead = (avail > sizeof(buf)) ? sizeof(buf) : (int)avail;
      int n = stream->readBytes(buf, toRead);
      if (n > 0) {
        if (f.write(buf, n) != (size_t)n) {
          written = -1;
          break;
        }
        written += n;
        lastDataMs = millis();
      }
    } else {
      if (millis() - lastDataMs > 8000) {
        written = -1;
        break;
      }
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
  f.close();
  http.end();

  if (written <= 0 || (total > 0 && written != total)) {
    Serial.printf("[CAM] Download %s incomplete (%d/%d)\n", cams_[idx].name.c_str(), written, total);
    LittleFS.remove(tmpPath);
    return false;
  }

  lock();
  LittleFS.remove(cams_[idx].fsPath);
  bool renamed = LittleFS.rename(tmpPath, cams_[idx].fsPath);
  if (renamed) {
    cams_[idx].hasFile = true;
    cams_[idx].lastModified = lm;
    updated_ = true;
  } else {
    LittleFS.remove(tmpPath);
  }
  unlock();

  Serial.printf("[CAM] Updated %s (%d bytes, lm='%s')\n", cams_[idx].name.c_str(), written, lm.c_str());
  return renamed;
}

void PropcamClient::taskLoop() {
  vTaskDelay(pdMS_TO_TICKS(3000));
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      for (int i = 0; i < (int)cams_.size(); i++) {
        fetchIfChanged(i);
        vTaskDelay(pdMS_TO_TICKS(250));
      }
    }
    vTaskDelay(pdMS_TO_TICKS(60000));
  }
}
