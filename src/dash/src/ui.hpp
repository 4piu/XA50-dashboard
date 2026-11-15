#pragma once

#include <LovyanGFX.hpp>

#include "view.hpp"

// Draws the dashboard (the preview's 480x320 layout) from a view model.
// Each widget remembers what it last drew, quantised to pixels and text,
// and redraws only when that changes; widgets that change draw into their
// own sprite first, so nothing flickers.
namespace ui {

bool begin(lgfx::LGFX_Device* display);  // false if a sprite did not fit
void render(const view::Model& model);
// Frames that drew something, and the time spent drawing, since last asked.
void takeStats(uint32_t* frames, uint32_t* busy_us);

}  // namespace ui
