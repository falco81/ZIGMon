// (Pi) The Linux build's sound and Bluetooth for the audio module (mod_audio.cpp, GW_IS_LINUX): where the I2S calls'
// samples go (ALSA devices, src/audio_alsa.cpp) and the Bluetooth speaker or headset (BlueZ through bluetoothctl,
// src/bt_bluez.cpp; bluez-alsa carries the sound: the ALSA device bluealsa:DEV=<mac>,PROFILE=a2dp|sco).
#pragma once
#include <stddef.h>
#include <stdint.h>

// The ALSA devices the next I2S channel opens: out = one or more devices separated by '|' (the same samples to each),
// in = one device (nullptr leaves one as it was). "default" is the card Raspberry Pi OS makes default (the Pirate Audio HAT's DAC when it is set up).
// Tests: ZGW_AUDIO_SINK=<dir> writes each output device's raw samples to <dir>/<device>.raw and reads input from
// <dir>/in.raw instead of ALSA.
void gwLinuxAudioRoute(const char* out, const char* in);
const char* gwLinuxAudioLastError();   // why the last open failed ("" when it did not)

struct LbtDev {
  char mac[18];
  char name[64];
  int rssi;          // 0 = not heard in this scan
  uint32_t cod;      // Class of Device (0 = not known)
  bool paired, connected;
  bool audioUuid;    // it offers Audio Sink, A2DP, Headset or Handsfree (or its icon is audio-*)
  bool kindKnown;    // a class, UUIDs or an icon were heard (an unknown kind stays under "audio only")
  bool randomAddr;   // (1.15.1) a random (LE) address: a phone's or a tag's changing one, never a classic speaker
  bool trusted;      // (1.15.1) BlueZ trusts it (it may connect by itself)
  char icon[24];     // (1.15.1) BlueZ's Icon: audio-card, audio-headphones, audio-headset, phone, computer, video-display...
  int battery;       // (1.15.1) Battery Percentage, -1 = not known
  char vendor[32];   // (1.15.2) who made it, for one with no name: its advert's company (Apple, Xiaomi...) or its address's maker
};
#include <string>
std::string lbtVendorOf(const std::string& info, const char* mac, bool randomAddr);   // (1.15.2) testable
bool lbtUp();                                          // bluetoothctl answers and a controller is there (powered, unblocked)
const char* lbtLastError();   // the last Bluetooth problem in words ("" = none): the page shows it
bool lbtScanStart(int seconds);                        // a scan in the background
bool lbtScanning();
int lbtFound(LbtDev* out, int max);                    // what the last scan heard (and the paired ones)
// (1.15.1) BlueZ's paired (and trusted) devices, whether on or not; a look that fails or times out (a busy chip) gives
// the last good list (stale = true), never an empty one
int lbtPaired(LbtDev* out, int max, bool* stale = nullptr);
bool lbtDisconnect(const char* mac);
bool lbtPair(const char* mac, char* why, size_t cap);  // pair, trust, connect (blocks up to ~30 s)
bool lbtForget(const char* mac);
bool lbtConnect(const char* mac, int timeoutS);
bool lbtConnected(const char* mac);
bool lbtInfo(const char* mac, LbtDev* out);
