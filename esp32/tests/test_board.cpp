// Native tests of the board profiles and Ethernet (the SLZB-06Mg26U work): the profiles' defaults,
// board ids, the W5500's pin checks, the network priority (Chooser), Ethernet's addressing, the
// firmware marker's board field and the board-aware pick of a build from firmware.json.
// Built twice by esp32/tests/run.sh: for the generic board and with -DGW_BOARD=GW_BOARD_SLZB06MG26U.
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/core_board.h"
#include "../ZigmonGateway/core_ethlogic.h"
#include "../ZigmonGateway/core_ghlogic.h"
#include "../ZigmonGateway/core_marker.h"
#include "../ZigmonGateway/core_otalogic.h"
#include "../ZigmonGateway/led_logic.h"

using namespace gw;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)
#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a) ? (a) : "(null)", _b = (b);                                      \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static const board::Profile& G = board::of(GW_BOARD_GENERIC_S3);
static const board::Profile& S = board::of(GW_BOARD_SLZB06MG26U);
static const board::Profile& W = board::of(GW_BOARD_WS_C5KIT);   // (1.7.0)

// (Pico) the Raspberry Pi Pico 2 W's profile: its key, the LED on the CYW43439, the Wi-Fi chip's pins kept
static void testPicoProfile() {
  printf("board profiles: the Raspberry Pi Pico 2 W\n");
  const board::Profile& P = board::of(GW_BOARD_PICO2W);
  CHECK_STR(P.key, "rpi-pico2w");
  CHECK_STR(P.name, "Raspberry Pi Pico 2 W");
  CHECK(board::isPico(P) && !board::isPi(P));
  CHECK(board::byKey("rpi-pico2w") == &P);
  CHECK(!P.ethernet && P.rgbLed == -1 && P.psramBytes == 0 && P.consoleUsb);
  bool wl = false;
  for (size_t i = 0; i < P.nReserved; i++) wl = wl || (P.reserved[i].pin == 24 && strstr(P.reserved[i].role, "CYW43439"));
  CHECK(wl);
  CHECK(!board::sameBoard("rpi-pico2w", "rpi-zero2w") && !board::sameBoard("rpi-pico2w", ""));
}

