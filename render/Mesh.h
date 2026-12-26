#pragma once
#include "Paint.h"
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Shape.hxx>
#include <cstdint>
#include <memory>
#include <vector>

namespace tabcad {
struct Picture;

// Picking ids: 0 = nothing, face i = i, edge i = i | kEdgeBit (indices from 1,
// matching TopExp::MapShapes order on the source shape).
constexpr std::uint32_t kEdgeBit = 0x800000u;
// Closed areas and curves of the sketches that are shown, counted from 1 over all of them
constexpr std::uint32_t kAreaBit = 0x400000u, kCurveBit = 0x200000u;
// Corners of the body and ends of sketch curves, only for measuring
constexpr std::uint32_t kPointBit = 0x100000u;
// Construction planes; construction axes are among the curves
constexpr std::uint32_t kPlaneBit = 0x080000u;
// XY, XZ and YZ through the origin, shown while a sketch looks for its plane
constexpr std::uint32_t kOriginBits = 0x0F0000u;
constexpr bool isOriginId(std::uint32_t id) { return (id & 0xFFFFFCu) == kOriginBits; }
constexpr bool isPlaneId(std::uint32_t id) { return (id & 0xF80000u) == kPlaneBit; }

struct TriVertex { float p[3]; float n[3]; std::uint32_t id; };
struct Segment { float a[3]; float b[3]; std::uint32_t id; };

struct PointMark { float p[3]; std::uint32_t id; std::vector<std::uint32_t> on; }; // the edges that meet there

struct MeshBody { int first = 0, count = 0, line = 0, lines = 0; Paint paint; }; // where one solid is in the triangles and segments

struct CanvasMark { float at[4][3]; float alpha; std::shared_ptr<const Picture> picture; }; // corners: bottom left, bottom right, top right, top left

struct Mesh {
    std::vector<TriVertex> triangles;
    std::vector<Segment> segments;
    std::vector<TriVertex> areas; // sketches; first those that no later step uses
    int freeAreas = 0;            // so many of these corners
    std::vector<Segment> curves;
    std::vector<TriVertex> planes; // construction planes,
    std::vector<Segment> frames;   // their borders, and the axes
    bool through = false;          // both are seen through the body
    std::vector<PointMark> points;
    std::vector<CanvasMark> canvases;
    std::vector<MeshBody> bodies; // in the order of the solids
    float min[3] = {0, 0, 0};
    float max[3] = {0, 0, 0};
};

// Never throws; no triangles means that the shape cannot be shown.
std::shared_ptr<const Mesh> buildMesh(const TopoDS_Shape& shape, double deflection = 0.05, double angle = 0.2);

} // namespace tabcad
