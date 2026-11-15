#pragma once

#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "profile.generated.hpp"

// Latest sample per signal plus acquisition health. Acquisition writes,
// the UI reads copies; neither holds the lock for longer than a copy.
namespace store {

enum class Quality : uint8_t {
  kNone,            // never read
  kValid,
  kInvalid,         // reply too short for the signal's bits
  kTransportError,  // timeout, bus error, no session
  kUnsupported,     // negative reply other than "busy"/session loss
};

struct Sample {
  float value = 0;
  uint32_t raw = 0;
  uint32_t time_ms = 0;  // when the quality last changed or a value arrived
  Quality quality = Quality::kNone;
};

// What the UI should show, given the sample's age.
enum class Shown : uint8_t { kNone, kValid, kStale, kInvalid, kError, kUnsupported };
Shown shown(const Sample& sample, profile::SignalId id, uint32_t now_ms);

struct Health {
  uint32_t reads_ok = 0;
  uint32_t reads_failed = 0;
  uint32_t busy_replies = 0;
  uint32_t timeouts = 0;
  uint32_t driver_restarts = 0;
  uint32_t fast_cycle_ms = 0;   // last full pass over the fast reads
  uint32_t reads_per_second = 0;
  bool bus_ok = false;          // last transaction was not a bus error
};

void put(profile::SignalId id, const Sample& sample);
Sample get(profile::SignalId id);
void putHealth(const Health& health);
// Forgets every sample (after the demo, so made-up values never linger).
void clear();
Health health();

}  // namespace store
