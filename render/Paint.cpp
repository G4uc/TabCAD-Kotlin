#include "Paint.h"
#include <cstdlib>

namespace tabcad {

const Substance& substance(Material material) {
    static const Substance all[] = {
        {"", 0xDBDEE0, 0, 0.45f}, {"plastic", 0xDBDEE0, 0, 0.45f}, {"glossy", 0xDBDEE0, 0, 0.12f}, {"rubber", 0x2E3033, 0, 0.85f}, {"aluminium", 0xE6E8EA, 1, 0.38f},
        {"steel", 0xC3C6CA, 1, 0.22f}, {"brass", 0xE6C878, 1, 0.22f}, {"copper", 0xEFA585, 1, 0.24f}, {"gold", 0xFFCF70, 1, 0.14f}, {"glass", 0xDCEBEE, 0, 0.04f}, {"wood", 0xC79A63, 0, 0.55f}};
    const int i = int(material);
    return all[i > 0 && i < int(Material::Count) ? i : 0];
}

bool readPaint(const std::string& text, Paint& out) {
    const size_t space = text.find(' ');
    const std::string name = text.substr(0, space);
    for (int i = 1; i < int(Material::Count); ++i) {
        const Substance& s = substance(Material(i));
        if (name != s.name) continue;
        unsigned color = s.color;
        if (space != std::string::npos) {
            const std::string hex = text.substr(space + 1);
            if (hex.size() != 6 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
            color = unsigned(std::strtoul(hex.c_str(), nullptr, 16));
        }
        out.material = Material(i);
        for (int k = 0; k < 3; ++k) out.color[k] = float(color >> (16 - 8 * k) & 255) / 255.f;
        return true;
    }
    return false;
}

} // namespace tabcad
