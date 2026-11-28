// stub: IRremoteESP8266 2.8.x src/IRutils.h, the parts the ir module uses.
#pragma once
#include "IRremoteESP8266.h"
#include "IRrecv.h"

String typeToString(const decode_type_t protocol, const bool isRepeat = false);
decode_type_t strToDecodeType(const char *str);
bool hasACState(const decode_type_t protocol);
uint16_t getCorrectedRawLength(const decode_results * const results);
String uint64ToString(uint64_t input, uint8_t base = 10);