static void testProfiles() {
  printf("board profiles: the defaults\n");
  // the generic board: today's N16R8 defaults (Wi-Fi only, the RGB LED on the chip's usual pin)
  CHECK_STR(G.key, "generic");
  CHECK(!G.ethernet && G.eth.cs == -1 && G.eth.sck == -1);
  CHECK(G.netPriority == eth::P_WIFI);
  CHECK(G.rgbLed == -2 && G.statusLed == -1 && G.linkLed == -1 && G.radioRst == -1);
  CHECK(G.gpioHeader && G.psramOctal && !G.smallPsram && G.psramBytes == 0 && !G.consoleUsb);
  // the SLZB-06Mg26U (SMLIGHT hw_defs/06xu/r1_73.yaml)
  CHECK_STR(S.key, "slzb-06mg26u");
  CHECK_STR(S.name, "SMLIGHT SLZB-06Mg26U");
  CHECK(S.ethernet);
  CHECK(S.eth.sck == 42 && S.eth.miso == 41 && S.eth.mosi == 39 && S.eth.cs == 2 && S.eth.irq == 38 && S.eth.rst == 40);
  CHECK(S.ethMhz == 20);
  CHECK(S.netPriority == eth::P_ETH_FIRST);   // first boot without Wi-Fi: Ethernet, DHCP
  CHECK(S.rgbLed == -1);                      // no WS2812: GPIO 48 is the PoE-to-USB power switch
  // (1.7.2) LED1 and LED2 lit while HIGH (silent mode drove them HIGH as "dark" and left them lit); the jack's enable low
  CHECK(S.statusLed == 46 && !S.statusLedLow && S.statusLedMode == led::M2_STATUS);
  CHECK(S.linkLed == 45 && !S.linkLedLow);
  CHECK(S.rj45Led == 1 && S.rj45LedLow);
  CHECK(S.rj45Led == 1 && S.rj45LedLow);
  CHECK(S.radioRst == 21 && S.radioRstLow && S.radioBoot == 16);
  CHECK(S.button == 0);
  CHECK(!S.gpioHeader && !S.psramOctal && S.smallPsram && S.consoleUsb);
  CHECK(S.psramBytes == 2u * 1024u * 1024u);
  // its fixed parts are claimed: the EFR32's UART, the USB switches, the I2C bus
  bool has17 = false, has48 = false, has43 = false;
  for (size_t i = 0; i < S.nReserved; i++) {
    has17 = has17 || S.reserved[i].pin == 17;
    has48 = has48 || S.reserved[i].pin == 48;
    has43 = has43 || S.reserved[i].pin == 43;
    CHECK(S.reserved[i].role && *S.reserved[i].role);
  }
  CHECK(has17 && has48 && has43);
  CHECK(S.pinSource && strstr(S.pinSource, "06xu"));
  // lookups
  CHECK(board::byKey("slzb-06mg26u") == &S && board::byKey("generic") == &G && board::byKey("") == &G);
  // (1.8.0) the SLZB-06U: the same board as the SLZB-06Mg26U - Ethernet, LEDs, the radio's RESET and FLASH lines, the PSRAM -
  // with its CC2652P named in its reserved pins
  const board::Profile& U = board::of(GW_BOARD_SLZB06U);
  CHECK(board::byKey("slzb-06u") == &U && !strcmp(U.key, "slzb-06u") && !strcmp(U.name, "SMLIGHT SLZB-06U"));
  CHECK(U.ethernet && U.eth.cs == S.eth.cs && U.eth.sck == S.eth.sck && U.statusLed == S.statusLed && U.linkLed == S.linkLed);
  CHECK(U.radioRst == 21 && U.radioRstLow && U.radioBoot == 16 && U.psramBytes == S.psramBytes && !U.gpioHeader);
  CHECK(board::isSlzbU(U) && board::isSlzbU(S) && !board::isSlzbU(G));
  bool namesTi = false;
  for (size_t i = 0; i < U.nReserved; i++) namesTi = namesTi || (U.reserved[i].pin == 16 && strstr(U.reserved[i].role, "CC2652P"));
  CHECK(namesTi);
  CHECK(!strcmp(board::statusLedName(U), "LED1 (status)") && !strcmp(board::linkLedName(U), "LED2 (link)"));
  CHECK(board::byKey(nullptr) == &G && board::byKey("other-board") == nullptr && board::byKey("SLZB") == nullptr);
  CHECK(&board::of(99) == &G);
  // (1.7.0) the Waveshare ESP32-C5-WIFI6-KIT, from its schematic: WS2812B on 27, BOOT on 28, the battery on 6 (1:3),
  // UART0 and the native USB reserved, the two red LEDs named as what silent mode cannot darken
  CHECK_STR(W.key, "ws-c5-wifi6-kit");
  CHECK(board::byKey("ws-c5-wifi6-kit") == &W && W.id == GW_BOARD_WS_C5KIT);
  CHECK(W.rgbLed == 27 && W.button == 28 && W.batteryAdc == 6 && W.batteryDiv == 3 && W.gpioHeader);
  CHECK(!W.ethernet && W.statusLed < 0 && W.linkLed < 0 && W.rj45Led < 0 && W.radioRst < 0 && !W.psramOctal && !W.smallPsram);
  CHECK(W.fixedLeds && strstr(W.fixedLeds, "power") && strstr(W.fixedLeds, "charge"));
  CHECK(!G.fixedLeds[0] && !S.fixedLeds[0] && !board::hasBattery(G) && !board::hasBattery(S) && board::hasBattery(W));
  {
    bool r6 = false, r11 = false, r12 = false, r13 = false, r14 = false;
    for (size_t i = 0; i < W.nReserved; i++) {
      int p = W.reserved[i].pin;
      r6 = r6 || p == 6; r11 = r11 || p == 11; r12 = r12 || p == 12; r13 = r13 || p == 13; r14 = r14 || p == 14;
      CHECK(W.reserved[i].role && *W.reserved[i].role);
    }
    CHECK(r6 && r11 && r12 && r13 && r14);
  }
  // its battery: the pin's mV times 3; under 2.5 V no battery; Li-ion 3.30 V empty .. 4.15 V full
  CHECK(board::batteryMv(W, 1400) == 4200 && board::batteryMv(W, 700) == 0 && board::batteryMv(G, 1400) == 0);
  CHECK(board::batteryPercent(3200) == 0 && board::batteryPercent(4200) == 100 && board::batteryPercent(3850) == 50);
  CHECK(board::batteryPercent(3725) == 25 && board::batteryPercent(4125) == 95);
  for (uint32_t mv = 3300, last = 0; mv <= 4200; mv += 10) {
    uint8_t pc = board::batteryPercent(mv);
    CHECK(pc >= last && pc <= 100);
    last = pc;
  }
  // the build's own profile
#if GW_BOARD == GW_BOARD_SLZB06MG26U
  CHECK(&board::current() == &S);
  CHECK_STR(GW_BOARD_KEY, "slzb-06mg26u");
  CHECK(GW_SMALL_PSRAM && GW_WITH_EFR32 && GW_WITH_GECKO && !GW_RADIO_TI && !GW_WITH_TI);
#elif GW_BOARD == GW_BOARD_SLZB06U
  CHECK(&board::current() == &board::of(GW_BOARD_SLZB06U));
  CHECK_STR(GW_BOARD_KEY, "slzb-06u");
  CHECK(GW_SMALL_PSRAM && GW_WITH_TI && GW_WITH_RADIO_BRIDGE);
  // (1.9.0) the ZIGMon radio client on the CC2652P: no Gecko bootloader, .gbl images or EFR32 radio modes
  CHECK(GW_WITH_EFR32 && GW_RADIO_TI && !GW_WITH_GECKO);
#elif GW_BOARD == GW_BOARD_WS_C5KIT
  CHECK(&board::current() == &W);
  CHECK_STR(GW_BOARD_KEY, "ws-c5-wifi6-kit");
  CHECK(!GW_SMALL_PSRAM && !GW_WITH_EFR32);
#elif GW_BOARD == GW_BOARD_M5CORE2
  // (1.14.0) the M5Stack Core2: Bluetooth Classic (no NimBLE), its screen; no IR, 433 MHz or WS2812 (IRAM)
  CHECK(&board::current() == &board::of(GW_BOARD_M5CORE2));
  CHECK_STR(GW_BOARD_KEY, "m5stack-core2");
  CHECK(GW_IS_CORE2 && GW_WITH_BT_CLASSIC && !GW_WITH_NIMBLE && GW_WITH_SCREEN && GW_WITH_AUDIO);
  CHECK(!GW_WITH_IR && !GW_WITH_RF433 && !GW_WITH_RGB_LED && !GW_WITH_EFR32 && !GW_SMALL_PSRAM);
#else
  CHECK(&board::current() == &G);
  CHECK_STR(GW_BOARD_KEY, "generic");
  CHECK(!GW_SMALL_PSRAM);
#endif
  CHECK_STR(board::key(), GW_BOARD_KEY);
#if GW_BOARD != GW_BOARD_M5CORE2
  CHECK(GW_WITH_NIMBLE && !GW_WITH_BT_CLASSIC && GW_WITH_AUDIO);   // (1.12.0) every other board: BLE, and I2S audio
  CHECK(GW_WITH_IR && GW_WITH_RF433 && GW_WITH_RGB_LED && !GW_WITH_SCREEN && !GW_IS_CORE2);
#endif
  {
    // (1.14.0) the Core2's profile, whatever this build is
    const board::Profile& C = board::of(GW_BOARD_M5CORE2);
    CHECK_STR(C.key, "m5stack-core2");
    CHECK_STR(C.name, "M5Stack Core2");
    CHECK(board::byKey("m5stack-core2") == &C && board::isCore2(C) && !board::isCore2(G));
    CHECK(!C.ethernet && C.rgbLed == -1 && C.button == -1 && C.psramBytes == 8u * 1024u * 1024u && !C.consoleUsb);
    // (i2c 1.0.3) the I2C module's default: the Core2's Port A 32 / 33 (was 8 / 9: GPIO 6-11 are its SPI flash's)
    {
      int sda = 0, scl = 0;
      board::i2cDefaultPins(C, &sda, &scl);
      CHECK(sda == 32 && scl == 33 && !board::flashPin(0, sda) && !board::flashPin(0, scl));
      board::i2cDefaultPins(G, &sda, &scl);
      CHECK(sda == 8 && scl == 9);   // the S3 DevKit's header
      board::i2cDefaultPins(board::of(GW_BOARD_SLZB06MG26U), &sda, &scl);
      CHECK(sda == -1 && scl == -1);
      for (int pin = 6; pin <= 11; pin++) CHECK(board::flashPin(0, pin) && !board::flashPin(1, pin));
      CHECK(!board::flashPin(0, 5) && !board::flashPin(0, 12));
    }
    bool lcd = false, spk = false, touch = false;
    for (size_t i = 0; i < C.nReserved; i++) {
      if (C.reserved[i].pin == 5) lcd = true;
      if (C.reserved[i].pin == 12) spk = true;
      if (C.reserved[i].pin == 39) touch = true;
    }
    CHECK(lcd && spk && touch);
  }
  // (1.13.0) the WROOM-32 profile is gone: its key is unknown, its id is the generic profile
  CHECK(board::byKey("esp32-wroom32") == nullptr && &board::of(5) == &G);
  CHECK(board::scaled(G, 16, 10) == 16 && board::scaled(S, 16, 10) == 12);
  CHECK(!board::isBoardLed(G, 1));
  // the radio setting
  uint8_t r = 9;
  CHECK(board::parseRadio("reset", &r) && r == board::RADIO_RESET);
  CHECK(board::parseRadio("run", &r) && r == board::RADIO_RUN);
  CHECK(!board::parseRadio("off", &r) && !board::parseRadio(nullptr, &r));
  CHECK_STR(board::radioName(board::RADIO_RESET), "reset");
  CHECK_STR(board::radioName(board::RADIO_RUN), "run");
  board::Settings d = board::defaults(S);
  CHECK(d.radio == board::RADIO_RESET && d.rj45Leds && d.linkLed == 45 && d.eth.cs == 2);
}

