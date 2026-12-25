// stub: the Arduino core 3.x esp32-hal-bt.h (the calls the audio module makes on the WROOM-32)
#pragma once
typedef enum { BT_MODE_DEFAULT, BT_MODE_BLE, BT_MODE_CLASSIC_BT, BT_MODE_BTDM } bt_mode;
extern "C" {
bool btMemRelease(bt_mode mode);
bool btMemReleased(bt_mode mode);
bool btClassicInUse(void);
}
