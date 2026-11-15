#pragma once

#include <cstdint>

// Reads the profile's signals and publishes them to the store. Runs in its
// own task, which owns the TWAI controller; nothing else may use the bus.
namespace acquisition {

struct Config {
  int tx_gpio;
  int rx_gpio;
  bool log_cycles;  // one CSV line per fast cycle on the console
};

void start(const Config& config);

// Turns the per-cycle CSV log on or off (from the console).
void setLogging(bool on);
bool logging();

}  // namespace acquisition
