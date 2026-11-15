#include "logger.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "profile.generated.hpp"
#include "sdmmc_cmd.h"
#include "xa50_board.hpp"

namespace logger {
namespace {

constexpr char kMount[] = "/sdcard";
constexpr char kDir[] = "/sdcard/logs";
constexpr size_t kBufferBytes = 16 * 1024;  // ~7 s of lines at ~10 cycles/s
constexpr size_t kChunk = 2048;
constexpr uint32_t kSyncMs = 2000;           // at most this much is lost at a power cut
constexpr uint32_t kIdleCloseMs = 10000;     // no data this long: close the file
constexpr uint32_t kPartMs = 30 * 60 * 1000;
constexpr long kPartBytes = 32L * 1024 * 1024;
constexpr uint32_t kMountRetryMs = 10000;
constexpr uint64_t kMinFreePercent = 10;
constexpr int kSdMhz = 20;

StreamBufferHandle_t buffer = nullptr;
volatile Card card_state = Card::kNone;
std::atomic<uint32_t> dropped{0};
std::atomic<bool> sync_requested{false};
std::atomic<bool> listing_requested{false};
sdmmc_card_t* card_handle = nullptr;
bool bus_ready = false;

FILE* file = nullptr;
unsigned session = 0;
unsigned part = 0;
long part_bytes = 0;
uint32_t part_started_ms = 0;
uint32_t last_data_ms = 0;
uint32_t last_sync_ms = 0;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

bool parseName(const char* name, unsigned* s, unsigned* p) {
  char ext[4] = {};
  return std::strlen(name) == 12 && std::sscanf(name, "%5u-%2u.%3s", s, p, ext) == 3 &&
         strcasecmp(ext, "CSV") == 0;
}

bool mount() {
  if (!bus_ready) {
    spi_bus_config_t bus = {};
    bus.mosi_io_num = xa50_board::kSdMosi;
    bus.miso_io_num = xa50_board::kSdMiso;
    bus.sclk_io_num = xa50_board::kSdSclk;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4096;
    const esp_err_t result = spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO);
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
      printf("log: SPI bus: %s\n", esp_err_to_name(result));
      return false;
    }
    bus_ready = true;
  }
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI3_HOST;
  host.max_freq_khz = kSdMhz * 1000;
  sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot.gpio_cs = static_cast<gpio_num_t>(xa50_board::kSdCs);
  slot.host_id = SPI3_HOST;
  esp_vfs_fat_mount_config_t config = {};
  config.format_if_mount_failed = false;  // never erase a card
  config.max_files = 2;
  config.allocation_unit_size = 16 * 1024;
  const esp_err_t result = esp_vfs_fat_sdspi_mount(kMount, &host, &slot, &config, &card_handle);
  if (result != ESP_OK) {
    card_handle = nullptr;
    return false;
  }
  mkdir(kDir, 0775);
  // The next session number follows the highest one on the card.
  session = 0;
  if (DIR* dir = opendir(kDir)) {
    while (dirent* entry = readdir(dir)) {
      unsigned s = 0, p = 0;
      if (parseName(entry->d_name, &s, &p) && s >= session) session = s + 1;
    }
    closedir(dir);
  }
  session %= 100000;
  part = 0;
  uint64_t total = 0, free = 0;
  esp_vfs_fat_info(kMount, &total, &free);
  printf("log: card mounted, %llu MB free of %llu MB; session %05u\n",
         static_cast<unsigned long long>(free >> 20), static_cast<unsigned long long>(total >> 20),
         session);
  return true;
}

void unmount() {
  if (file) fclose(file);
  file = nullptr;
  if (card_handle) esp_vfs_fat_sdcard_unmount(kMount, card_handle);
  card_handle = nullptr;
}

// Deletes the oldest log files until at least kMinFreePercent is free.
void makeRoom() {
  for (int guard = 0; guard < 1000; ++guard) {
    uint64_t total = 0, free = 0;
    if (esp_vfs_fat_info(kMount, &total, &free) != ESP_OK || total == 0) return;
    if (free * 100 >= total * kMinFreePercent) return;
    unsigned best_s = UINT32_MAX, best_p = UINT32_MAX;
    char best[16] = "";
    if (DIR* dir = opendir(kDir)) {
      while (dirent* entry = readdir(dir)) {
        unsigned s = 0, p = 0;
        if (!parseName(entry->d_name, &s, &p)) continue;
        if (s == session && p == part) continue;  // the open file
        if (s < best_s || (s == best_s && p < best_p)) {
          best_s = s;
          best_p = p;
          // parseName accepted it, so it is exactly 12 characters.
          std::memcpy(best, entry->d_name, 13);
        }
      }
      closedir(dir);
    }
    if (!best[0]) return;  // nothing of ours left to delete
    char path[48];
    std::snprintf(path, sizeof(path), "%s/%s", kDir, best);
    printf("log: card nearly full, deleting %s\n", best);
    unlink(path);
  }
}

bool openPart(uint32_t now) {
  makeRoom();
  char path[48];
  std::snprintf(path, sizeof(path), "%s/%05u-%02u.CSV", kDir, session, part);
  file = std::fopen(path, "w");
  if (!file) return false;
  part_bytes = 0;
  part_started_ms = now;
  last_sync_ms = now;
  part_bytes += std::fprintf(file, "# xa50-dash log; schema 1; profile %s; session %05u part %02u; "
                             "opened at %lu ms after boot\n",
                             profile::kSourceCommit, session, part, static_cast<unsigned long>(now));
  part_bytes += std::fprintf(file, "H,ms,cycle_ms");
  for (size_t s = 0; s < profile::kSignalCount; ++s) {
    part_bytes += std::fprintf(file, ",%s", profile::kSignals[s].id);
  }
  part_bytes += std::fprintf(file, "\n");
  printf("log: writing %s\n", path);
  return true;
}

