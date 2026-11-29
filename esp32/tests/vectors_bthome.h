// Generated from the BTHome project's own parser tests (github.com/Bluetooth-Devices/bthome-ble,
// tests/test_parser_v2.py, MIT): each unencrypted BTHome v2 frame (the service data after 0xFCD2) with
// the values its test expects. Do not edit; regenerate when the format grows.
#pragma once
struct BtVal { const char* key; double v; };
struct BtBin { const char* key; bool on; };
struct BtEv { const char* kind; const char* type; int steps; };
struct BtVector { const char* name; const unsigned char* data; unsigned len; const BtVal* vals; unsigned nv;
                  const BtBin* bins; unsigned nb; const BtEv* evs; unsigned ne; };
static const unsigned char kBtD0[] = {0x40, 0x01, 0x5d, 0xfe, 0x5d, 0x09, 0x03, 0xb7, 0x18};
static const BtVal kBtV0[] = {{"battery", 93.0}};
static const BtBin kBtB0[] = {{"", false}};
static const BtEv kBtE0[] = {{"", "", 0}};
static const unsigned char kBtD1[] = {0x40, 0x02, 0xca, 0x09, 0x03, 0xbf, 0x13};
static const BtVal kBtV1[] = {{"temperature", 25.06}, {"humidity", 50.55}};
static const BtBin kBtB1[] = {{"", false}};
static const BtEv kBtE1[] = {{"", "", 0}};
static const unsigned char kBtD2[] = {0x40, 0x00, 0x09, 0x01, 0x5d, 0x02, 0x5d, 0x09, 0x03, 0xb7, 0x18};
static const BtVal kBtV2[] = {{"temperature", 23.97}, {"humidity", 63.27}, {"battery", 93.0}};
static const BtBin kBtB2[] = {{"", false}};
static const BtEv kBtE2[] = {{"", "", 0}};
static const unsigned char kBtD3[] = {0x40, 0x04, 0x13, 0x8a, 0x01};
static const BtVal kBtV3[] = {{"pressure", 1008.83}};
static const BtBin kBtB3[] = {{"", false}};
static const BtEv kBtE3[] = {{"", "", 0}};
static const unsigned char kBtD4[] = {0x40, 0x05, 0x13, 0x8a, 0x14};
static const BtVal kBtV4[] = {{"illuminance", 13460.67}};
static const BtBin kBtB4[] = {{"", false}};
static const BtEv kBtE4[] = {{"", "", 0}};
static const unsigned char kBtD5[] = {0x40, 0x06, 0x5e, 0x1f};
static const BtVal kBtV5[] = {{"mass", 80.3}};
static const BtBin kBtB5[] = {{"", false}};
static const BtEv kBtE5[] = {{"", "", 0}};
static const unsigned char kBtD6[] = {0x40, 0x07, 0x3e, 0x1d};
static const BtVal kBtV6[] = {{"mass", 74.86}};
static const BtBin kBtB6[] = {{"", false}};
static const BtEv kBtE6[] = {{"", "", 0}};
static const unsigned char kBtD7[] = {0x40, 0x08, 0xca, 0x06};
static const BtVal kBtV7[] = {{"dew_point", 17.38}};
static const BtBin kBtB7[] = {{"", false}};
static const BtEv kBtE7[] = {{"", "", 0}};
static const unsigned char kBtD8[] = {0x40, 0x09, 0x60};
static const BtVal kBtV8[] = {{"count", 96.0}};
static const BtBin kBtB8[] = {{"", false}};
static const BtEv kBtE8[] = {{"", "", 0}};
static const unsigned char kBtD9[] = {0x40, 0x0a, 0x13, 0x8a, 0x14};
static const BtVal kBtV9[] = {{"energy", 1346.067}};
static const BtBin kBtB9[] = {{"", false}};
static const BtEv kBtE9[] = {{"", "", 0}};
static const unsigned char kBtD10[] = {0x40, 0x0b, 0x02, 0x1b, 0x00};
static const BtVal kBtV10[] = {{"power", 69.14}};
static const BtBin kBtB10[] = {{"", false}};
static const BtEv kBtE10[] = {{"", "", 0}};
static const unsigned char kBtD11[] = {0x40, 0x0c, 0x02, 0x0c};
static const BtVal kBtV11[] = {{"voltage", 3.074}};
static const BtBin kBtB11[] = {{"", false}};
static const BtEv kBtE11[] = {{"", "", 0}};
static const unsigned char kBtD12[] = {0x40, 0x0f, 0x01};
static const BtVal kBtV12[] = {{"", 0}};
static const BtBin kBtB12[] = {{"generic", true}};
static const BtEv kBtE12[] = {{"", "", 0}};
static const unsigned char kBtD13[] = {0x40, 0x10, 0x01};
static const BtVal kBtV13[] = {{"", 0}};
static const BtBin kBtB13[] = {{"power", true}};
static const BtEv kBtE13[] = {{"", "", 0}};
static const unsigned char kBtD14[] = {0x40, 0x11, 0x00};
static const BtVal kBtV14[] = {{"", 0}};
static const BtBin kBtB14[] = {{"opening", false}};
static const BtEv kBtE14[] = {{"", "", 0}};
static const unsigned char kBtD15[] = {0x40, 0x2d, 0x01};
static const BtVal kBtV15[] = {{"", 0}};
static const BtBin kBtB15[] = {{"window", true}};
static const BtEv kBtE15[] = {{"", "", 0}};
static const unsigned char kBtD16[] = {0x40, 0x0d, 0x12, 0x0c, 0x0e, 0x02, 0x1c};
static const BtVal kBtV16[] = {{"pm25", 3090.0}, {"pm10", 7170.0}};
static const BtBin kBtB16[] = {{"", false}};
static const BtEv kBtE16[] = {{"", "", 0}};
static const unsigned char kBtD17[] = {0x40, 0x12, 0xe2, 0x04};
static const BtVal kBtV17[] = {{"co2", 1250.0}};
static const BtBin kBtB17[] = {{"", false}};
static const BtEv kBtE17[] = {{"", "", 0}};
static const unsigned char kBtD18[] = {0x40, 0x13, 0x33, 0x01};
static const BtVal kBtV18[] = {{"tvoc", 307.0}};
static const BtBin kBtB18[] = {{"", false}};
static const BtEv kBtE18[] = {{"", "", 0}};
static const unsigned char kBtD19[] = {0x40, 0x14, 0x02, 0x0c};
static const BtVal kBtV19[] = {{"moisture", 30.74}};
static const BtBin kBtB19[] = {{"", false}};
static const BtEv kBtE19[] = {{"", "", 0}};
static const unsigned char kBtD20[] = {0x40, 0x3a, 0x04};
static const BtVal kBtV20[] = {{"", 0}};
static const BtBin kBtB20[] = {{"", false}};
static const BtEv kBtE20[] = {{"button", "long_press", 0}};
static const unsigned char kBtD21[] = {0x40, 0x3a, 0x00, 0x3a, 0x01, 0x3a, 0x03};
static const BtVal kBtV21[] = {{"", 0}};
static const BtBin kBtB21[] = {{"", false}};
static const BtEv kBtE21[] = {{"button", "press", 0}, {"button", "triple_press", 0}};
static const unsigned char kBtD22[] = {0x40, 0x3a, 0x80};
static const BtVal kBtV22[] = {{"", 0}};
static const BtBin kBtB22[] = {{"", false}};
static const BtEv kBtE22[] = {{"button", "hold_press", 0}};
static const unsigned char kBtD23[] = {0x40, 0x3a, 0x81};
static const BtVal kBtV23[] = {{"", 0}};
static const BtBin kBtB23[] = {{"", false}};
static const BtEv kBtE23[] = {{"button", "hold_release", 0}};
static const unsigned char kBtD24[] = {0x40, 0x3a, 0x80, 0x3a, 0x81, 0x3a, 0x00};
static const BtVal kBtV24[] = {{"", 0}};
static const BtBin kBtB24[] = {{"", false}};
static const BtEv kBtE24[] = {{"button", "hold_press", 0}, {"button", "hold_release", 0}};
static const unsigned char kBtD25[] = {0x40, 0x3c, 0x01, 0x03};
static const BtVal kBtV25[] = {{"", 0}};
static const BtBin kBtB25[] = {{"", false}};
static const BtEv kBtE25[] = {{"dimmer", "rotate_left", 3}};
static const unsigned char kBtD26[] = {0x40, 0x3c, 0x02, 0xc8};
static const BtVal kBtV26[] = {{"", 0}};
static const BtBin kBtB26[] = {{"", false}};
static const BtEv kBtE26[] = {{"dimmer", "rotate_right", 200}};
static const unsigned char kBtD27[] = {0x40, 0x3f, 0x02, 0x0c};
static const BtVal kBtV27[] = {{"rotation", 307.4}};
static const BtBin kBtB27[] = {{"", false}};
static const BtEv kBtE27[] = {{"", "", 0}};
static const unsigned char kBtD28[] = {0x40, 0x40, 0x0c, 0x00};
static const BtVal kBtV28[] = {{"distance", 12.0}};
static const BtBin kBtB28[] = {{"", false}};
static const BtEv kBtE28[] = {{"", "", 0}};
static const unsigned char kBtD29[] = {0x40, 0x41, 0x4e, 0x00};
static const BtVal kBtV29[] = {{"distance", 7.8}};
static const BtBin kBtB29[] = {{"", false}};
static const BtEv kBtE29[] = {{"", "", 0}};
static const unsigned char kBtD30[] = {0x40, 0x42, 0x4e, 0x34, 0x00};
static const BtVal kBtV30[] = {{"duration", 13.39}};
static const BtBin kBtB30[] = {{"", false}};
static const BtEv kBtE30[] = {{"", "", 0}};
static const unsigned char kBtD31[] = {0x40, 0x43, 0x4e, 0x34};
static const BtVal kBtV31[] = {{"current", 13.39}};
static const BtBin kBtB31[] = {{"", false}};
static const BtEv kBtE31[] = {{"", "", 0}};
static const unsigned char kBtD32[] = {0x40, 0x44, 0x4e, 0x34};
static const BtVal kBtV32[] = {{"speed", 133.9}};
static const BtBin kBtB32[] = {{"", false}};
static const BtEv kBtE32[] = {{"", "", 0}};
static const unsigned char kBtD33[] = {0x40, 0x62, 0x40, 0x99, 0xdf, 0xff};
static const BtVal kBtV33[] = {{"speed", -2.123456}};
static const BtBin kBtB33[] = {{"", false}};
static const BtEv kBtE33[] = {{"", "", 0}};
static const unsigned char kBtD34[] = {0x40, 0x45, 0x11, 0x01};
static const BtVal kBtV34[] = {{"temperature", 27.3}};
static const BtBin kBtB34[] = {{"", false}};
static const BtEv kBtE34[] = {{"", "", 0}};
static const unsigned char kBtD35[] = {0x40, 0x46, 0x32};
static const BtVal kBtV35[] = {{"uv_index", 5.0}};
static const BtBin kBtB35[] = {{"", false}};
static const BtEv kBtE35[] = {{"", "", 0}};
static const unsigned char kBtD36[] = {0x40, 0x47, 0x87, 0x56};
static const BtVal kBtV36[] = {{"volume", 2215.1}};
static const BtBin kBtB36[] = {{"", false}};
static const BtEv kBtE36[] = {{"", "", 0}};
static const unsigned char kBtD37[] = {0x40, 0x48, 0xdc, 0x87};
static const BtVal kBtV37[] = {{"volume", 34780.0}};
static const BtBin kBtB37[] = {{"", false}};
static const BtEv kBtE37[] = {{"", "", 0}};
static const unsigned char kBtD38[] = {0x40, 0x49, 0xdc, 0x87};
static const BtVal kBtV38[] = {{"flow", 34.78}};
static const BtBin kBtB38[] = {{"", false}};
static const BtEv kBtE38[] = {{"", "", 0}};
static const unsigned char kBtD39[] = {0x40, 0x4a, 0x02, 0x0c};
static const BtVal kBtV39[] = {{"voltage", 307.4}};
static const BtBin kBtB39[] = {{"", false}};
static const BtEv kBtE39[] = {{"", "", 0}};
static const unsigned char kBtD40[] = {0x40, 0x4b, 0x13, 0x8a, 0x14};
static const BtVal kBtV40[] = {{"gas", 1346.067}};
static const BtBin kBtB40[] = {{"", false}};
static const BtEv kBtE40[] = {{"", "", 0}};
static const unsigned char kBtD41[] = {0x40, 0x4c, 0x41, 0x01, 0x8a, 0x01};
static const BtVal kBtV41[] = {{"gas", 25821.505}};
static const BtBin kBtB41[] = {{"", false}};
static const BtEv kBtE41[] = {{"", "", 0}};
static const unsigned char kBtD42[] = {0x40, 0x4d, 0x12, 0x13, 0x8a, 0x14};
static const BtVal kBtV42[] = {{"energy", 344593.17}};
static const BtBin kBtB42[] = {{"", false}};
static const BtEv kBtE42[] = {{"", "", 0}};
static const unsigned char kBtD43[] = {0x40, 0x4e, 0x87, 0x56, 0x2a, 0x01};
static const BtVal kBtV43[] = {{"volume", 19551.879}};
static const BtBin kBtB43[] = {{"", false}};
static const BtEv kBtE43[] = {{"", "", 0}};
static const unsigned char kBtD44[] = {0x40, 0x4f, 0x87, 0x56, 0x2a, 0x01};
static const BtVal kBtV44[] = {{"water", 19551.879}};
static const BtBin kBtB44[] = {{"", false}};
static const BtEv kBtE44[] = {{"", "", 0}};
static const unsigned char kBtD45[] = {0x44, 0x51, 0x87, 0x56};
static const BtVal kBtV45[] = {{"acceleration", 22.151}};
static const BtBin kBtB45[] = {{"", false}};
static const BtEv kBtE45[] = {{"", "", 0}};
static const unsigned char kBtD46[] = {0x40, 0x63, 0x00, 0x57, 0xd0, 0xff};
static const BtVal kBtV46[] = {{"acceleration", -3.123456}};
static const BtBin kBtB46[] = {{"", false}};
static const BtEv kBtE46[] = {{"", "", 0}};
static const unsigned char kBtD47[] = {0x44, 0x52, 0x87, 0x56};
static const BtVal kBtV47[] = {{"gyroscope", 22.151}};
static const BtBin kBtB47[] = {{"", false}};
static const BtEv kBtE47[] = {{"", "", 0}};
static const unsigned char kBtD48[] = {0x40, 0x55, 0x87, 0x56, 0x2a, 0x01};
static const BtVal kBtV48[] = {{"volume_storage", 19551.879}};
static const BtBin kBtB48[] = {{"", false}};
static const BtEv kBtE48[] = {{"", "", 0}};
static const unsigned char kBtD49[] = {0x40, 0x56, 0xe8, 0x03};
static const BtVal kBtV49[] = {{"conductivity", 1000.0}};
static const BtBin kBtB49[] = {{"", false}};
static const BtEv kBtE49[] = {{"", "", 0}};
static const unsigned char kBtD50[] = {0x40, 0x57, 0xea};
static const BtVal kBtV50[] = {{"temperature", -22.0}};
static const BtBin kBtB50[] = {{"", false}};
static const BtEv kBtE50[] = {{"", "", 0}};
static const unsigned char kBtD51[] = {0x40, 0x58, 0xea};
static const BtVal kBtV51[] = {{"temperature", -7.7}};
static const BtBin kBtB51[] = {{"", false}};
static const BtEv kBtE51[] = {{"", "", 0}};
static const unsigned char kBtD52[] = {0x40, 0x59, 0xea};
static const BtVal kBtV52[] = {{"count", -22.0}};
static const BtBin kBtB52[] = {{"", false}};
static const BtEv kBtE52[] = {{"", "", 0}};
static const unsigned char kBtD53[] = {0x40, 0x5a, 0xea, 0xea};
static const BtVal kBtV53[] = {{"count", -5398.0}};
static const BtBin kBtB53[] = {{"", false}};
static const BtEv kBtE53[] = {{"", "", 0}};
static const unsigned char kBtD54[] = {0x40, 0x5b, 0xea, 0x02, 0x34, 0xea};
static const BtVal kBtV54[] = {{"count", -365690134.0}};
static const BtBin kBtB54[] = {{"", false}};
static const BtEv kBtE54[] = {{"", "", 0}};
static const unsigned char kBtD55[] = {0x40, 0x5c, 0x02, 0xfb, 0xff, 0xff};
static const BtVal kBtV55[] = {{"power", -12.78}};
static const BtBin kBtB55[] = {{"", false}};
static const BtEv kBtE55[] = {{"", "", 0}};
static const unsigned char kBtD56[] = {0x40, 0x5d, 0x02, 0xea};
static const BtVal kBtV56[] = {{"current", -5.63}};
static const BtBin kBtB56[] = {{"", false}};
static const BtEv kBtE56[] = {{"", "", 0}};
static const unsigned char kBtD57[] = {0x40, 0x00, 0x52, 0x01, 0x64, 0x3a, 0x01};
static const BtVal kBtV57[] = {{"battery", 100.0}};
static const BtBin kBtB57[] = {{"", false}};
static const BtEv kBtE57[] = {{"button", "press", 0}};
static const unsigned char kBtD58[] = {0x40, 0x00, 0xa7, 0x0c, 0x78, 0x0b, 0x10, 0x00};
static const BtVal kBtV58[] = {{"voltage", 2.936}};
static const BtBin kBtB58[] = {{"power", false}};
static const BtEv kBtE58[] = {{"", "", 0}};
static const unsigned char kBtD59[] = {0x40, 0x5e, 0x3f, 0x75, 0x5f, 0x11, 0xd5};
static const BtVal kBtV59[] = {{"direction", 300.15}, {"precipitation", 5454.5}};
static const BtBin kBtB59[] = {{"", false}};
static const BtEv kBtE59[] = {{"", "", 0}};
static const unsigned char kBtD60[] = {0x40, 0x60, 0x01};
static const BtVal kBtV60[] = {{"channel", 1.0}};
static const BtBin kBtB60[] = {{"", false}};
static const BtEv kBtE60[] = {{"", "", 0}};
static const unsigned char kBtD61[] = {0x40, 0x61, 0xac, 0x0d};
static const BtVal kBtV61[] = {{"rotational_speed", 3500.0}};
static const BtBin kBtB61[] = {{"", false}};
static const BtEv kBtE61[] = {{"", "", 0}};
static const unsigned char kBtD62[] = {0x40, 0x64, 0x02};
static const BtVal kBtV62[] = {{"light_level", 2.0}};
static const BtBin kBtB62[] = {{"", false}};
static const BtEv kBtE62[] = {{"", "", 0}};
static const unsigned char kBtD63[] = {0x40, 0x65, 0x03};
static const BtVal kBtV63[] = {{"settings_revision", 3.0}};
static const BtBin kBtB63[] = {{"", false}};
static const BtEv kBtE63[] = {{"", "", 0}};
static const unsigned char kBtD64[] = {0x40, 0x66, 0x8a, 0x13};
static const BtVal kBtV64[] = {{"frequency", 50.02}};
static const BtBin kBtB64[] = {{"", false}};
static const BtEv kBtE64[] = {{"", "", 0}};
static const unsigned char kBtD65[] = {0x40, 0x67, 0x41};
static const BtVal kBtV65[] = {{"progress", 65.0}};
static const BtBin kBtB65[] = {{"", false}};
static const BtEv kBtE65[] = {{"", "", 0}};
static const unsigned char kBtD66[] = {0x40, 0x3b, 0x01, 0x03, 0x05};
static const BtVal kBtV66[] = {{"", 0}};
static const BtBin kBtB66[] = {{"", false}};
static const BtEv kBtE66[] = {{"command", "step_up", 0}};
static const unsigned char kBtD67[] = {0x40, 0x3b, 0x00, 0x02};
static const BtVal kBtV67[] = {{"", 0}};
static const BtBin kBtB67[] = {{"", false}};
static const BtEv kBtE67[] = {{"command", "toggle", 0}};
static const BtVector kBtVectors[] = {
  {"test_bthome_battery_wrong_object_id_humidity", kBtD0, 9, kBtV0, 1, kBtB0, 0, kBtE0, 0},
  {"test_bthome_temperature_humidity", kBtD1, 7, kBtV1, 2, kBtB1, 0, kBtE1, 0},
  {"test_bthome_packet_id_temperature_humidity_battery", kBtD2, 11, kBtV2, 3, kBtB2, 0, kBtE2, 0},
  {"test_bthome_pressure", kBtD3, 5, kBtV3, 1, kBtB3, 0, kBtE3, 0},
  {"test_bthome_illuminance", kBtD4, 5, kBtV4, 1, kBtB4, 0, kBtE4, 0},
  {"test_bthome_mass_kilograms", kBtD5, 4, kBtV5, 1, kBtB5, 0, kBtE5, 0},
  {"test_bthome_mass_pounds", kBtD6, 4, kBtV6, 1, kBtB6, 0, kBtE6, 0},
  {"test_bthome_dew_point", kBtD7, 4, kBtV7, 1, kBtB7, 0, kBtE7, 0},
  {"test_bthome_count", kBtD8, 3, kBtV8, 1, kBtB8, 0, kBtE8, 0},
  {"test_bthome_energy", kBtD9, 5, kBtV9, 1, kBtB9, 0, kBtE9, 0},
  {"test_bthome_power", kBtD10, 5, kBtV10, 1, kBtB10, 0, kBtE10, 0},
  {"test_bthome_voltage", kBtD11, 4, kBtV11, 1, kBtB11, 0, kBtE11, 0},
  {"test_bthome_binary_sensor", kBtD12, 3, kBtV12, 0, kBtB12, 1, kBtE12, 0},
  {"test_bthome_binary_sensor_power", kBtD13, 3, kBtV13, 0, kBtB13, 1, kBtE13, 0},
  {"test_bthome_binary_sensor_opening", kBtD14, 3, kBtV14, 0, kBtB14, 1, kBtE14, 0},
  {"test_bthome_binary_sensor_window", kBtD15, 3, kBtV15, 0, kBtB15, 1, kBtE15, 0},
  {"test_bthome_pm", kBtD16, 7, kBtV16, 2, kBtB16, 0, kBtE16, 0},
  {"test_bthome_co2", kBtD17, 4, kBtV17, 1, kBtB17, 0, kBtE17, 0},
  {"test_bthome_voc", kBtD18, 4, kBtV18, 1, kBtB18, 0, kBtE18, 0},
  {"test_bthome_moisture", kBtD19, 4, kBtV19, 1, kBtB19, 0, kBtE19, 0},
  {"test_bthome_event_button_long_press", kBtD20, 3, kBtV20, 0, kBtB20, 0, kBtE20, 1},
  {"test_bthome_event_triple_button_device", kBtD21, 7, kBtV21, 0, kBtB21, 0, kBtE21, 2},
  {"test_bthome_event_button_hold_press", kBtD22, 3, kBtV22, 0, kBtB22, 0, kBtE22, 1},
  {"test_bthome_event_button_hold_release", kBtD23, 3, kBtV23, 0, kBtB23, 0, kBtE23, 1},
  {"test_bthome_event_triple_button_device_hold_release", kBtD24, 7, kBtV24, 0, kBtB24, 0, kBtE24, 2},
  {"test_bthome_event_dimmer_rotate_left_3_steps", kBtD25, 4, kBtV25, 0, kBtB25, 0, kBtE25, 1},
  {"test_bthome_event_dimmer_rotate_right_high_steps", kBtD26, 4, kBtV26, 0, kBtB26, 0, kBtE26, 1},
  {"test_bthome_rotation", kBtD27, 4, kBtV27, 1, kBtB27, 0, kBtE27, 0},
  {"test_bthome_distance_millimeters", kBtD28, 4, kBtV28, 1, kBtB28, 0, kBtE28, 0},
  {"test_bthome_distance_meters", kBtD29, 4, kBtV29, 1, kBtB29, 0, kBtE29, 0},
  {"test_bthome_duration", kBtD30, 5, kBtV30, 1, kBtB30, 0, kBtE30, 0},
  {"test_bthome_current", kBtD31, 4, kBtV31, 1, kBtB31, 0, kBtE31, 0},
  {"test_bthome_speed", kBtD32, 4, kBtV32, 1, kBtB32, 0, kBtE32, 0},
  {"test_bthome_speed_signed", kBtD33, 6, kBtV33, 1, kBtB33, 0, kBtE33, 0},
  {"test_bthome_temperature_2", kBtD34, 4, kBtV34, 1, kBtB34, 0, kBtE34, 0},
  {"test_bthome_uv_index", kBtD35, 3, kBtV35, 1, kBtB35, 0, kBtE35, 0},
  {"test_bthome_volume_liters", kBtD36, 4, kBtV36, 1, kBtB36, 0, kBtE36, 0},
  {"test_bthome_volume_milliliters", kBtD37, 4, kBtV37, 1, kBtB37, 0, kBtE37, 0},
  {"test_bthome_volume_flow_rate", kBtD38, 4, kBtV38, 1, kBtB38, 0, kBtE38, 0},
  {"test_bthome_voltage_2", kBtD39, 4, kBtV39, 1, kBtB39, 0, kBtE39, 0},
  {"test_bthome_gas", kBtD40, 5, kBtV40, 1, kBtB40, 0, kBtE40, 0},
  {"test_bthome_gas_2", kBtD41, 6, kBtV41, 1, kBtB41, 0, kBtE41, 0},
  {"test_bthome_energy_2", kBtD42, 6, kBtV42, 1, kBtB42, 0, kBtE42, 0},
  {"test_bthome_volume_liters_2", kBtD43, 6, kBtV43, 1, kBtB43, 0, kBtE43, 0},
  {"test_bthome_volume_water", kBtD44, 6, kBtV44, 1, kBtB44, 0, kBtE44, 0},
  {"test_bthome_acceleration", kBtD45, 4, kBtV45, 1, kBtB45, 0, kBtE45, 0},
  {"test_bthome_acceleration_signed", kBtD46, 6, kBtV46, 1, kBtB46, 0, kBtE46, 0},
  {"test_bthome_gyroscope", kBtD47, 4, kBtV47, 1, kBtB47, 0, kBtE47, 0},
  {"test_bthome_volume_storage", kBtD48, 6, kBtV48, 1, kBtB48, 0, kBtE48, 0},
  {"test_bthome_conductivity", kBtD49, 4, kBtV49, 1, kBtB49, 0, kBtE49, 0},
  {"test_bthome_temperature_1_byte", kBtD50, 3, kBtV50, 1, kBtB50, 0, kBtE50, 0},
  {"test_bthome_temperature_1_byte_2", kBtD51, 3, kBtV51, 1, kBtB51, 0, kBtE51, 0},
  {"test_bthome_count_signed", kBtD52, 3, kBtV52, 1, kBtB52, 0, kBtE52, 0},
  {"test_bthome_count_signed_2_bytes", kBtD53, 4, kBtV53, 1, kBtB53, 0, kBtE53, 0},
  {"test_bthome_count_signed_4_bytes", kBtD54, 6, kBtV54, 1, kBtB54, 0, kBtE54, 0},
  {"test_bthome_power_signed", kBtD55, 6, kBtV55, 1, kBtB55, 0, kBtE55, 0},
  {"test_bthome_current_signed", kBtD56, 4, kBtV56, 1, kBtB56, 0, kBtE56, 0},
  {"test_bthome_shelly_button", kBtD57, 7, kBtV57, 1, kBtB57, 0, kBtE57, 1},
  {"test_bthome_test", kBtD58, 8, kBtV58, 1, kBtB58, 1, kBtE58, 0},
  {"test_bthome_direction_precipitation", kBtD59, 7, kBtV59, 2, kBtB59, 0, kBtE59, 0},
  {"test_bthome_channel", kBtD60, 3, kBtV60, 1, kBtB60, 0, kBtE60, 0},
  {"test_bthome_revolutions_per_minute", kBtD61, 4, kBtV61, 1, kBtB61, 0, kBtE61, 0},
  {"test_bthome_light_level", kBtD62, 3, kBtV62, 1, kBtB62, 0, kBtE62, 0},
  {"test_bthome_settings_revision", kBtD63, 3, kBtV63, 1, kBtB63, 0, kBtE63, 0},
  {"test_bthome_frequency", kBtD64, 4, kBtV64, 1, kBtB64, 0, kBtE64, 0},
  {"test_bthome_progress", kBtD65, 3, kBtV65, 1, kBtB65, 0, kBtE65, 0},
  {"test_bthome_event_command_step_up_5", kBtD66, 5, kBtV66, 0, kBtB66, 0, kBtE66, 1},
  {"test_bthome_event_command_toggle_no_args", kBtD67, 4, kBtV67, 0, kBtB67, 0, kBtE67, 1},
};
