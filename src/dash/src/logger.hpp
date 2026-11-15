#pragma once

#include <cstddef>
#include <cstdint>

// Drive logs on the microSD card, for offline analysis. Lines (the same CSV
// as the console log) go through a RAM buffer to a low-priority task, so a
// slow or missing card never stalls acquisition or drawing: when the buffer
// is full, lines are dropped and counted.
//
// Files: /sdcard/logs/SSSSS-PP.CSV, one session number per power-on and a
// new part every 30 min or 32 MB. A file opens when data arrives and closes
// after 10 s without any. It is synced every 2 s and as soon as the data
// stops, so a power cut right after car-off finds it consistent.
// When free space falls under 10 % of the card, the oldest files go.
namespace logger {

enum class Card : uint8_t { kNone, kOk, kError };

void start();
// From the acquisition task only (one writer). Returns false if dropped.
bool write(const char* line, size_t length);
// The data has stopped (car going off; the cutoff may follow in seconds):
// sync the open file now rather than at the next interval.
void syncSoon();
// Prints every log file with its size and last line on the console (for
// checks without taking the card out).
void requestListing();
Card card();
uint32_t droppedLines();

}  // namespace logger
