#pragma once
#include "Math.h"
#include <algorithm>

namespace tabcad {

// Orthographic turntable camera, Z up. Points and sizes on the screen share one
// unit (dp for input, pixels for drawing), origin top-left.
struct Camera {
    Vec3 target;
    float yaw = -60.f;        // degrees around Z
    float pitch = 30.f;       // degrees above the XY plane
    float halfHeight = 50.f;  // millimetres from the centre to the top edge
    float sceneRadius = 100.f;

    Vec3 direction() const { // from target towards the eye
        const float y = rad(yaw), p = rad(pitch);
        return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
    }
    Vec3 right() const { return {-std::sin(rad(yaw)), std::cos(rad(yaw)), 0}; }
    Vec3 up() const { return cross(direction(), right()); }

    float depth() const { return sceneRadius * 8.f; } // the eye is this far away, twice as far is still visible

    Mat4 viewProjection(Vec2 size) const {
        const float aspect = size.x / std::max(1.f, size.y);
        const Vec3 r = right(), u = up(), d = direction();
        const float sx = 1.f / (halfHeight * aspect), sy = 1.f / halfHeight, sz = -1.f / depth();
        Mat4 m;
        const Vec3 rows[3] = {r * sx, u * sy, d * sz};
        for (int i = 0; i < 3; ++i) {
            m.m[i] = rows[i].x;
            m.m[4 + i] = rows[i].y;
            m.m[8 + i] = rows[i].z;
            m.m[12 + i] = -dot(rows[i], target);
        }
        return m;
    }
    Vec2 project(Vec3 p, Vec2 size) const {
        const Vec3 c = map(viewProjection(size), p);
        return {(c.x + 1) * 0.5f * size.x, (1 - c.y) * 0.5f * size.y};
    }
    void orbit(Vec2 d) {
        yaw = std::remainder(yaw - d.x * 0.4f, 360.f);
        pitch = std::clamp(pitch + d.y * 0.4f, -90.f, 90.f);
    }
    void pan(Vec2 d, Vec2 size) {
        const float mm = 2.f * halfHeight / std::max(1.f, size.y);
        target = target + (right() * -d.x + up() * d.y) * mm;
    }
    void zoomAt(float factor, Vec2 at, Vec2 size) {
        const float next = std::clamp(halfHeight / factor, 0.05f, 20000.f);
        const float mm = 2.f / std::max(1.f, size.y) * (halfHeight - next);
        target = target + right() * ((at.x - size.x / 2) * mm) - up() * ((at.y - size.y / 2) * mm);
        halfHeight = next;
    }

private:
    static float rad(float deg) { return deg * 3.14159265f / 180.f; }
};

} // namespace tabcad