static void testIds() {
  printf("board ids: missing = generic, the characters, the same board\n");
  CHECK_STR(board::normKey(nullptr), "generic");
  CHECK_STR(board::normKey(""), "generic");
  CHECK_STR(board::normKey("slzb-06mg26u"), "slzb-06mg26u");
  CHECK(board::normKey("ab") == nullptr && board::normKey("SLZB-06") == nullptr && board::normKey("-slzb") == nullptr);
  CHECK(board::normKey("a234567890123456") != nullptr && board::normKey("a2345678901234567") == nullptr);
  CHECK(board::normKey("slzb_06") == nullptr && board::normKey("6slzb") == nullptr);
  CHECK(board::sameBoard("", "generic") && board::sameBoard(nullptr, "generic") && board::sameBoard("generic", ""));
  CHECK(board::sameBoard("slzb-06mg26u", "slzb-06mg26u"));
  CHECK(!board::sameBoard("slzb-06mg26u", "generic") && !board::sameBoard("", "slzb-06mg26u"));
  CHECK(!board::sameBoard("BAD!", "BAD!"));   // an invalid id is never "the same"
}

static void testPins() {
  printf("board pins: the W5500's, the LEDs, no free GPIO header\n");
  const uint8_t S3 = (uint8_t)led::T_ESP32S3, E32 = (uint8_t)led::T_ESP32, C3 = (uint8_t)led::T_ESP32C3;
  CHECK(board::ethPinsProblem(S, S.eth, true, S3) == nullptr);           // the board's own wiring
  board::EthPins none = {-1, -1, -1, -1, -1, -1};
  CHECK(board::ethPinsProblem(G, none, false, S3) == nullptr);           // not wanted: none is fine
  const char* w = board::ethPinsProblem(G, none, true, S3);
  CHECK(w && strstr(w, "W5500 SCK") && strstr(w, "needed"));
  board::EthPins e = {12, 13, 11, 10, 9, 14};                            // a W5500 wired to a DevKitC
  CHECK(board::ethPinsProblem(G, e, true, S3) == nullptr);
  board::EthPins twice = {12, 13, 11, 12, -1, -1};
  w = board::ethPinsProblem(G, twice, true, S3);
  CHECK(w && strstr(w, "the same GPIO 12"));
  board::EthPins flash = {12, 13, 11, 30, -1, -1};
  w = board::ethPinsProblem(G, flash, true, S3);
  CHECK(w && strstr(w, "W5500 CS") && strstr(w, "flash"));
  board::EthPins usb = {19, 13, 11, 10, -1, -1};
  w = board::ethPinsProblem(G, usb, true, S3);
  CHECK(w && strstr(w, "W5500 SCK"));
  board::EthPins big = {12, 13, 11, 49, -1, -1};
  CHECK(board::ethPinsProblem(G, big, true, S3) != nullptr);
  // the classic ESP32: 34-39 are input only - MISO and INT may use them, SCK may not
  board::EthPins in = {18, 39, 23, 4, 34, -1};
  CHECK(board::ethPinsProblem(G, in, true, E32) == nullptr);
  board::EthPins inBad = {36, 19, 23, 4, -1, -1};
  CHECK(board::ethPinsProblem(G, inBad, true, E32) != nullptr);
  board::EthPins c3 = {4, 5, 6, 7, -1, -1};
  CHECK(board::ethPinsProblem(G, c3, true, C3) == nullptr);
  // the whole section
  board::Settings s = board::defaults(S);
  CHECK(board::settingsProblem(S, s, S3) == nullptr);
  s.linkLed = 2;   // a W5500 pin
  CHECK(board::settingsProblem(S, s, S3) && strstr(board::settingsProblem(S, s, S3), "link LED"));
  s.linkLed = 46;  // the status LED
  CHECK(board::settingsProblem(S, s, S3) != nullptr);
  s.linkLed = -1;
  CHECK(board::settingsProblem(S, s, S3) == nullptr);
  s.radio = 7;
  CHECK(board::settingsProblem(S, s, S3) != nullptr);
  // the board's LEDs are allowed although they are strapping pins; elsewhere they are not
  CHECK(board::isBoardLed(S, 46) && board::isBoardLed(S, 45) && !board::isBoardLed(S, 2) && !board::isBoardLed(S, -1));
  CHECK(!board::isBoardLed(G, 46) && !board::isBoardLed(G, 48));
  // (1.3.0) the LED page by the board: no RGB on the SLZB, its LEDs by name
  CHECK(!board::hasRgb(S) && board::hasRgb(G));
  CHECK(strcmp(board::statusLedName(S), "LED1 (status)") == 0 && strcmp(board::linkLedName(S), "LED2 (link)") == 0);
  CHECK(board::statusLedName(G) == nullptr && board::linkLedName(G) == nullptr);
  CHECK(S.button == 0 && G.button == 0);
#if GW_SLZB_U
  CHECK(led::pin2Problem(46, led::T_ESP32S3, -1) == nullptr);   // LED1: the status LED
  CHECK(led::pin2Problem(45, led::T_ESP32S3, -1) == nullptr);
#else
  CHECK(led::pin2Problem(46, led::T_ESP32S3, 48) != nullptr);   // a strapping pin on a DevKitC
#endif
  CHECK(led::pin2Problem(3, led::T_ESP32S3, -1) != nullptr);
  // no free GPIO header: ir, rf433, nRF24 only once a pin is set
  CHECK(board::gpioProblem(G, false) == nullptr && board::gpioProblem(G, true) == nullptr);
  const char* gp = board::gpioProblem(S, false);
  CHECK(gp && strstr(gp, "no free GPIO header") && strstr(gp, "SLZB"));
  CHECK(board::gpioProblem(S, true) == nullptr);
  CHECK_STR(board::gpioNote(G), "");
  CHECK(strstr(board::gpioNote(S), "No free GPIO header") != nullptr);
  CHECK(strlen("Remote sockets, doorbells and sensors on 433 MHz: sends and learns codes") + strlen(board::gpioNote(S)) < 160);
  // tables scaled down where PSRAM is small
  CHECK(board::scaled(G, 32, 8) == 32 && board::scaled(S, 32, 8) == 24 && board::scaled(S, 8, 6) == 6);
}

