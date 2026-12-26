#include "Picture.h"
#include <cstdlib>
#include <cstring>
#include <zlib.h>

namespace tabcad {
namespace {
// What is left of a pixel when its neighbours are known, the way of PNG: the nearest of left, above and both less the corner
std::uint8_t guess(const std::uint8_t* row, const std::uint8_t* above, size_t i) {
    const int a = i >= 4 ? row[i - 4] : 0, b = above ? above[i] : 0, c = above && i >= 4 ? above[i - 4] : 0;
    const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return std::uint8_t(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}
bool fits(int w, int h) { return w > 0 && h > 0 && w <= Picture::kMost && h <= Picture::kMost; }
} // namespace

std::shared_ptr<const Picture> Picture::make(int width, int height, std::vector<std::uint8_t> rgba) {
    if (!fits(width, height) || rgba.size() != size_t(width) * size_t(height) * 4) return nullptr;
    auto p = std::make_shared<Picture>();
    p->width = width;
    p->height = height;
    const size_t line = size_t(width) * 4;
    std::vector<std::uint8_t> left(rgba.size());
    for (size_t y = 0; y < size_t(height); ++y) {
        const std::uint8_t *row = &rgba[y * line], *above = y ? row - line : nullptr;
        for (size_t i = 0; i < line; ++i) left[y * line + i] = std::uint8_t(row[i] - guess(row, above, i));
    }
    uLongf size = compressBound(uLong(left.size()));
    p->bytes.resize(8 + size);
    const std::int32_t head[2] = {width, height};
    std::memcpy(&p->bytes[0], head, 8);
    if (compress2(reinterpret_cast<Bytef*>(&p->bytes[8]), &size, left.data(), uLong(left.size()), 6) != Z_OK) return nullptr;
    p->bytes.resize(8 + size);
    p->bytes.shrink_to_fit();
    p->rgba = std::move(rgba);
    return p;
}
std::shared_ptr<const Picture> Picture::read(const std::string& bytes) {
    std::int32_t head[2];
    if (bytes.size() <= 8) return nullptr;
    std::memcpy(head, bytes.data(), 8);
    if (!fits(head[0], head[1])) return nullptr;
    auto p = std::make_shared<Picture>();
    p->width = head[0];
    p->height = head[1];
    const size_t line = size_t(head[0]) * 4;
    p->rgba.resize(line * size_t(head[1]));
    uLongf got = uLongf(p->rgba.size());
    if (uncompress(p->rgba.data(), &got, reinterpret_cast<const Bytef*>(bytes.data()) + 8, uLong(bytes.size() - 8)) != Z_OK || got != p->rgba.size()) return nullptr;
    for (size_t y = 0; y < size_t(head[1]); ++y) {
        std::uint8_t* row = &p->rgba[y * line];
        for (size_t i = 0; i < line; ++i) row[i] = std::uint8_t(row[i] + guess(row, y ? row - line : nullptr, i));
    }
    p->bytes = bytes;
    return p;
}

} // namespace tabcad
