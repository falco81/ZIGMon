// ZIGMon ESP32 Gateway firmware 1.3.0 (protocol v1): see esp32/README.md and esp32/PROTOCOL.md.
//
// An ESP32 on your Wi-Fi that ZIGMon pairs with, detects and controls. Its features are
// modules: Yeelock (Xiaomi Yeelock BLE locks, several per gateway) and the Status LED (the
// board's RGB LED: off by default, a status signal, or set from ZIGMon; Identify blinks it);
// (1.1.0) BLE sensors (blesense) and BLE presence (blepresence), Infrared (AC units as
// thermostats, learned remote buttons) and 433 MHz (remote sockets, doorbells, sensors; a CC1101 or
// a plain OOK pair), all four off until switched on; (1.2.0) Light remotes (lamps of 2.4 GHz remotes
// over an nRF24L01+, BLE lamps over the ESP32's own radio), off until switched on; (1.3.0) the board's
// button and the gateway's health (chip temperature, diagnostics), off until switched on, and the data
// partition (a persistent log, store-and-forward of events, room for learned codes), off until switched on.
//
//   Primary target: ESP32-S3-N16R8 (16 MB flash, 8 MB octal PSRAM), board "ESP32S3 Dev Module".
//   Also: classic ESP32 and ESP32-C3 (anything with BLE); the SMLIGHT SLZB-06Mg26U (Ethernet/PoE,
//   no Zigbee: GW_BOARD in gw_config.h, esp32/README.md section 16).
//   Arduino core for ESP32 3.x (ESP-IDF 5); libraries: NimBLE-Arduino 1.4.x or 2.x, ArduinoJson 7.x,
//   (1.1.0) IRremoteESP8266, rc-switch, SmartRC-CC1101-Driver-Lib, (1.2.0) RF24 (README.md section 2;
//   GW_WITH_IR / GW_WITH_RF433 / GW_WITH_RF24 in gw_config.h build without them).
//
// First steps (serial monitor at 115200 baud, line ending "Newline" or "Both NL & CR"):
//   wifi set "My Wi-Fi" mypassword
//   password
//   status            -> open https://<hostname>.local/ and accept the self-signed certificate
//                        after comparing its fingerprint with `fingerprint`

#include <Arduino.h>

#include "core_announce.h"
#include "core_auth.h"
#include "core_board_hw.h"
#include "core_bootcrumb.h"
#include "core_cert.h"
#include "core_cli.h"
#include "core_config.h"
#include "core_datafs.h"
#include "core_events.h"
#include "core_fallback.h"
#include "core_health.h"
#include "core_ghupdate.h"
#include "core_https.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_ota.h"
#include "core_registry.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_worker.h"
#include "core_wifimulti.h"
#include "gw_config.h"

// ---- Modules: one line each. Adding a module = its mod_<id>.cpp + one line here. -----------
#include "mod_blepresence.h"
#include "mod_blesense.h"
#include "mod_blesniff.h"
#include "mod_efr32radio.h"
#include "mod_tiradio.h"
#include "mod_zbmon.h"
#include "mod_rfguard.h"
#include "mod_gpower.h"
#include "mod_blelr.h"
#include "mod_radiohist.h"
#include "mod_rangetest.h"
#include "mod_button.h"
#include "mod_gpio.h"
#include "mod_health.h"
#include "mod_i2c.h"
#include "mod_ir.h"
#include "mod_led.h"
#include "mod_lightremote.h"
#include "mod_localrules.h"
#include "mod_onewire.h"
#include "mod_rf433.h"
#include "mod_wifisniff.h"
#include "mod_blehid.h"
#include "mod_yeelock.h"
#include "mod_tuyalock.h"
#include "mod_bleproxy.h"
#include "mod_audio.h"
#include "mod_deck.h"
#include "mod_screen.h"
#include "mod_pirateaudio.h"
#include "core_core2.h"
#if GW_IS_LINUX
#include <thread>
#include "linux_platform.h"
#endif
#if GW_IS_PICO
#include "pico_platform.h"
#endif