static void testPriority() {
  printf("network priority: names, Ethernet's addressing\n");
  uint8_t p = 9;
  CHECK(eth::parsePriority("wifi", &p) && p == eth::P_WIFI);
  CHECK(eth::parsePriority("eth_first", &p) && p == eth::P_ETH_FIRST);
  CHECK(eth::parsePriority("eth_only", &p) && p == eth::P_ETH_ONLY);
  CHECK(!eth::parsePriority("ethernet", &p) && !eth::parsePriority(nullptr, &p));
  CHECK_STR(eth::priorityName(eth::P_ETH_FIRST), "eth_first");
  CHECK_STR(eth::priorityName(77), "wifi");
  CHECK(!eth::usesEth(eth::P_WIFI) && eth::usesEth(eth::P_ETH_FIRST) && eth::usesEth(eth::P_ETH_ONLY));
  eth::Config d = eth::defaults(eth::P_ETH_FIRST);
  CHECK(d.priority == eth::P_ETH_FIRST && d.dhcp && !d.dnsManual && netcfg::isZeroIp(d.ip));
  CHECK(eth::defaults(9).priority == eth::P_WIFI);
  eth::Config c;
  netcfg::AddrInput dhcp{"dhcp", "", "", "", "auto", "", ""};
  CHECK(eth::validate("eth_first", dhcp, c) == nullptr && c.dhcp && c.priority == eth::P_ETH_FIRST);
  CHECK(eth::same(c, d));
  netcfg::AddrInput st{"static", "192.168.1.60", "255.255.255.0", "192.168.1.1", "manual", "1.1.1.1", ""};
  CHECK(eth::validate("eth_only", st, c) == nullptr && !c.dhcp && c.ip[3] == 60 && c.dnsManual && c.dns1[0] == 1);
  CHECK(!eth::same(c, d));
  netcfg::AddrInput badGw{"static", "192.168.1.60", "255.255.255.0", "10.0.0.1", "auto", "", ""};
  const char* e = eth::validate("eth_first", badGw, c);
  CHECK(e && strstr(e, "gateway"));
  CHECK(c.ip[3] == 60);   // untouched on an error
  e = eth::validate("both", dhcp, c);
  CHECK(e && strncmp(e, "priority", 8) == 0);
}

