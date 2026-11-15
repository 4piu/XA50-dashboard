#pragma once

#include <cstdint>

#include "xa50_diag.hpp"

// Types for profile.generated.hpp (tools/gen-profile.py).
namespace profile {

// Fast reads run every cycle; one slow read is added per cycle in turn.
enum class Group : uint8_t { kFast, kSlow };

struct Module {
  const char* name;
  xa50_diag::Ecu ecu;
  xa50_diag::Session session;
};

struct Read {
  uint8_t module;  // index into kModules
  bool local;      // 21 LL instead of 22 DID
  uint16_t id;
  Group group;
};

// value = raw * scale + offset, raw being bits first..last of the reply.
struct Signal {
  const char* id;
  uint8_t read;  // index into kReads
  uint16_t first_bit;
  uint16_t last_bit;
  float scale;
  float offset;
  const char* unit;
  const char* values;  // "0 = Port; 1 = Direct" style names, or ""
  bool verified;
  uint32_t stale_ms;  // shown as stale when older than this
};

}  // namespace profile
