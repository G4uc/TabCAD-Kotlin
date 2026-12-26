#pragma once
#include "Sketch.h"
#include <cstdint>

namespace tabcad {

// Pictures made of pixels as outlines that can be drawn: what is dark in them, light, or not transparent.
// Places are in pixels from the upper left corner, y goes down.
struct TraceOptions {
    enum Shape { Dark, Light, Solid } shape = Dark;
    double level = -1;  // how much ink a pixel needs, 0 .. 255; less than 0 finds the best one
    double smooth = 1.5; // how far the outline may be from the picture, in pixels
    double speck = 30;  // smaller ones are left out, in square pixels
    double left = 0, top = 0, right = 1e9, bottom = 1e9; // only what is inside
    struct Stroke { bool erase = false; double radius = 1; std::vector<Dot> at; }; // drawn over the picture by hand
    std::vector<Stroke> strokes;
};
struct Traced {
    std::vector<FreePath> outlines;
    double level = 0;   // that was used
    size_t curves = 0;
    bool full = false;  // there were too many, so the smallest outlines are missing
    std::string svg() const; // the shapes, to stand inside a <svg>
};
// `rgba`: four bytes for each pixel, not multiplied with the last one
Traced trace(const std::uint8_t* rgba, int width, int height, const TraceOptions& options);
bool transparent(const std::uint8_t* rgba, int width, int height); // enough of it to be the background

} // namespace tabcad