static void testChooser() {
  printf("network priority: when Wi-Fi joins and leaves\n");
  const uint32_t F = eth::Chooser::FALLBACK_S, R = eth::Chooser::RETURN_S;
  eth::Chooser c;
  // Wi-Fi only: always wanted, Ethernet never
  c.reset(eth::P_WIFI, 100);
  CHECK(c.wifiWanted() && !c.ethWanted() && !c.wifiOff());
  c.tick(200, true);
  CHECK(c.wifiWanted());
  // Ethernet only: never Wi-Fi, the radio off
  c.reset(eth::P_ETH_ONLY, 100);
  CHECK(!c.wifiWanted() && c.ethWanted() && c.wifiOff());
  c.tick(100 + 10 * F, false);
  CHECK(!c.wifiWanted());
  // Ethernet first, a cable at boot: Wi-Fi never joins
  c.reset(eth::P_ETH_FIRST, 1000);
  CHECK(!c.wifiWanted() && c.ethWanted() && !c.wifiOff());
  c.tick(1003, false);
  c.tick(1005, true);              // DHCP after 5 s
  c.tick(1005 + F + 5, true);
  CHECK(!c.wifiWanted());
  // ... the cable pulled: Wi-Fi joins after FALLBACK_S, not before
  c.tick(2000, false);
  c.tick(2000 + F - 1, false);
  CHECK(!c.wifiWanted());
  c.tick(2000 + F, false);
  CHECK(c.wifiWanted());
  // ... the cable back: Wi-Fi leaves after RETURN_S of Ethernet with an address
  c.tick(3000, true);
  c.tick(3000 + R - 1, true);
  CHECK(c.wifiWanted());
  c.tick(3000 + R, true);
  CHECK(!c.wifiWanted());
  // ... a flapping link does not bring Wi-Fi in
  for (uint32_t t = 4000; t < 4000 + 4 * F; t += F / 2) {
    c.tick(t, false);
    c.tick(t + 1, true);
  }
  CHECK(!c.wifiWanted());
  // Ethernet first, no cable at boot: Wi-Fi after FALLBACK_S (the board then is reachable over Wi-Fi)
  c.reset(eth::P_ETH_FIRST, 50);
  c.tick(51, false);
  CHECK(!c.wifiWanted());
  c.tick(50 + F, false);
  CHECK(c.wifiWanted());
  // the clock wrapping (monoS is uint32): still F seconds
  c.reset(eth::P_ETH_FIRST, 0xFFFFFFF0u);
  c.tick(0xFFFFFFF0u + F, false);
  CHECK(c.wifiWanted());
  // which network carries the gateway
  CHECK_STR(eth::Chooser::active(true, true), "eth");
  CHECK_STR(eth::Chooser::active(false, true), "wifi");
  CHECK_STR(eth::Chooser::active(false, false), "");
}

