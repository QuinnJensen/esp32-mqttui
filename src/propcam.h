#pragma once
#include <Arduino.h>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config_store.h"

struct PropcamEntry {
  String name;
  String url;
  String fsPath;
  String lastModified;
  bool hasFile = false;
};

class PropcamClient {
public:
  void begin(const AppConfig* cfg);
  int count() const { return (int)cams_.size(); }
  const char* name(int idx) const;
  const char* fsPath(int idx) const;
  bool hasImage(int idx);
  String lastModified(int idx);
  bool consumeUpdated();

  void lock();
  void unlock();

private:
  static void taskEntry(void* arg);
  void taskLoop();
  bool fetchIfChanged(int idx);

  std::vector<PropcamEntry> cams_;
  SemaphoreHandle_t mutex_ = nullptr;
  volatile bool updated_ = false;
};