void closePart() {
  if (!file) return;
  fflush(file);
  fsync(fileno(file));
  fclose(file);
  file = nullptr;
  part = (part + 1) % 100;
}

void printListing() {
  if (file) fflush(file);
  DIR* dir = opendir(kDir);
  if (!dir) {
    printf("log: no logs folder\n");
    return;
  }
  printf("log: files in %s (name, bytes, last line)\n", kDir);
  int count = 0;
  while (dirent* entry = readdir(dir)) {
    unsigned s = 0, p = 0;
    if (!parseName(entry->d_name, &s, &p)) continue;
    char path[48];
    std::snprintf(path, sizeof(path), "%s/%.12s", kDir, entry->d_name);
    struct stat info = {};
    stat(path, &info);
    char tail[160] = "";
    if (FILE* f = std::fopen(path, "r")) {
      const long size = static_cast<long>(info.st_size);
      std::fseek(f, size > 159 ? size - 159 : 0, SEEK_SET);
      const size_t got = std::fread(tail, 1, sizeof(tail) - 1, f);
      tail[got] = 0;
      std::fclose(f);
    }
    // The last complete line, and whether the file ends mid-line.
    size_t len = std::strlen(tail);
    const bool complete = len > 0 && tail[len - 1] == '\n';
    if (complete) tail[--len] = 0;
    const char* last = std::strrchr(tail, '\n');
    last = last ? last + 1 : tail;
    printf("log:   %.12s %8ld  %s%.60s\n", entry->d_name, static_cast<long>(info.st_size),
           complete ? "" : "(partial) ", last);
    ++count;
  }
  closedir(dir);
  printf("log: %d files\n", count);
}

bool append(const char* data, size_t length) {
  if (length == 0) return true;
  if (std::fwrite(data, 1, length, file) != length) return false;
  part_bytes += static_cast<long>(length);
  return true;
}

void fail(uint32_t now, uint32_t* next_mount_ms, const char* what) {
  printf("log: %s; card unmounted, retrying\n", what);
  unmount();
  card_state = Card::kError;
  *next_mount_ms = now + kMountRetryMs;
}

void task(void*) {
  static char chunk[kChunk];
  uint32_t next_mount_ms = 0;
  bool first_try = true;
  while (true) {
    const size_t got = xStreamBufferReceive(buffer, chunk, sizeof(chunk), pdMS_TO_TICKS(50));
    const uint32_t now = nowMs();

    if (card_state != Card::kOk) {
      if (static_cast<int32_t>(now - next_mount_ms) >= 0) {
        const Card was = card_state;
        card_state = mount() ? Card::kOk : Card::kNone;
        if (card_state == Card::kNone && (first_try || was != Card::kNone)) {
          printf("log: no card (retrying every %lu s)\n",
                 static_cast<unsigned long>(kMountRetryMs / 1000));
        }
        first_try = false;
        next_mount_ms = now + kMountRetryMs;
      }
      if (card_state != Card::kOk) continue;  // lines are discarded without a card
    }

    if (listing_requested.exchange(false)) printListing();

    if (got > 0) {
      last_data_ms = now;
      // A chunk can end mid-line; a new part starts after a line end.
      size_t head = 0;
      if (file && (part_bytes >= kPartBytes || now - part_started_ms >= kPartMs)) {
        const void* nl = memrchr(chunk, '\n', got);
        if (nl) {
          head = static_cast<size_t>(static_cast<const char*>(nl) - chunk) + 1;
          if (!append(chunk, head)) {
            fail(now, &next_mount_ms, "write failed");
            continue;
          }
          closePart();
        }
      }
      if (!file && !openPart(now)) {
        fail(now, &next_mount_ms, "cannot create a file");
        continue;
      }
      if (!append(chunk + head, got - head)) {
        fail(now, &next_mount_ms, "write failed");
        continue;
      }
    }
    // A requested sync waits until the buffer is drained, so it covers every
    // line written before the data stopped.
    const bool requested = sync_requested.load() && xStreamBufferIsEmpty(buffer);
    if (requested) {
      sync_requested = false;
      if (file) printf("log: data stopped, file synced\n");
    }
    if (file && (requested || now - last_sync_ms >= kSyncMs)) {
      fflush(file);
      fsync(fileno(file));
      last_sync_ms = now;
    }
    if (file && now - last_data_ms >= kIdleCloseMs) {
      printf("log: no data for %lu s, file closed\n", static_cast<unsigned long>(kIdleCloseMs / 1000));
      closePart();
    }
  }
}

}  // namespace

void start() {
  // Without a card, every mount retry would print driver errors; the card
  // state is in the S line instead, and changes are printed once.
  esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_NONE);
  esp_log_level_set("sdmmc_common", ESP_LOG_NONE);
  esp_log_level_set("sdmmc_sd", ESP_LOG_NONE);
  esp_log_level_set("sdspi_host", ESP_LOG_NONE);
  buffer = xStreamBufferCreate(kBufferBytes, 1);
  // Low priority on core 0 beside the UI; acquisition runs on core 1.
  xTaskCreatePinnedToCore(task, "logger", 4096, nullptr, 2, nullptr, 0);
}

bool write(const char* line, size_t length) {
  if (!buffer || card_state != Card::kOk) return false;
  if (xStreamBufferSpacesAvailable(buffer) < length ||
      xStreamBufferSend(buffer, line, length, 0) != length) {
    ++dropped;
    return false;
  }
  return true;
}

void syncSoon() { sync_requested = true; }
void requestListing() { listing_requested = true; }

Card card() { return card_state; }
uint32_t droppedLines() { return dropped; }

}  // namespace logger