static void testMarker() {
  printf("firmware marker: the board field\n");
  constexpr marker::Text g = marker::make("1.1.0", "esp32s3", 1, 1795908796u);
  CHECK_STR(g.s, "ZGWFW1|1.1.0|esp32s3|1|1795908796|");   // the generic board: as it always was
  constexpr marker::Text s = marker::make("1.1.0", "esp32s3", 1, 1795908796u, "slzb-06mg26u");
  CHECK_STR(s.s, "ZGWFW1|1.1.0|esp32s3|1|1795908796|slzb-06mg26u|");
  constexpr marker::Text cur = marker::make(GW_FW_VERSION, GW_CHIP_NAME, GW_PROTOCOL_VERSION, GW_BUILD_UNIX, GW_MARKER_BOARD);
#if GW_BOARD == GW_BOARD_SLZB06MG26U
  CHECK(strstr(cur.s, "|slzb-06mg26u|") != nullptr);
#elif GW_BOARD == GW_BOARD_SLZB06U
  CHECK(strstr(cur.s, "|slzb-06u|") != nullptr);
#else
  CHECK(strstr(cur.s, "slzb") == nullptr);
#endif
  ota::Marker m;
  CHECK(ota::parseMarker(s.s, strlen(s.s), &m) && strcmp(m.board, "slzb-06mg26u") == 0 && m.build == 1795908796u);
  CHECK(ota::parseMarker(g.s, strlen(g.s), &m) && m.board[0] == 0);
  CHECK(ota::parseMarker(cur.s, strlen(cur.s), &m) && board::sameBoard(m.board, GW_BOARD_KEY));
  const char* bad[] = {"ZGWFW1|1.1.0|esp32s3|1|1795908796|x|", "ZGWFW1|1.1.0|esp32s3|1|1795908796|SLZB|",
                       "ZGWFW1|1.1.0|esp32s3|1|1795908796|slzb-06mg26u|y|", "ZGWFW1|1.1.0|esp32s3|1|1795908796||"};
  for (const char* b : bad) CHECK(!ota::parseMarker(b, strlen(b), nullptr));

  // in a stream: the board field after the five, cut anywhere; none when a NUL follows
  for (int which = 0; which < 2; which++) {
    std::string img;
    for (int i = 0; i < 2000; i++) img += (char)((i * 31 + 7) & 0xFF);
    size_t at = img.size();
    const char* mk = which ? s.s : g.s;
    img += std::string(mk, strlen(mk) + 1);   // with its NUL, as in rodata
    for (int i = 0; i < 300; i++) img += (char)(i & 0x7F);
    const uint8_t* p = (const uint8_t*)img.data();
    int ok = 0, n = 0;
    for (size_t cut = at - 3; cut <= at + strlen(mk) + 2; cut++) {
      ota::MarkerScanner sc;
      sc.feed(p, cut);
      sc.feed(p + cut, img.size() - cut);
      n++;
      ok += sc.found() && sc.complete() && sc.offset() == at && strcmp(sc.marker().board, which ? "slzb-06mg26u" : "") == 0;
    }
    CHECK(ok == n);
    ota::MarkerScanner one;   // byte by byte
    for (size_t i = 0; i < img.size(); i++) one.feed(p + i, 1);
    CHECK(one.complete() && strcmp(one.marker().board, which ? "slzb-06mg26u" : "") == 0);
  }
  {
    // found as soon as the five are there (the chip is checked then); complete only after the board
    ota::MarkerScanner sc;
    sc.feed((const uint8_t*)s.s, strlen("ZGWFW1|1.1.0|esp32s3|1|1795908796|slzb"));
    CHECK(sc.found() && !sc.complete());
    sc.feed((const uint8_t*)"-06mg26u|", 9);
    CHECK(sc.complete() && strcmp(sc.marker().board, "slzb-06mg26u") == 0);
    // what follows a marker with no board field (any other byte) ends it: generic
    ota::MarkerScanner t;
    std::string x = std::string(g.s) + "\xff\x01" + "slzb-06mg26u|";
    t.feed((const uint8_t*)x.data(), x.size());
    CHECK(t.complete() && t.marker().board[0] == 0);
    // an over-long tail is no board
    ota::MarkerScanner u;
    std::string y = std::string(g.s) + "abcdefghijklmnopqrstuvwxyz|";
    u.feed((const uint8_t*)y.data(), y.size());
    CHECK(u.complete() && u.marker().board[0] == 0);
  }
}

