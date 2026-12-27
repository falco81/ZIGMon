// stub: SmartRC-CC1101-Driver-Lib 2.5.x (LSatan) ELECHOUSE_CC1101_SRC_DRV.h, the parts the rf433
// module uses.
#pragma once
#include "Arduino.h"

class ELECHOUSE_CC1101 {
 public:
  void Init(void);
  void setSpiPin(byte sck, byte miso, byte mosi, byte ss);
  void setGDO(byte gdo0, byte gdo2);
  void setGDO0(byte gdo0);
  bool getCC1101(void);
  void setCCMode(bool s);
  void setModulation(byte m);
  void setPA(int p);
  void setMHZ(float mhz);
  void setRxBW(float f);
  void SetTx(void);
  void SetRx(void);
  void setSidle(void);
  void goSleep(void);
  byte getMode(void);
};

extern ELECHOUSE_CC1101 ELECHOUSE_cc1101;
