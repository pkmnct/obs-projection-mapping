#pragma once

#include "core/layout.hpp"

#include <cstdint>

namespace pm::render {

// Load and release GPU resources. Both enter the graphics context themselves.
bool init();
void shutdown();

// Draws one output into the current render target. Graphics thread only.
void drawOutput(const OutputRender &output, uint32_t cx, uint32_t cy);

} // namespace pm::render
