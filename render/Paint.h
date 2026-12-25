#pragma once
#include <string>

namespace tabcad {

// What a body is made of, only for its look. As text: a material and, when it has another colour
// than usual, that colour, for example "steel" or "plastic c0392b".
enum class Material { None, Plastic, Glossy, Rubber, Aluminium, Steel, Brass, Copper, Gold, Glass, Wood, Count };
struct Paint {
    Material material = Material::None;
    float color[3] = {0.86f, 0.87f, 0.88f}; // sRGB
};
inline bool operator==(const Paint& a, const Paint& b) { return a.material == b.material && a.color[0] == b.color[0] && a.color[1] == b.color[1] && a.color[2] == b.color[2]; }

struct Substance { const char* name; unsigned color; float metal, rough; };
const Substance& substance(Material material);
bool readPaint(const std::string& text, Paint& out); // false when it is no paint

// The studio of the Render mode
enum class Backdrop { Studio, White, Dark, Sky, Warm, None, Count };
struct StudioLook {
    bool on = false;
    Backdrop backdrop = Backdrop::Studio;
    float light = 0, bright = 1; // degrees around the part, and how strong
    bool floor = true;           // it catches the shadow
};
inline bool operator==(const StudioLook& a, const StudioLook& b) { return a.on == b.on && a.backdrop == b.backdrop && a.light == b.light && a.bright == b.bright && a.floor == b.floor; }

} // namespace tabcad
