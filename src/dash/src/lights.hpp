#pragma once

#include <cstdint>

#include "view.hpp"

// The display backlight and the board's RGB LED (status indicator), both
// dimmed with the meter rheostat.
namespace lights {

void begin();

// rheostat: the knob, 0..1 (invalid keeps the last level). link and demo
// choose the LED colour. Call every frame; changes fade in over ~250 ms.
void update(uint32_t now_ms, const view::Number& rheostat, view::Link link, bool demo);

// Perceived lightness 0..1 to light output 0..1 (CIE 1976 L*), with a
// floor: 0 is the dimmest readable level, never off.
float output(float lightness);

}  // namespace lights
