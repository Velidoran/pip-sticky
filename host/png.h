#pragma once

#include <string>

#include "pip/gfx/canvas.h"

// Writes a canvas as an 8-bit grayscale PNG (Black, Dark, Light, White map to
// 0, 85, 170, 255). With as_mono, Dark and Light are thresholded the way a
// mono refresh shows them. Returns false on I/O failure.
bool write_canvas_png(const std::string &path, const pip::gfx::Canvas &canvas, bool as_mono = false);