// firmware.json as tools/build-firmware.sh writes it now: the generic build in "builds" (as every
// reader takes it), the SLZB build in "board_builds"
static const char* M_NEW =
    "{\"product\":\"ZIGMon Gateway\",\"name\":\"ZigmonGateway\",\"version\":\"1.2.0\",\"proto\":1,"
    "\"builds\":[{\"file\":\"ZigmonGateway-1.2.0-esp32s3.bin\",\"size\":2000000,"
    "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"chip\":\"esp32s3\",\"build\":1,"
    "\"board\": \"generic\",\"fqbn\":\"x\",\"ide\":{\"board\":\"ESP32S3 Dev Module\"}}],"
    "\"board_builds\":[{\"file\":\"ZigmonGateway-1.2.0-esp32s3-slzb-06mg26u.bin\",\"size\":1990000,"
    "\"sha256\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"chip\":\"esp32s3\",\"build\":2,"
    "\"board\": \"slzb-06mg26u\",\"fqbn\":\"y\",\"ide\":{\"board\":\"ESP32S3 Dev Module\"},"
    "\"factory\":{\"file\":\"f.bin\",\"size\":3,\"sha256\":\"cc\",\"offset\":0}}],"
    "\"source\":{\"file\":\"ZigmonGateway-1.2.0.zip\",\"size\":1,\"sha256\":\"dd\"}}";
// ... as 1.1.0 wrote it: "board" was the object of Arduino IDE words (= generic)
static const char* M_OLD =
    "{\"product\":\"ZIGMon Gateway\",\"name\":\"ZigmonGateway\",\"version\":\"1.1.0\",\"proto\":1,"
    "\"builds\":[{\"file\":\"ZigmonGateway-1.1.0-esp32s3.bin\",\"size\":1997472,"
    "\"sha256\":\"2f678d7ae172adffdfb234e26732cd420e1378071a6f2a717cf9fcea30fa43f2\",\"chip\":\"esp32s3\","
    "\"build\":1795908796,\"fqbn\":\"x\",\"board\":{\"board\":\"ESP32S3 Dev Module\",\"psram\":\"OPI PSRAM\"}}]}";

