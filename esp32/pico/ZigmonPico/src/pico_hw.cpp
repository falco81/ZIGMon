// (Pico) The board's own parts and the file system: LittleFS (the settings, the OTA images), BOOTSEL.
#include <Arduino.h>
#include <LittleFS.h>

#include "pico_platform.h"

static bool g_fs = false, g_fsTried = false;

bool gwPicoFsBegin() {
  if (g_fs) return true;
  if (g_fsTried) return false;
  g_fsTried = true;
  LittleFSConfig c;
  c.setAutoFormat(true);   // a fresh Pico (or one flashed with another program): formatted once
  LittleFS.setConfig(c);
  g_fs = LittleFS.begin();
  return g_fs;
}
uint32_t gwPicoFsSize() {
  FSInfo i;
  return gwPicoFsBegin() && LittleFS.info(i) ? (uint32_t)i.totalBytes : 0;
}
uint32_t gwPicoFsFree() {
  FSInfo i;
  return gwPicoFsBegin() && LittleFS.info(i) ? (uint32_t)(i.totalBytes - i.usedBytes) : 0;
}
bool gwPicoBootsel() { return BOOTSEL; }
