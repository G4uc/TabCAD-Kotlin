#include "FileFormats.h"
#include "core/kernel/ShapeIO.h"
#include "render/Math.h"
#include <cmath>
#include <cstring>
#include <locale>
#include <sstream>
#include <zlib.h>

// Both the PC and every Android device are little-endian, like STL.
namespace tabcad {
namespace {
const std::string kMagic("TABCAD\x01\n", 8);
constexpr std::uint32_t kMaxGeometry = 256u << 20; // keep 4 GB tablets safe
constexpr std::uint32_t kMaxTriangles = 1000000;   // about 84 MB in memory

template <class T> T read(const char* p) { T v; std::memcpy(&v, p, sizeof v); return v; }
template <class T> void put(std::string& b, T v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); }

Vec3 normal(const Vec3 (&p)[3]) {
    const Vec3 n = cross(p[1] - p[0], p[2] - p[0]);
    const float l = length(n);
    return l > 0 ? n * (1 / l) : Vec3{};
}

bool addTriangle(Mesh& mesh, const Vec3 (&p)[3]) {
    for (const Vec3& v : p)
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    const Vec3 n = normal(p);
    for (const Vec3& v : p) {
        const float c[3] = {v.x, v.y, v.z};
        const bool first = mesh.triangles.empty();
        mesh.triangles.push_back({{v.x, v.y, v.z}, {n.x, n.y, n.z}, 1});
        for (int k = 0; k < 3; ++k) {
            mesh.min[k] = first ? c[k] : std::min(mesh.min[k], c[k]);
            mesh.max[k] = first ? c[k] : std::max(mesh.max[k], c[k]);
        }
    }
    return true;
}

LoadedFile parseStl(const std::string& d) {
    LoadedFile f;
    auto mesh = std::make_shared<Mesh>();
    const std::uint32_t count = d.size() >= 84 ? read<std::uint32_t>(d.data() + 80) : 0;
    if (count && d.size() == 84 + size_t(count) * 50) {
        if (count > kMaxTriangles) {
            f.error = "This STL has " + std::to_string(count) + " triangles, the limit is " + std::to_string(kMaxTriangles) + ".";
            return f;
        }
        mesh->triangles.reserve(size_t(count) * 3);
        for (size_t i = 0; i < count; ++i) {
            const char* p = d.data() + 84 + i * 50 + 12;
            Vec3 v[3];
            for (int k = 0; k < 3; ++k) v[k] = {read<float>(p + k * 12), read<float>(p + k * 12 + 4), read<float>(p + k * 12 + 8)};
            if (!addTriangle(*mesh, v)) { f.error = "The STL file is damaged."; return f; }
        }
    } else if (d.find("vertex") != std::string::npos) {
        std::istringstream in(d);
        in.imbue(std::locale::classic());
        std::string word;
        Vec3 v[3];
        int k = 0;
        while (in >> word) {
            if (word != "vertex") continue;
            if (!(in >> v[k].x >> v[k].y >> v[k].z)) { f.error = "The STL file is damaged."; return f; }
            if (++k < 3) continue;
            k = 0;
            if (mesh->triangles.size() >= size_t(kMaxTriangles) * 3) { f.error = "This STL has too many triangles."; return f; }
            if (!addTriangle(*mesh, v)) { f.error = "The STL file is damaged."; return f; }
        }
    }
    if (mesh->triangles.empty()) f.error = "This file type is not supported. Open .tabcad, .brep or .stl files.";
    else f.mesh = mesh;
    return f;
}
} // namespace

LoadedFile parseFile(const std::string& data) {
    LoadedFile f;
    if (data.empty()) { f.error = "The file is empty."; return f; }
    if (data.compare(0, 6, "TABCAD") == 0) {
        if (data.compare(0, kMagic.size(), kMagic) != 0) { f.error = "This file was made by a newer version of TabCAD."; return f; }
        f.native = true;
        // Four bytes with the original size (big-endian), then a zlib stream.
        const auto* p = reinterpret_cast<const unsigned char*>(data.data()) + kMagic.size();
        const size_t left = data.size() - kMagic.size();
        const std::uint32_t size = left > 4 ? std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3] : 0;
        if (size > 0 && size <= kMaxGeometry) {
            std::string raw(size, '\0');
            uLongf got = size;
            if (uncompress(reinterpret_cast<Bytef*>(&raw[0]), &got, p + 4, uLong(left - 4)) == Z_OK && got == size) f.shape = shapeFromBytes(raw);
        }
        if (f.shape.IsNull()) f.error = "The file is damaged and cannot be opened.";
        return f;
    }
    const std::string head = data.substr(0, 200);
    if (head.find("DBRep_DrawableShape") != std::string::npos || head.find("CASCADE Topology") != std::string::npos) {
        f.shape = shapeFromBrepText(data);
        if (f.shape.IsNull()) f.error = "The BREP file is damaged.";
        return f;
    }
    return parseStl(data);
}

std::string nativeBytes(const TopoDS_Shape& shape) {
    const std::string raw = shapeToBytes(shape);
    if (raw.empty() || raw.size() > kMaxGeometry) return {};
    std::string out = kMagic;
    for (int shift = 24; shift >= 0; shift -= 8) out += char(raw.size() >> shift & 255);
    const size_t head = out.size();
    uLongf size = compressBound(uLong(raw.size()));
    out.resize(head + size);
    if (compress2(reinterpret_cast<Bytef*>(&out[head]), &size, reinterpret_cast<const Bytef*>(raw.data()), uLong(raw.size()), 6) != Z_OK) return {};
    out.resize(head + size);
    return out;
}

std::string stlBytes(const Mesh& mesh) {
    const size_t count = mesh.triangles.size() / 3;
    std::string b("TabCAD export, units: millimetres");
    b.resize(80, ' ');
    b.reserve(84 + count * 50);
    put(b, std::uint32_t(count));
    for (size_t i = 0; i < count; ++i) {
        const TriVertex* v = &mesh.triangles[i * 3];
        const Vec3 p[3] = {{v[0].p[0], v[0].p[1], v[0].p[2]}, {v[1].p[0], v[1].p[1], v[1].p[2]}, {v[2].p[0], v[2].p[1], v[2].p[2]}};
        put(b, normal(p));
        for (const Vec3& q : p) put(b, q);
        b.append(2, '\0');
    }
    return b;
}
} // namespace tabcad
