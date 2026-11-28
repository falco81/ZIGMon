// ZIGMon ESP32 Gateway - remote configuration's fields (PROTOCOL.md 10.3, 10.4.12-13): the
// core sections' field tables, the type checks every field goes through before a section's own
// validate-and-apply function (core_settings.h, a module's settingsSet()), and the mapping of
// that function's error text back to a field. Portable and unit-tested; api_config.cpp turns
// it into JSON.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace cfg {

enum class Type : uint8_t { Text, Number, Bool, Select, Ip, Secret, List };
const char* typeName(Type t);   // "text", "number", ... as the contract spells them
// A module schema's FIELD type (README.md): text/slug -> Text, password/secret -> Secret,
// number, bool, select, ip, list. False for anything else (the field is left out).
bool fromModuleType(const char* t, Type* out);

struct Option {
  const char* value;
  const char* label;
};

struct Field {
  const char* key;
  const char* label;
  Type type;
  const Option* options;   // Select: nullptr-terminated (value nullptr); nullptr = given at run time
  int32_t min, max;        // Number: the range (when hasRange)
  bool hasRange;
  uint16_t maxLen;         // Text, Secret, each List item: bytes (0 = no limit beyond the type's)
  uint8_t maxItems;        // List
  const char* unit;        // Number, or nullptr
  const char* help;        // or nullptr
};

// A JSON value as the checks see it (filled by the JSON layer).
struct Value {
  enum Kind : uint8_t { Null, Bool, Int, Float, Str, Array, Other } kind;
  bool b;
  int64_t i;
  double f;
  const char* s;           // Str
  size_t n;                // Array: items; Str: bytes
  bool allStrings;         // Array: every item a string ...
  size_t longest;          // ... and the longest one's bytes
};

// nullptr when v fits f (with `opts` / `nOpts` for a Select whose options come at run time),
// else why, into why[cap] (user-facing, e.g. "5 to 1440", "an IPv4 address").
bool check(const Field& f, const Value& v, const char* const* opts, size_t nOpts, char* why, size_t cap);

// The core sections, in the order GET /config lists them: "wifi", "net", "time", "system".
struct Section {
  const char* id;
  const char* title;
  const Field* fields;
  size_t count;
};
const Section* coreSections(size_t* n);
const Section* coreSection(const char* id);
const Field* findField(const Section& s, const char* key);

// Which field a section function's error is about ("NTP interval: 5 to 1440 minutes" ->
// "ntp_interval"), from the start of the text: the core sections' wording first, then any of
// `keys` (a module's: "brightness: 1 to 255" -> "brightness"); nullptr when it names none.
const char* errorKey(const char* sectionId, const char* err, const char* const* keys, size_t nKeys);

// "..ab": the last two characters of a secret long enough to show them (6+), else "".
void secretHint(const char* secret, char out[5]);
// The same from a masked value as settingsGet() returns it ("set (..ab)", "set", "not set").
void hintFromMask(const char* masked, bool* set, char out[5]);

}  // namespace cfg
}  // namespace gw
