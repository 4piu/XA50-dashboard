#include "store.hpp"

namespace store {
namespace {

portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
Sample samples[profile::kSignalCount];
Health current_health;

}  // namespace

Shown shown(const Sample& sample, profile::SignalId id, uint32_t now_ms) {
  switch (sample.quality) {
    case Quality::kNone:
      return Shown::kNone;
    case Quality::kInvalid:
      return Shown::kInvalid;
    case Quality::kTransportError:
      return Shown::kError;
    case Quality::kUnsupported:
      return Shown::kUnsupported;
    case Quality::kValid:
      break;
  }
  return now_ms - sample.time_ms > profile::kSignals[id].stale_ms
             ? Shown::kStale
             : Shown::kValid;
}

void put(profile::SignalId id, const Sample& sample) {
  portENTER_CRITICAL(&lock);
  samples[id] = sample;
  portEXIT_CRITICAL(&lock);
}

Sample get(profile::SignalId id) {
  portENTER_CRITICAL(&lock);
  const Sample sample = samples[id];
  portEXIT_CRITICAL(&lock);
  return sample;
}

void clear() {
  portENTER_CRITICAL(&lock);
  for (Sample& sample : samples) sample = Sample();
  portEXIT_CRITICAL(&lock);
}

void putHealth(const Health& health) {
  portENTER_CRITICAL(&lock);
  current_health = health;
  portEXIT_CRITICAL(&lock);
}

Health health() {
  portENTER_CRITICAL(&lock);
  const Health health = current_health;
  portEXIT_CRITICAL(&lock);
  return health;
}

}  // namespace store