static void registerModules() {
#if GW_WITH_BLEGATT   // (Pi) BlueZ's GATT on the Raspberry Pi
  gw::registry::add(gw::yeelockModule());
  gw::registry::add(gw::tuyalockModule());     // (1.4.0) Tuya BLE locks, off by default
  gw::registry::add(gw::bleproxyModule());     // (1.6.0) a Bluetooth proxy for Home Assistant (ESPHome API), off by default
#endif
  gw::registry::add(gw::ledModule());
#if GW_WITH_BLESCAN   // (Pi) BlueZ's advertisements on the Raspberry Pi
  gw::registry::add(gw::blesenseModule());     // (1.1.0) off by default
  gw::registry::add(gw::blepresenceModule());  // (1.1.0) off by default
#endif
#if !GW_IS_LINUX && !GW_IS_PICO   // (Pi) not on the Raspberry Pi build: no RMT/CC1101, no board button, no monitor mode
  // (Pico) nor on the Pico 2 W: listed as not available there (board::unavailable)
  gw::registry::add(gw::irModule());      // (1.1.0) off by default
  gw::registry::add(gw::rf433Module());   // (1.1.0) off by default
#endif
#if GW_WITH_LIGHTREMOTE
  gw::registry::add(gw::lightremoteModule());   // (1.2.0) off by default
#endif
  // (Pi) on the Raspberry Pi too: the 40-pin header's GPIO (the kernel's GPIO device), I2C (/dev/i2c-1), 1-Wire (w1-gpio)
  gw::registry::add(gw::gpioModule());         // (1.3) off by default
  gw::registry::add(gw::i2cModule());          // (1.3) off by default
  gw::registry::add(gw::onewireModule());      // (1.3) off by default
  gw::registry::add(gw::localrulesModule());   // (1.3) off by default
#if GW_WITH_TI && !GW_RADIO_TI
  // (1.8.0) the SLZB-06U's CC2652P on a page of its own - only in a build without ZIGMon radio (GW_WITH_EFR32=0); with it
  // (1.9.0, the default) the efr32radio module drives the chip: one radio page, the EFR32's
  gw::registry::add(gw::tiradioModule());
#endif
#if GW_WITH_EFR32
  gw::registry::add(gw::efr32radioModule());    // (EFR32) the SLZB-06Mg26U's EFR32 as a second radio; off by default
  gw::registry::add(gw::zbmonModule());        // (1.5.0) its submodules: under it in the menu, off by default
  gw::registry::add(gw::rfguardModule());
  gw::registry::add(gw::gpowerModule());
  gw::registry::add(gw::blelrModule());
  gw::registry::add(gw::radiohistModule());
  gw::registry::add(gw::rangetestModule());
#endif
#if !GW_IS_LINUX   // (Pi) not on the Raspberry Pi build: no RMT/CC1101, no board button, no monitor mode
  gw::registry::add(gw::buttonModule());   // (1.3.0) off by default
#endif
  gw::registry::add(gw::healthModule());   // (1.3.0) off by default
#if !GW_IS_LINUX && !GW_IS_PICO   // (Pi) not on the Raspberry Pi build; (Pico) the CYW43439 has no monitor mode
  gw::registry::add(gw::wifisniffModule());   // (1.3.0) the Wi-Fi sniffer: its switch is the Wi-Fi mode, off by default
#endif
#if GW_WITH_BLESCAN
  gw::registry::add(gw::blesniffModule());    // (1.11.0) the Bluetooth sniffer (PROTOCOL.md 23), off by default
#endif
#if GW_WITH_AUDIO
  gw::registry::add(gw::audioModule());       // (1.12.0) audio (PROTOCOL.md 24): Bluetooth Classic or I2S, off by default
#endif
#if GW_WITH_SCREEN
  gw::registry::add(gw::screenModule());      // (1.14.0) the M5Stack Core2's display and touch panel, on by default
#endif
#if GW_WITH_SCREEN || GW_IS_LINUX
  gw::registry::add(gw::deckModule());        // (1.14.0, PROTOCOL.md 25) touch tiles laid out in ZIGMon, off by default
#endif
#if GW_IS_LINUX
  gw::registry::add(gw::pirateaudioModule()); // (Pi) the Pimoroni Pirate Audio HAT: its display and buttons, off by default
#endif
#if GW_WITH_BLEHID
  gw::registry::add(gw::blehidModule());      // (PROTOCOL.md 19) the gateway as a Bluetooth LE remote (HID); off by default
#endif
  // gw::registry::add(gw::relayModule());   // e.g. a future mod_relay.cpp
}

// ----------------------------------------------------------------------------------------------

// (1.3.0) the loop task's stack: the core's 8 KB had only 1 KB never used (the CLI, the modules' loops)
#if defined(SET_LOOP_TASK_STACK_SIZE)
SET_LOOP_TASK_STACK_SIZE(GW_LOOP_STACK);
#endif

