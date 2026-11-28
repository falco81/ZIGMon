// stub: rc-switch 2.6.4 (sui77) RCSwitch.h, the parts the rf433 module uses.
#pragma once
#include "Arduino.h"

class RCSwitch {
 public:
  RCSwitch();
  void send(unsigned long code, unsigned int length);
  void send(const char* sCodeWord);
  void enableReceive(int interrupt);
  void enableReceive();
  void disableReceive();
  bool available();
  void resetAvailable();
  unsigned long getReceivedValue();
  unsigned int getReceivedBitlength();
  unsigned int getReceivedDelay();
  unsigned int getReceivedProtocol();
  unsigned int* getReceivedRawdata();
  void enableTransmit(int nTransmitterPin);
  void disableTransmit();
  void setPulseLength(int nPulseLength);
  void setRepeatTransmit(int nRepeatTransmit);
  void setReceiveTolerance(int nPercent);
  void setProtocol(int nProtocol);
  void setProtocol(int nProtocol, int nPulseLength);
};