static void testManifest() {
  printf("firmware.json: the build of this chip AND board\n");
  gh::Manifest m;
  char why[96];
  CHECK(gh::parseManifest(M_NEW, strlen(M_NEW), "esp32s3", "generic", &m, why, sizeof why));
  CHECK(m.hasBuild && m.builds == 2 && m.build.build == 1 && strcmp(m.build.board, "generic") == 0);
  CHECK(strstr(m.build.file, "slzb") == nullptr);
  CHECK(gh::parseManifest(M_NEW, strlen(M_NEW), "esp32s3", &m, why, sizeof why) && m.build.build == 1);   // = generic
  CHECK(gh::parseManifest(M_NEW, strlen(M_NEW), "esp32s3", "", &m, why, sizeof why) && m.build.build == 1);
  CHECK(gh::parseManifest(M_NEW, strlen(M_NEW), "esp32s3", "slzb-06mg26u", &m, why, sizeof why));
  CHECK(m.hasBuild && m.build.build == 2 && strcmp(m.build.board, "slzb-06mg26u") == 0 && strstr(m.build.file, "slzb"));
  CHECK(gh::parseManifest(M_NEW, strlen(M_NEW), "esp32c3", "slzb-06mg26u", &m, why, sizeof why) && !m.hasBuild);
  CHECK(gh::parseManifest(M_NEW, strlen(M_NEW), "esp32s3", "other-board", &m, why, sizeof why) && !m.hasBuild);
  // the 1.1.0 manifest: its build is the generic board's; an SLZB gateway finds none in it
  CHECK(gh::parseManifest(M_OLD, strlen(M_OLD), "esp32s3", "generic", &m, why, sizeof why) && m.hasBuild);
  CHECK_STR(m.build.board, "generic");
  CHECK(gh::parseManifest(M_OLD, strlen(M_OLD), "esp32s3", "slzb-06mg26u", &m, why, sizeof why) && !m.hasBuild);
  // the install: never the other board's image
  CHECK(gh::parseManifest(M_NEW, strlen(M_NEW), "esp32s3", "slzb-06mg26u", &m, why, sizeof why));
  CHECK(gh::installProblem(m, "esp32s3", "slzb-06mg26u", "1.1.0", false, 3145728, nullptr) == nullptr);
  const char* p = gh::installProblem(m, "esp32s3", "generic", "1.1.0", false, 3145728, nullptr);
  CHECK(p && strstr(p, "another board"));
  CHECK(gh::installProblem(m, "esp32s3", "1.1.0", false, 3145728, nullptr) != nullptr);   // generic gateway
  gh::Manifest none;
  CHECK(gh::parseManifest(M_OLD, strlen(M_OLD), "esp32s3", "slzb-06mg26u", &none, why, sizeof why));
  p = gh::installProblem(none, "esp32s3", "slzb-06mg26u", "1.1.0", false, 3145728, nullptr);
  CHECK(p && strstr(p, "board"));
  // two builds for one chip and board: refused; one per board: fine
  std::string two = M_NEW;
  size_t at = two.find("\"board\": \"slzb-06mg26u\"");
  two.replace(at, strlen("\"board\": \"slzb-06mg26u\""), "\"board\": \"generic\"");
  CHECK(!gh::parseManifest(two.c_str(), two.size(), "esp32s3", "generic", &m, why, sizeof why) && strstr(why, "two builds"));
  CHECK(gh::parseManifest(two.c_str(), two.size(), "esp32s3", "slzb-06mg26u", &m, why, sizeof why) && !m.hasBuild);
  // a malformed board id is refused
  std::string badB = M_NEW;
  at = badB.find("\"board\": \"slzb-06mg26u\"");
  badB.replace(at, strlen("\"board\": \"slzb-06mg26u\""), "\"board\": \"SLZB 06\"");
  CHECK(!gh::parseManifest(badB.c_str(), badB.size(), "esp32s3", "generic", &m, why, sizeof why) && strstr(why, "board"));
  // (1.14.0) a build over 4 MB is in "large_builds" (older ZIGMon skips that list): a Core2 finds its build there
  std::string large = M_NEW;
  large.insert(large.find(",\"source\""),
               ",\"large_builds\":[{\"file\":\"ZigmonGateway-1.2.0-esp32-m5stack-core2.bin\",\"size\":4300000,"
               "\"sha256\":\"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\",\"chip\":\"esp32\",\"build\":3,"
               "\"board\":\"m5stack-core2\"}]");
  CHECK(gh::parseManifest(large.c_str(), large.size(), "esp32", "m5stack-core2", &m, why, sizeof why));
  CHECK(m.hasBuild && m.build.build == 3 && m.builds == 3 && m.build.size == 4300000);
  CHECK(gh::parseManifest(large.c_str(), large.size(), "esp32s3", "generic", &m, why, sizeof why) && m.build.build == 1);
  // "board_builds" alone is not enough: a manifest needs "builds"
  std::string noBuilds = M_NEW;
  noBuilds.replace(noBuilds.find("\"builds\""), 8, "\"xbuilds\"");
  CHECK(!gh::parseManifest(noBuilds.c_str(), noBuilds.size(), "esp32s3", "slzb-06mg26u", &m, why, sizeof why));
}

int main() {
  printf("== board profiles and Ethernet (%s)\n", GW_BOARD_KEY);
  testProfiles();
  testPicoProfile();
  testIds();
  testPins();
  testPriority();
  testChooser();
  testMarker();
  testManifest();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