void setup() {
  using namespace gw::bootcrumb;
  // (Pico) First of all: where the last start stopped (the watchdog's scratch registers), the watchdog armed; then
  // setup() and loop() again in a task with a stack of their own (the core's is 4 KB: pico_platform.h)
  begin();
#if GW_IS_PICO
  if (gwPicoMoveToMainTask(GW_PICO_MAIN_STACK)) return;
#endif
  // (Ethernet) The board's own parts first: a radio chip this firmware does not use held in reset,
  // its LEDs dark (core_board_hw.h).
  stage(S_EARLY);
  if (!skipped(S_EARLY)) gw::board::earlyInit();
  // Before anything else: some boards light their RGB LED at power-up; it must not stay lit.
  stage(S_LED);
  if (!skipped(S_LED)) gw::ledEarlyOff();
  // (1.0.2) Before any TLS: mbedTLS allocates in PSRAM (when the core and the board allow it),
  // so the web server's and the cloud import's TLS sessions don't exhaust internal RAM.
  stage(S_MEM);
  if (!skipped(S_MEM)) gw::mem::begin();

  stage(S_SERIAL);
  Serial.begin(115200);
  // USB CDC (native USB on the S3/C3) needs a moment for the host to open the port.
  uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 1500) delay(10);

  stage(S_LOG);
  gw::lockInit();
  gw::log::begin();
  Serial.println();
  Serial.printf("ZIGMon Gateway %s on %s, board %s (%s)\n", GW_FW_VERSION, gw::chipModel(), gw::board::key(),
                gw::havePsram() ? "PSRAM found" : "no PSRAM");
  report();   // where the last start stopped, rescue mode
  LOGI("mem", "mbedTLS allocations: %s", gw::mem::tlsAllocator());
  gw::mem::log("boot", "at start");

  stage(S_CONFIG);
  if (!skipped(S_CONFIG)) gw::config::begin();
  stage(S_HEALTH);
  if (!skipped(S_HEALTH)) gw::health::begin();        // (1.3) this boot counted: three early crashes in a row = safe mode
  stage(S_WIFIMULTI);
  if (!skipped(S_WIFIMULTI)) gw::wifimulti::begin();  // (1.3) the fallback Wi-Fi networks
  stage(S_DATAFS);
  if (!skipped(S_DATAFS)) gw::datafs::begin();        // (1.3.0) the data partition, when switched on (off by default)
  stage(S_BOARD);
  if (!skipped(S_BOARD)) {
    gw::Guard g;
    gw::board::begin();       // (Ethernet) the board's pins claimed, the radio logged
  }
  stage(S_CORE2);
  if (!skipped(S_CORE2)) {
    gw::Guard g;
    gw::core2hw::begin();     // (1.14.0) the M5Stack Core2: its display (dark), touch panel and power chip
  }
  // (1.0.3) The boot decision of a firmware update: on trial, or back to the previous image.
  stage(S_OTA);
  if (!skipped(S_OTA)) gw::ota::begin();
  stage(S_GHUPDATE);
  if (!skipped(S_GHUPDATE)) gw::ghupdate::begin();      // (1.1.0) updates from GitHub: the setting (off by default)
#if GW_IS_LINUX
  // (1.15.0) an update over the air brings the program only: a helper older than this firmware is said in the log
  std::thread([] {
    int v = gwLinuxHelperVersion();
    if (v < 0) LOGW("sys", "the root helper does not answer: is zigmon-gw-helper.path installed and enabled?");
    else if (v < GW_PI_HELPER_VERSION)
      LOGW("sys", "the root helper is version %d, this firmware needs %d: run install.sh from the newest bundle once", v,
           GW_PI_HELPER_VERSION);
  }).detach();
