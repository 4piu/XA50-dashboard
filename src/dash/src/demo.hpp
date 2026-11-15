#pragma once

#include <cstddef>
#include <cstdint>

// Bench data: writes made-up samples into the store, as acquisition would,
// so the screen can be checked without the car. Acquisition is paused while
// a demo runs. Values are placeholders, not recordings.
namespace demo {

size_t count();
const char* name(size_t index);
void apply(size_t index, uint32_t now_ms);

}  // namespace demo
