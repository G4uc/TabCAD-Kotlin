#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tabcad {

// A picture that lies on a plane, to draw after it
struct Picture {
    static constexpr int kMost = 2048; // pixels along a side
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba; // from the upper left corner, not multiplied with the last one
    std::string bytes;              // the same for a file, without a loss
    static std::shared_ptr<const Picture> make(int width, int height, std::vector<std::uint8_t> rgba); // null when it cannot be used
    static std::shared_ptr<const Picture> read(const std::string& bytes);                              // null when damaged
};

} // namespace tabcad
