#include "acquisition.hpp"

#include <cstdio>


#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "logger.hpp"
#include "profile.generated.hpp"
#include "store.hpp"
#include "xa50_diag.hpp"

namespace acquisition {
namespace {

using profile::kModuleCount;
using profile::kModules;
using profile::kReadCount;
using profile::kReads;
using profile::kSignals;

// Pacing (user, 2026-11-08 and 2026-11-15): one request in flight and no
// fixed gap; the gateway keeps up. Busy replies and timeouts back off the
// module that gave them instead.
constexpr uint32_t kBusyBackoffMs = 50;
constexpr uint32_t kFirstBackoffMs = 1000;
constexpr uint32_t kMaxBackoffMs = 8000;
// Modules answer in 4-20 ms; a short timeout keeps a silent module from
// stalling the fast reads.
constexpr uint32_t kReplyTimeoutMs = 250;
// xa50_diag reinstalls the TWAI driver after 1 s of bus errors. If errors
// still last this long, restart the ESP32.
constexpr uint32_t kRebootAfterMs = 10000;

// The car counts as on while Hybrid Control answers and its READY flag is
// not 0. Other modules can stay awake after car-off (the brake module
// answered for minutes on 2026-11-15), and Hybrid Control itself answered
// for ~6 s after READY went off; the flag ends a drive at once, so the SD
// log is synced before the power cutoff. Without a readable flag, answering
// alone counts. While the car is off only the flag is read, once a second,
// so the other modules can sleep. The flag's read is the first Hybrid
// Control read in the profile.
constexpr uint16_t kPresenceRequestId = 0x7D2;
constexpr uint32_t kCarOffAfterMs = 1500;
// While the car is off, one probe every kPresenceProbeMs for the first
// kQuickProbeForMs (a restart is noticed quickly), then every kSlowProbeMs:
// the cutoff no longer removes power at car-off (12.2 V failsafe since
// 2026-11-16), and a parked car's network should be left to sleep. A start
// is then noticed within kSlowProbeMs.
constexpr uint32_t kPresenceProbeMs = 2000;
constexpr uint32_t kQuickProbeForMs = 60000;
constexpr uint32_t kSlowProbeMs = 30000;

struct ModuleState {
  bool session_open = false;
  uint32_t next_allowed_ms = 0;
  uint8_t failures = 0;
};

Config config;
ModuleState modules[kModuleCount];
store::Health health;
volatile bool log_cycles = false;
volatile bool pause_requested = false;
volatile bool is_paused = false;
uint32_t bus_error_since_ms = 0;
int presence_module = -1;      // index of Hybrid Control, -1: car always on
uint32_t presence_seen_ms = 0;  // its last reply (any answer means awake)
bool car_on = false;
uint32_t window_start_ms = 0;
uint32_t window_reads = 0;
size_t next_slow = 0;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

bool due(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }

void markRead(size_t read, store::Quality quality, uint32_t now) {
  for (size_t s = 0; s < profile::kSignalCount; ++s) {
    if (kSignals[s].read != read) continue;
    const auto id = static_cast<profile::SignalId>(s);
    store::Sample sample = store::get(id);
    if (sample.quality != quality) {
      sample.quality = quality;
      sample.time_ms = now;
      store::put(id, sample);
    }
  }
}

void markModule(size_t module, store::Quality quality, uint32_t now) {
  for (size_t r = 0; r < kReadCount; ++r) {
    if (kReads[r].module == module) markRead(r, quality, now);
  }
}

void backOff(size_t module, uint32_t now) {
  ModuleState& state = modules[module];
  uint32_t delay = kFirstBackoffMs << (state.failures < 3 ? state.failures : 3);
  if (delay > kMaxBackoffMs) delay = kMaxBackoffMs;
  // Hybrid Control is the car-on probe: keep it quick to notice a start.
  if (static_cast<int>(module) == presence_module && delay > kPresenceProbeMs) {
    delay = kPresenceProbeMs;
  }
  if (state.failures < 255) ++state.failures;
  state.session_open = false;
  state.next_allowed_ms = now + delay;
}

void watchBus(const xa50_diag::Result& result, uint32_t now) {
  health.bus_ok = result.status != xa50_diag::Status::kBusError;
  if (health.bus_ok) {
    bus_error_since_ms = 0;
    return;
  }
  if (bus_error_since_ms == 0) {
    bus_error_since_ms = now | 1;  // 0 means "no bus error"
  } else if (now - bus_error_since_ms >= kRebootAfterMs) {
    printf("acq: bus errors for %lu ms (%lu driver restarts); restarting\n",
           static_cast<unsigned long>(now - bus_error_since_ms),
           static_cast<unsigned long>(xa50_diag::driverRestarts()));
    esp_restart();
  }
}

void count(bool ok) {
  ok ? ++health.reads_ok : ++health.reads_failed;
  ++window_reads;
}

// One read with its session handling. Returns whether a request was sent.
bool runRead(size_t read) {
  const profile::Read& item = kReads[read];
  ModuleState& state = modules[item.module];
  const profile::Module& module = kModules[item.module];
  uint32_t now = nowMs();
  if (!due(now, state.next_allowed_ms)) return false;

  if (!state.session_open) {
    const xa50_diag::Result result = xa50_diag::openSession(module.ecu, module.session);
    now = nowMs();
    watchBus(result, now);
    count(result.ok());
    if (!result.ok()) {
      if (result.status == xa50_diag::Status::kTimeout) ++health.timeouts;
      markModule(item.module, store::Quality::kTransportError, now);
      backOff(item.module, now);
      return true;
    }
    state.session_open = true;
    if (static_cast<int>(item.module) == presence_module) presence_seen_ms = now | 1;
  }

  uint8_t data[64];
  size_t length = 0;
  const xa50_diag::Result result =
      item.local ? xa50_diag::readLocalId(module.ecu, static_cast<uint8_t>(item.id), data,
                                          sizeof(data), &length)
                 : xa50_diag::readDid(module.ecu, item.id, data, sizeof(data), &length);
  now = nowMs();
  watchBus(result, now);
  count(result.ok());
  if (static_cast<int>(item.module) == presence_module &&
      (result.ok() || result.status == xa50_diag::Status::kNegative)) {
    presence_seen_ms = now | 1;
  }

  switch (result.status) {
    case xa50_diag::Status::kOk:
      state.failures = 0;
      for (size_t s = 0; s < profile::kSignalCount; ++s) {
        const profile::Signal& signal = kSignals[s];
        if (signal.read != read) continue;
        store::Sample sample;
        sample.time_ms = now;
        if (static_cast<size_t>(signal.last_bit / 8) >= length) {
          sample.quality = store::Quality::kInvalid;
        } else {
          sample.raw = xa50_diag::bits(data, length, signal.first_bit, signal.last_bit);
          sample.value = sample.raw * signal.scale + signal.offset;
          sample.quality = store::Quality::kValid;
        }
        store::put(static_cast<profile::SignalId>(s), sample);
      }
      break;
    case xa50_diag::Status::kNegative:
      if (result.code == 0x21) {  // busy: try this module again shortly
        ++health.busy_replies;
        state.next_allowed_ms = now + kBusyBackoffMs;
      } else if (result.code == 0x22 || result.code == 0x7E || result.code == 0x7F) {
        state.session_open = false;  // session lost: reopen before the next read
      } else {
        markRead(read, store::Quality::kUnsupported, now);
      }
      break;
    case xa50_diag::Status::kBadReply:
      markRead(read, store::Quality::kInvalid, now);
      break;
    case xa50_diag::Status::kTimeout:
      ++health.timeouts;
      markModule(item.module, store::Quality::kTransportError, now);
      backOff(item.module, now);
      break;
    case xa50_diag::Status::kBusError:
      markModule(item.module, store::Quality::kTransportError, now);
      state.session_open = false;
      break;
  }
  return true;
}

void printHeader() {
  printf("H,ms,cycle_ms");
  for (size_t s = 0; s < profile::kSignalCount; ++s) printf(",%s", kSignals[s].id);
  printf("\n");
}

// One cycle as a CSV line: D,<ms>,<cycle ms>,<values>, empty where a value
// is not current. Returns the length.
size_t formatCycle(uint32_t now, char* out, size_t size) {
  int used = std::snprintf(out, size, "D,%lu,%lu", static_cast<unsigned long>(now),
                           static_cast<unsigned long>(health.fast_cycle_ms));
  for (size_t s = 0; s < profile::kSignalCount && used < static_cast<int>(size); ++s) {
    const auto id = static_cast<profile::SignalId>(s);
    const store::Sample sample = store::get(id);
    if (store::shown(sample, id, now) == store::Shown::kValid) {
      used += std::snprintf(out + used, size - used, ",%.4g", sample.value);
    } else {
      used += std::snprintf(out + used, size - used, ",");
    }
  }
  if (used < static_cast<int>(size) - 1) {
    out[used++] = '\n';
    out[used] = 0;
  }
  return used < static_cast<int>(size) ? static_cast<size_t>(used) : size - 1;
}

void task(void*) {
  xa50_diag::Config diag = {};
  diag.tx_gpio = config.tx_gpio;
  diag.rx_gpio = config.rx_gpio;
  diag.reply_timeout_ms = kReplyTimeoutMs;
  const esp_err_t begun = xa50_diag::begin(diag);
  printf("acq: TWAI 500 kbit/s TX GPIO%d RX GPIO%d: %s; profile %s, %u signals\n",
         config.tx_gpio, config.rx_gpio, esp_err_to_name(begun), profile::kSourceCommit,
         static_cast<unsigned>(profile::kSignalCount));
  for (size_t m = 0; m < kModuleCount; ++m) {
    if (kModules[m].ecu.request_id == kPresenceRequestId && !kModules[m].ecu.behind_gateway) {
      presence_module = static_cast<int>(m);
    }
  }
  if (presence_module < 0) printf("acq: no Hybrid Control in the profile; car taken as on\n");
  for (size_t r = 0; r < kReadCount; ++r) {
    if (static_cast<int>(kReads[r].module) != presence_module) continue;
    if (kSignals[profile::kHybridReady].read != r) {
      printf("acq: the READY flag is not Hybrid Control's first read; the car-off probe "
             "will not see READY return\n");
    }
    break;
  }
  bool header_printed = false;
  uint32_t next_probe_ms = 0;
  uint32_t off_since_ms = nowMs();  // the car counts as off from boot
  bool ready_readable = false;
  uint32_t seconds = 0;
  bool logged_data = false;
  window_start_ms = nowMs();

  while (true) {
    if (pause_requested) {
      if (!is_paused) {
        for (ModuleState& state : modules) state = ModuleState();
        is_paused = true;
      }
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    is_paused = false;
    const uint32_t cycle_start = nowMs();
    bool sent = false;
    if (car_on) {
      for (size_t r = 0; r < kReadCount; ++r) {
        if (kReads[r].group == profile::Group::kFast) sent |= runRead(r);
      }
      // One slow read per cycle, in turn.
      for (size_t tries = 0; tries < kReadCount; ++tries) {
        next_slow = (next_slow + 1) % kReadCount;
        if (kReads[next_slow].group == profile::Group::kSlow) {
          sent |= runRead(next_slow);
          break;
        }
      }
    } else {
      // Car off: only Hybrid Control's first read (the READY flag), on the
      // probe schedule above, answered or not.
      if (static_cast<int32_t>(cycle_start - next_probe_ms) >= 0) {
        for (size_t r = 0; r < kReadCount; ++r) {
          if (static_cast<int>(kReads[r].module) == presence_module) {
            sent |= runRead(r);
            break;
          }
        }
        next_probe_ms = cycle_start + (cycle_start - off_since_ms < kQuickProbeForMs
                                           ? kPresenceProbeMs
                                           : kSlowProbeMs);
      }
    }

    const uint32_t now = nowMs();
    const bool was_on = car_on;
    const bool answering = presence_seen_ms != 0 && now - presence_seen_ms < kCarOffAfterMs;
    // Once the READY flag has been read, only a fresh READY = 1 counts as on:
    // after READY off Hybrid Control still answers for a while, but not
    // always with the flag (seen 2026-11-15: a stale flag and a reply turned
    // the car back on for one cycle). Answering alone counts only if the flag
    // was never readable.
    const store::Sample ready = store::get(profile::kHybridReady);
    const bool ready_fresh = ready.quality == store::Quality::kValid &&
                             now - ready.time_ms < kCarOffAfterMs;
    if (ready_fresh) ready_readable = true;
    car_on = presence_module < 0 ||
             (answering && (ready_readable ? ready_fresh && ready.value >= 1 : true));
    if (car_on != was_on) {
      printf("acq: car %s\n", car_on ? "on" : "off");
      if (!car_on) {
        // Other modules' sessions lapse while they are not asked.
        for (ModuleState& state : modules) state.session_open = false;
        off_since_ms = now;
        next_probe_ms = now + kPresenceProbeMs;
      }
    }
    health.fast_cycle_ms = now - cycle_start;
    health.driver_restarts = xa50_diag::driverRestarts();
    if (now - window_start_ms >= 1000) {
      health.reads_per_second = window_reads * 1000 / (now - window_start_ms);
      window_reads = 0;
      window_start_ms = now;
      if (++seconds % 5 == 0) {
        char line[200];
        const logger::Card card = logger::card();
        const int n = std::snprintf(
            line, sizeof(line),
            "S,%lu,reads_s=%lu,cycle_ms=%lu,ok=%lu,failed=%lu,timeouts=%lu,busy=%lu,"
            "restarts=%lu,bus=%s,car=%s,sd=%s,sd_dropped=%lu\n",
            static_cast<unsigned long>(now), static_cast<unsigned long>(health.reads_per_second),
            static_cast<unsigned long>(health.fast_cycle_ms),
            static_cast<unsigned long>(health.reads_ok),
            static_cast<unsigned long>(health.reads_failed),
            static_cast<unsigned long>(health.timeouts),
            static_cast<unsigned long>(health.busy_replies),
            static_cast<unsigned long>(health.driver_restarts), health.bus_ok ? "ok" : "error",
            car_on ? "on" : "off", card == logger::Card::kOk ? "ok" : (card == logger::Card::kNone ? "none" : "error"),
            static_cast<unsigned long>(logger::droppedLines()));
        if (n > 0 && n < static_cast<int>(sizeof(line))) {
          std::fwrite(line, 1, n, stdout);
          if (logged_data) logger::write(line, n);
        }
      }
    }
    store::putHealth(health);

    // The SD log takes cycles while the car is on, and is synced the moment
    // it goes off (the power cutoff follows in seconds); the console takes
    // every cycle while its log is on.
    static char line[1024];
    const size_t length = formatCycle(now, line, sizeof(line));
    if (car_on) {
      logger::write(line, length);
    } else if (logged_data) {
      // End marker, then sync: a file that holds it was synced before the
      // power went (tools/check-logs.py reports it).
      char end[40];
      const int n = std::snprintf(end, sizeof(end), "E,%lu,car off\n",
                                  static_cast<unsigned long>(now));
      if (n > 0) logger::write(end, static_cast<size_t>(n));
      logger::syncSoon();
    }
    logged_data = car_on;
    if (log_cycles) {
      if (!header_printed) printHeader();
      header_printed = true;
      std::fwrite(line, 1, length, stdout);
    } else {
      header_printed = false;
    }
    // Nothing to send (every module backing off): do not spin.
    vTaskDelay(pdMS_TO_TICKS(sent ? 1 : 20));
  }
}

}  // namespace

void start(const Config& start_config) {
  config = start_config;
  log_cycles = config.log_cycles;
  // Core 1 (the UI runs in app_main on core 0); TWAI interrupts follow the
  // core that installs the driver, which is this task.
  xTaskCreatePinnedToCore(task, "acquisition", 6144, nullptr, 5, nullptr, 1);
}

void setPaused(bool paused) {
  pause_requested = paused;
  // Wait for the task to finish its cycle, so no sample lands after this.
  while (paused && !is_paused) vTaskDelay(pdMS_TO_TICKS(5));
}
bool paused() { return pause_requested; }

void setLogging(bool on) { log_cycles = on; }
bool logging() { return log_cycles; }

}  // namespace acquisition