#endif
  if (!skipped(S_CONFIG)) gw::log::setLevel((gw::log::Level)gw::config::logLevel());
  stage(S_EVENTS);
  if (!skipped(S_EVENTS)) gw::events::begin();
  stage(S_AUTH);
  if (!skipped(S_AUTH)) gw::auth::begin();
  stage(S_WORKER);
  if (!skipped(S_WORKER)) gw::worker::begin();        // the network worker (cloud import, network tests)
  stage(S_ANNOUNCE);
  if (!skipped(S_ANNOUNCE)) gw::announce::begin();    // (PROTOCOL.md 15) "Tell ZIGMon when my address changes" (off by default)

  stage(S_MODULES);
  if (!skipped(S_MODULES)) {
    registerModules();
    gw::registry::beginAll();   // modules load their NVS settings; the BLE task waits for a job
  }
  stage(S_FALLBACK);
  if (!skipped(S_FALLBACK)) gw::fallback::begin();    // (PROTOCOL.md 20) the fallback rules from ZIGMon (none until ZIGMon sends them)
  gw::mem::log("boot", "after the modules");

  stage(S_NET);
  if (!skipped(S_NET)) gw::net::begin();              // Wi-Fi and/or Ethernet up (lwIP is needed by the servers)
  gw::mem::log("boot", "after the network");
  stage(S_CERT);
  if (skipped(S_CERT) || skipped(S_HTTPS)) {
    LOGW("boot", "rescue mode: the web UI and the ZIGMon API are off (`boot`)");
  } else if (!gw::cert::ensure()) {
    LOGE("boot", "no TLS certificate: the web UI and the ZIGMon API are off");
  } else if ((stage(S_HTTPS), !gw::https::begin())) {
    LOGE("boot", "the HTTPS server did not start");
  } else {
    gw::signal::setHttpsUp(true);   // else the status LED shows red
  }
  if (!skipped(S_CONFIG))
    LOGI("boot", "id %s, hostname %s.local, cert %.16s...", gw::gatewayId(), gw::config::net().hostname,
         gw::cert::fingerprint());
  gw::mem::log("boot", "after the HTTPS server");
  gw::mem::selfCheck("at boot");   // warns in the log and on the System page
  gw::mem::afterBoot();            // (1.3.0, RAM) from now on malloc() above 256 bytes: PSRAM first
  if (!skipped(S_AUTH) && !gw::auth::passwordSet())
    LOGW("boot", "no admin password yet: run `password` here (or use the first-run page for 10 min)");
  stage(S_CLI);
  gw::cli::begin();
  setupDone();
}

// (PROTOCOL.md 11.12) Each step names itself (gw::console::loopStage: one pointer store): a web console line the loop
// did not take in time says what it was busy in. registry::loopAll names each module. (Pico) Each also leaves its crumb
// (gw::bootcrumb::stage: where a hang or a crash stopped, the watchdog's heartbeat); in rescue mode a skipped part's
// loop is not run.
void loop() {
  using gw::console::loopStage;
  using namespace gw::bootcrumb;
  stage(S_L_CLI);
  loopStage("cli");
  gw::cli::loop();
  stage(S_L_NET);
  loopStage("network");
  if (!skipped(S_NET)) gw::net::loop();
  stage(S_L_BOARD);
  loopStage("board");
  if (!skipped(S_BOARD)) gw::board::loop();          // (Ethernet) the link LED
  stage(S_L_OTA);
  loopStage("ota");
  if (!skipped(S_OTA)) gw::ota::loop();              // (1.0.3) confirm or revert a firmware on trial
  stage(S_L_MODULES);
  if (!skipped(S_MODULES)) gw::registry::loopAll();
  stage(S_L_CORE2);
  if (!skipped(S_CORE2)) gw::core2hw::loop();        // (1.14.0) a vibration ended on time, the battery fresh
  stage(S_L_FALLBACK);
  loopStage("fallback");
  if (!skipped(S_FALLBACK)) gw::fallback::loop();    // (PROTOCOL.md 20) a counter checked while ZIGMon is online; runs them while it is not
  stage(S_L_HEALTH);
  loopStage("health");
  if (!skipped(S_HEALTH)) gw::health::loop();        // (1.3) stable after 60 s, the weekly reboot, the watchdog
  stage(S_L_DATAFS);
  loopStage("datafs");
  if (!skipped(S_DATAFS)) gw::datafs::loop();        // (1.3.0) its format, the persistent log's flush
  stage(S_L_ANNOUNCE);
  loopStage("announce");
  if (!skipped(S_ANNOUNCE)) gw::announce::loop();    // (PROTOCOL.md 15) a notice to ZIGMon when the address changed (opt-in)
  stage(S_L_DEFERRED);
  loopStage("deferred");
  gw::runDeferred();
  stage(S_L_MEM);
  loopStage("mem");
  gw::mem::loop();            // (1.3.0, RAM) samples internal RAM, renews the banner, logs a failed allocation
  gw::bootcrumb::loop();      // a minute up: an old stop no longer counts toward rescue mode
  stage(S_L_IDLE);
  loopStage("idle");
  delay(5);
}
