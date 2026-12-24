#include "FileFormats.h"
#include "core/kernel/ShapeIO.h"
#include "render/Math.h"
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <cmath>
#include <cstring>
#include <locale>
#include <sstream>
#include <zlib.h>

// Both the PC and every Android device are little-endian, like STL.
namespace tabcad {
namespace {
const std::string kMagic("TABCAD\x01\n", 8);
const std::string kEmptyMagic("TABCAD\x02\n", 8); // no body yet; older versions say that the file is too new
const std::string kTimeline("TIMELINE", 8);
constexpr std::uint32_t kMaxSteps = 5000;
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

// Four bytes with the original size (big-endian), then a zlib stream.
std::string packed(const std::string& raw) {
    if (raw.empty() || raw.size() > kMaxGeometry) return {};
    std::string out;
    for (int shift = 24; shift >= 0; shift -= 8) out += char(raw.size() >> shift & 255);
    uLongf size = compressBound(uLong(raw.size()));
    out.resize(4 + size);
    if (compress2(reinterpret_cast<Bytef*>(&out[4]), &size, reinterpret_cast<const Bytef*>(raw.data()), uLong(raw.size()), 6) != Z_OK) return {};
    out.resize(4 + size);
    return out;
}
// Empty when damaged. `at` moves behind the stream, also when more data follows it.
std::string unpacked(const std::string& data, size_t& at) {
    if (at > data.size() || data.size() - at <= 4) return {};
    const auto* p = reinterpret_cast<const unsigned char*>(data.data()) + at;
    const std::uint32_t size = std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
    if (size == 0 || size > kMaxGeometry) return {};
    std::string raw(size, '\0');
    uLongf got = size;
    uLong used = uLong(data.size() - at - 4);
    if (uncompress2(reinterpret_cast<Bytef*>(&raw[0]), &got, p + 4, &used) != Z_OK || got != size) return {};
    at += 4 + used;
    return raw;
}

// step count, current step; per step: where its shape is, label, data; then the other shapes
enum Where : std::uint8_t { NoBody = 0, Current = 1, Stored = 2 };

std::string timelineBytes(const std::vector<Step>& steps, int at) {
    std::string b;
    put(b, std::uint32_t(steps.size()));
    put(b, std::uint32_t(at));
    TopoDS_Compound others;
    BRep_Builder builder;
    builder.MakeCompound(others);
    bool any = false;
    for (size_t i = 0; i < steps.size(); ++i) {
        const Step& s = steps[i];
        const Where w = s.shape.IsNull() ? NoBody : int(i) == at ? Current : Stored;
        if (w == Stored) { builder.Add(others, s.shape); any = true; } // faces that steps share are written once
        put(b, w);
        for (const std::string* t : {&s.label, &s.data}) { put(b, std::uint32_t(t->size())); b += *t; }
    }
    if (any) {
        const std::string shapes = shapeToBytes(others);
        if (shapes.empty()) return {};
        b += shapes;
    }
    return b;
}

bool parseTimeline(const std::string& raw, const TopoDS_Shape& current, LoadedFile& f) {
    size_t p = 0;
    const auto number = [&](std::uint32_t& v) { if (raw.size() - p < 4) return false; v = read<std::uint32_t>(raw.data() + p); p += 4; return true; };
    const auto text = [&](std::string& t) {
        std::uint32_t n = 0;
        if (!number(n) || n > raw.size() - p) return false;
        t = raw.substr(p, n);
        p += n;
        for (char& c : t) if (c < 32 || c > 126) c = '?';
        return true;
    };
    std::uint32_t count = 0, at = 0;
    if (!number(count) || !number(at) || count == 0 || count > kMaxSteps || at >= count) return false;
    std::vector<Step> steps(count);
    std::vector<size_t> stored;
    for (size_t i = 0; i < count; ++i) {
        if (p >= raw.size()) return false;
        const auto w = std::uint8_t(raw[p++]);
        if (w > Stored || (w == Current) != (i == at && !current.IsNull())) return false;
        if (!text(steps[i].label) || !text(steps[i].data)) return false;
        if (w == Current) steps[i].shape = current;
        if (w == Stored) stored.push_back(i);
    }
    if (!stored.empty()) {
        const TopoDS_Shape all = shapeFromBytes(raw.substr(p));
        if (all.IsNull() || all.ShapeType() != TopAbs_COMPOUND) return false;
        size_t k = 0;
        for (TopoDS_Iterator it(all); it.More(); it.Next(), ++k) {
            if (k >= stored.size() || !TopExp_Explorer(it.Value(), TopAbs_FACE).More()) return false;
            steps[stored[k]].shape = it.Value();
        }
        if (k != stored.size()) return false;
    }
    f.steps = std::move(steps);
    f.at = int(at);
    return true;
}
} // namespace

LoadedFile parseFile(const std::string& data) {
    LoadedFile f;
    if (data.empty()) { f.error = "The file is empty."; return f; }
    if (data.compare(0, 6, "TABCAD") == 0) {
        const bool body = data.compare(0, kMagic.size(), kMagic) == 0;
        if (!body && data.compare(0, kEmptyMagic.size(), kEmptyMagic) != 0) { f.error = "This file was made by a newer version of TabCAD."; return f; }
        f.native = true;
        size_t at = kMagic.size();
        if (body) {
            const std::string raw = unpacked(data, at);
            if (!raw.empty()) f.shape = shapeFromBytes(raw);
            if (f.shape.IsNull()) { f.error = "The file is damaged and cannot be opened."; return f; }
        }
        if (at < data.size()) {
            bool good = data.compare(at, kTimeline.size(), kTimeline) == 0;
            if (good) {
                at += kTimeline.size();
                const std::string raw = unpacked(data, at);
                good = !raw.empty() && parseTimeline(raw, f.shape, f);
            }
            f.timelineLost = !good;
        }
        if (!body && f.steps.empty()) f.error = "The file is damaged and cannot be opened.";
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
    const std::string body = packed(shapeToBytes(shape));
    return body.empty() ? body : kMagic + body;
}

std::string nativeBytes(const std::vector<Step>& steps, int at) {
    if (at < 0 || at >= int(steps.size())) return {};
    const bool body = !steps[size_t(at)].shape.IsNull();
    const std::string head = body ? nativeBytes(steps[size_t(at)].shape) : kEmptyMagic;
    const std::string timeline = packed(timelineBytes(steps, at));
    return head.empty() || timeline.empty() ? std::string() : head + kTimeline + timeline;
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
