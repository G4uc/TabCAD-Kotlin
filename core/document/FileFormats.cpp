#include "FileFormats.h"
#include "MeshFiles.h"
#include "core/kernel/ShapeIO.h"
#include "render/Math.h"
#include <BRep_Builder.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>
#include <zlib.h>

// Both the PC and every Android device are little-endian, like STL.
namespace tabcad {
namespace {
const std::string kMagic("TABCAD\x01\n", 8);
const std::string kEmptyMagic("TABCAD\x02\n", 8); // no body yet; older versions say that the file is too new
const std::string kTimeline("TIMELINE", 8);
const std::string kDrawing("DRAWING2", 8); // the sheet comes last, so versions without drawings do not notice it
constexpr std::uint32_t kTimelineVersion = 1, kWithParts = 2, kWithPictures = 3; // 2: with parts from other files, 3: with pictures; older versions do not know them
constexpr std::uint32_t kMaxSteps = 5000;
constexpr std::uint32_t kMaxGeometry = 256u << 20; // keep 4 GB tablets safe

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

LoadedFile parseMesh(const std::string& d) {
    LoadedFile f;
    const Triangles t = parseTriangles(d);
    f.error = t.error;
    if (f.error.empty() && t.corners.empty()) f.error = "This file type is not supported. Open .tabcad, .brep, .stl, .obj or .3mf files.";
    if (!f.error.empty()) return f;
    f.metres = t.metres;
    f.shape = solidOf(t, f.why);
    if (!f.shape.IsNull()) return f;
    auto mesh = std::make_shared<Mesh>();
    mesh->triangles.reserve(t.corners.size() * 3);
    for (const auto& c : t.corners) {
        Vec3 v[3];
        for (size_t k = 0; k < 3; ++k) { const auto& p = t.points[c[k]]; v[k] = {float(p[0]), float(p[1]), float(p[2])}; }
        if (!addTriangle(*mesh, v)) { f.error = "The file is damaged."; return f; }
    }
    mesh->bodies.push_back({0, int(mesh->triangles.size()), 0, 0, {}});
    f.mesh = mesh;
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

// Reads what the writer below made; after the first problem `good` stays false.
struct Reader {
    const std::string& raw;
    size_t at = 0;
    bool good = true;
    template <class T> T number() {
        if (!good || raw.size() - at < sizeof(T)) { good = false; return T{}; }
        at += sizeof(T);
        return read<T>(raw.data() + at - sizeof(T));
    }
    std::uint32_t count(std::uint32_t most) { const auto n = number<std::uint32_t>(); if (n > most) good = false; return good ? n : 0; }
    double real() { const double v = number<double>(); if (!(std::abs(v) < 1e9)) good = false; return good ? v : 0; }
    std::string text() {
        const auto n = number<std::uint32_t>();
        if (!good || n > raw.size() - at) { good = false; return {}; }
        at += n;
        return raw.substr(at - n, n);
    }
    std::string line() { std::string t = text(); for (char& c : t) if (c < 32 || c > 126) c = '?'; return t; } // shown to the user
};
void put(std::string& b, const std::string& t) { put(b, std::uint32_t(t.size())); b += t; }
void put(std::string& b, const Item& i) { put(b, i.role); put(b, i.name); put(b, i.near.X()); put(b, i.near.Y()); put(b, i.near.Z()); }
Item readItem(Reader& r) {
    Item i;
    i.role = r.line();
    i.name = r.line();
    const double x = r.real(), y = r.real(), z = r.real();
    i.near = gp_Pnt(x, y, z);
    if (i.name.size() < 3 || i.name[1] != ':') r.good = false;
    return i;
}

// version, step count, current step, parameters; per step: feature, label, error, number
// of its shape (0 = none, 1 = the current one, others as stored), face names; then the shapes.
// A step that inserts a part has the number and the face names of that part before its own, a canvas its picture.
std::string timelineBytes(const Model& model, int at) {
    std::string b;
    const bool pictures = std::any_of(model.steps.begin(), model.steps.end(), [](const StepPtr& s) { return s->feature->kind == "canvas"; }); // also one whose picture is damaged
    put(b, pictures ? kWithPictures : std::any_of(model.steps.begin(), model.steps.end(), [](const StepPtr& s) { return s->feature->part != nullptr; }) ? kWithParts : kTimelineVersion);
    put(b, std::uint32_t(model.steps.size()));
    put(b, std::uint32_t(at));
    put(b, std::uint32_t(model.parameters.items.size()));
    for (const auto& p : model.parameters.items) { put(b, p.name); put(b, p.text); }
    TopoDS_Compound others;
    BRep_Builder builder;
    builder.MakeCompound(others);
    std::vector<TopoDS_Shape> shapes{model.steps[size_t(at)]->body.shape};
    const std::vector<std::string>* last = nullptr;
    const auto numberOf = [&](const TopoDS_Shape& shape) {
        std::uint32_t number = 0;
        if (shape.IsNull()) return number;
        while (number < shapes.size() && !shape.IsSame(shapes[number])) ++number;
        if (number == shapes.size()) { shapes.push_back(shape); builder.Add(others, shape); } // faces that steps share are written once
        return number + 1;
    };
    const auto putNames = [&](const Body& of) { put(b, std::uint32_t(of.names.size())); for (const auto& n : of.names) put(b, n); };
    for (const auto& s : model.steps) {
        const Feature& f = *s->feature;
        put(b, std::uint32_t(f.id));
        put(b, f.kind);
        put(b, std::uint8_t(f.suppressed));
        put(b, std::uint32_t(f.values.size()));
        for (const auto& [k, v] : f.values) { put(b, k); put(b, v); }
        put(b, std::uint32_t(f.items.size()));
        for (const auto& i : f.items) put(b, i);
        put(b, std::uint8_t(s->isSketch()));
        if (s->isSketch()) {
            put(b, f.sketch.text());
            put(b, std::uint32_t(f.projections.size()));
            for (const auto& p : f.projections) { put(b, std::int32_t(p.id)); put(b, p.edge); }
        }
        put(b, s->label);
        put(b, s->error);
        if (f.part) { put(b, numberOf(f.part->shape)); putNames(*f.part); }
        if (f.kind == "canvas") put(b, f.picture ? f.picture->bytes : std::string());
        put(b, numberOf(s->body.shape));
        const bool same = last && *last == s->body.names;
        put(b, std::uint8_t(same));
        if (!same) putNames(s->body);
        last = &s->body.names;
    }
    put(b, std::uint32_t(shapes.size() - 1));
    if (shapes.size() > 1) {
        const std::string bytes = shapeToBytes(others);
        if (bytes.empty()) return {};
        b += bytes;
    }
    return b;
}

int faceCount(const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape faces;
    if (!s.IsNull()) TopExp::MapShapes(s, TopAbs_FACE, faces);
    return faces.Extent();
}

bool parseTimeline(const std::string& raw, const TopoDS_Shape& current, LoadedFile& f) {
    Reader r{raw};
    const auto version = r.number<std::uint32_t>();
    if (version < kTimelineVersion || version > kWithPictures) return false;
    const std::uint32_t count = r.count(kMaxSteps), at = r.count(kMaxSteps);
    if (!r.good || count == 0 || at >= count) return false;
    Model model;
    for (std::uint32_t n = r.count(1000); n && r.good; --n) { Parameter p; p.name = r.line(); p.text = r.line(); model.parameters.items.push_back(p); }
    std::vector<std::shared_ptr<Step>> steps;
    std::vector<std::uint32_t> shapeOf;
    std::vector<std::pair<std::shared_ptr<Body>, std::uint32_t>> parts;
    const auto readNames = [&](Body& to) { for (std::uint32_t n = r.count(1000000); n && r.good; --n) to.names.push_back(r.line()); };
    std::set<int> ids;
    for (std::uint32_t i = 0; i < count && r.good; ++i) {
        auto s = std::make_shared<Step>();
        auto feature = std::make_shared<Feature>();
        feature->id = int(r.count(1000000));
        if (!ids.insert(feature->id).second) return false;
        feature->kind = r.line();
        feature->suppressed = r.number<std::uint8_t>() != 0;
        for (std::uint32_t n = r.count(100000); n && r.good; --n) { const std::string k = r.line(); feature->values[k] = r.line(); }
        for (std::uint32_t n = r.count(100000); n && r.good; --n) feature->items.push_back(readItem(r));
        const bool sketch = r.number<std::uint8_t>() != 0;
        if (sketch != (feature->kind == "sketch" || feature->kind == "svg")) return false;
        if (sketch) {
            if (!Sketch::read(r.text(), feature->sketch)) return false;
            for (std::uint32_t n = r.count(100000); n && r.good; --n) { Projection p; p.id = r.number<std::int32_t>(); p.edge = readItem(r); feature->projections.push_back(p); }
        }
        s->feature = feature;
        s->label = r.line();
        s->error = r.line();
        if (feature->kind == "insert") {
            if (version < kWithParts) return false;
            auto part = std::make_shared<Body>();
            parts.push_back({part, r.number<std::uint32_t>()});
            readNames(*part);
            feature->part = part;
        }
        if (feature->kind == "canvas") {
            if (version < kWithPictures) return false;
            feature->picture = Picture::read(r.text()); // a damaged one is missing, the rest can be used
        }
        shapeOf.push_back(r.number<std::uint32_t>());
        if (r.number<std::uint8_t>()) { if (steps.empty()) return false; s->body.names = steps.back()->body.names; }
        else readNames(s->body);
        steps.push_back(s);
    }
    const std::uint32_t stored = r.count(2 * kMaxSteps);
    if (!r.good || (shapeOf[at] == 1) != !current.IsNull() || shapeOf[at] > 1) return false;
    std::vector<TopoDS_Shape> shapes{{}, current};
    if (stored) {
        const TopoDS_Shape all = shapeFromBytes(raw.substr(r.at));
        if (all.IsNull() || all.ShapeType() != TopAbs_COMPOUND) return false;
        for (TopoDS_Iterator it(all); it.More(); it.Next()) shapes.push_back(it.Value());
        if (shapes.size() != size_t(stored) + 2) return false;
    }
    std::vector<int> faces;
    for (const auto& s : shapes) faces.push_back(faceCount(s));
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto n = shapeOf[i];
        if (n >= shapes.size() || (n && !faces[n]) || steps[i]->body.names.size() != size_t(faces[n])) return false;
        steps[i]->body.shape = shapes[n];
        model.steps.push_back(steps[i]);
    }
    for (const auto& [part, n] : parts) {
        if (!n || n >= shapes.size() || !faces[n] || part->names.size() != size_t(faces[n])) return false;
        part->shape = shapes[n];
    }
    model.restore();
    f.model = std::move(model);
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
                if (good && data.compare(at, kDrawing.size(), kDrawing) == 0) {
                    at += kDrawing.size();
                    Drawing d;
                    if (Drawing::read(unpacked(data, at), d)) f.drawing = std::make_shared<const Drawing>(std::move(d));
                }
            }
            f.timelineLost = !good;
        }
        if (!body && f.model.steps.empty()) f.error = "The file is damaged and cannot be opened.";
        return f;
    }
    const std::string head = data.substr(0, 200);
    if (head.find("DBRep_DrawableShape") != std::string::npos || head.find("CASCADE Topology") != std::string::npos) {
        f.shape = shapeFromBrepText(data);
        if (f.shape.IsNull()) f.error = "The BREP file is damaged.";
        return f;
    }
    return parseMesh(data);
}

std::string nativeBytes(const TopoDS_Shape& shape) {
    const std::string body = packed(shapeToBytes(shape));
    return body.empty() ? body : kMagic + body;
}

std::string nativeBytes(const Model& model, int at, const Drawing* drawing) {
    if (at < 0 || at >= int(model.steps.size())) return {};
    const TopoDS_Shape& shape = model.steps[size_t(at)]->body.shape;
    const std::string head = shape.IsNull() ? kEmptyMagic : nativeBytes(shape);
    const std::string timeline = packed(timelineBytes(model, at));
    if (head.empty() || timeline.empty()) return {};
    return head + kTimeline + timeline + (drawing ? kDrawing + packed(drawing->text()) : std::string());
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
