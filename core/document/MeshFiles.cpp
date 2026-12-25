#include "MeshFiles.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <map>
#include <sstream>
#include <unordered_map>
#include <zlib.h>

namespace tabcad {
namespace {
constexpr size_t kMaxTriangles = 1000000; // about 84 MB in memory
constexpr size_t kMaxText = size_t(300) << 20;
const char* const kTooMany = "This model has more than a million triangles.";
using Point = std::array<double, 3>;

template <class T> T read(const char* p) { T v; std::memcpy(&v, p, sizeof v); return v; }
bool fine(const Point& p) { return std::all_of(p.begin(), p.end(), [](double v) { return std::isfinite(v) && std::abs(v) < 1e7; }); }

// Numbers, whatever the language of the device is
struct Text {
    const char *at, *end;
    void blanks() { while (at < end && (*at == ' ' || *at == '\t' || *at == '\r')) ++at; }
    bool number(double& v) {
        blanks();
        const char* p = at;
        bool minus = false;
        if (p < end && (*p == '-' || *p == '+')) minus = *p++ == '-';
        double sum = 0;
        int digits = 0, power = 0;
        for (; p < end && *p >= '0' && *p <= '9'; ++p, ++digits) sum = sum * 10 + (*p - '0');
        if (p < end && *p == '.') for (++p; p < end && *p >= '0' && *p <= '9'; ++p, ++digits, --power) sum = sum * 10 + (*p - '0');
        if (!digits) return false;
        if (p < end && (*p == 'e' || *p == 'E')) {
            const char* q = p + 1;
            bool less = false;
            int e = 0, n = 0;
            if (q < end && (*q == '-' || *q == '+')) less = *q++ == '-';
            for (; q < end && *q >= '0' && *q <= '9' && n < 6; ++q, ++n) e = e * 10 + (*q - '0');
            if (n) { power += less ? -e : e; p = q; }
        }
        v = (minus ? -sum : sum) * (power ? std::pow(10., power) : 1.);
        at = p;
        return std::isfinite(v);
    }
    bool line(Text& out) {
        if (at >= end) return false;
        const char* e = static_cast<const char*>(std::memchr(at, '\n', size_t(end - at)));
        out = {at, e ? e : end};
        at = e ? e + 1 : end;
        return true;
    }
};

// ---- STL ---------------------------------------------------------------------------------

struct Welder { // the same corner is written again for every triangle
    Triangles& to;
    double unit = 1; // mm
    struct Hash { size_t operator()(const std::array<std::int64_t, 3>& k) const { return size_t(std::uint64_t(k[0]) * 73856093u ^ std::uint64_t(k[1]) * 19349663u ^ std::uint64_t(k[2]) * 83492791u); } };
    std::unordered_map<std::array<std::int64_t, 3>, std::uint32_t, Hash> known;
    std::uint32_t point(const Point& p) {
        std::array<std::int64_t, 3> k;
        for (size_t c = 0; c < 3; ++c) k[c] = std::llround(p[c] * unit * 1e5); // a hundred thousandth of a millimetre
        const auto [at, fresh] = known.try_emplace(k, std::uint32_t(to.points.size()));
        if (fresh) to.points.push_back({double(k[0]) * 1e-5, double(k[1]) * 1e-5, double(k[2]) * 1e-5}); // 12.69999981, a number with 32 bits, is 12.7
        return at->second;
    }
    void triangle(const Point (&p)[3]) {
        const std::array<std::uint32_t, 3> t{point(p[0]), point(p[1]), point(p[2])};
        if (t[0] != t[1] && t[1] != t[2] && t[2] != t[0]) to.corners.push_back(t);
    }
};
bool parseStl(const std::string& d, Triangles& out, double unit) {
    Welder weld{out, unit, {}};
    Point p[3];
    const auto damaged = [&] { out.error = "The STL file is damaged."; return true; };
    const size_t count = d.size() >= 84 ? read<std::uint32_t>(d.data() + 80) : 0;
    if (count && d.size() >= 84 + count * 50 && d.size() <= 84 + count * 50 + 1024) {
        if (count > kMaxTriangles) { out.error = kTooMany; return true; }
        for (size_t i = 0; i < count; ++i) {
            const char* at = d.data() + 84 + i * 50 + 12;
            for (size_t k = 0; k < 3; ++k) { for (size_t c = 0; c < 3; ++c) p[k][c] = double(read<float>(at + (k * 3 + c) * 4)); if (!fine(p[k])) return damaged(); }
            weld.triangle(p);
        }
        return true;
    }
    size_t first = d.find_first_not_of(" \t\r\n");
    if (first == std::string::npos || d.compare(first, 5, "solid") != 0 || d.find("vertex") == std::string::npos) return false;
    size_t k = 0;
    for (size_t at = d.find("vertex"); at != std::string::npos; at = d.find("vertex", at + 6)) {
        Text t{d.data() + at + 6, d.data() + d.size()};
        if (!t.number(p[k][0]) || !t.number(p[k][1]) || !t.number(p[k][2]) || !fine(p[k])) return damaged();
        if (++k < 3) continue;
        k = 0;
        if (out.corners.size() >= kMaxTriangles) { out.error = kTooMany; return true; }
        weld.triangle(p);
    }
    return k ? damaged() : true;
}

// ---- OBJ ---------------------------------------------------------------------------------

bool parseObj(const std::string& d, Triangles& out, double unit) {
    std::vector<Point> all;
    Triangles got;
    Welder weld{got, unit, {}};
    Text file{d.data(), d.data() + d.size()}, line{};
    std::vector<size_t> face;
    std::string joined;
    while (file.line(line)) {
        joined.clear();
        while (line.end > line.at && (line.end[-1] == '\\' || (line.end[-1] == '\r' && line.end - line.at > 1 && line.end[-2] == '\\'))) { // goes on in the next line
            const char* e = line.end - (line.end[-1] == '\r' ? 2 : 1);
            joined.append(line.at, e).push_back(' ');
            if (!file.line(line)) break;
        }
        if (!joined.empty()) { joined.append(line.at, line.end); line = {joined.data(), joined.data() + joined.size()}; }
        line.blanks();
        if (line.end - line.at < 2) continue;
        if (line.at[0] == 'v' && (line.at[1] == ' ' || line.at[1] == '\t')) {
            Point p;
            line.at += 2;
            if (!line.number(p[0]) || !line.number(p[1]) || !line.number(p[2]) || !fine(p)) { out.error = "The OBJ file is damaged."; return true; }
            if (all.size() >= kMaxTriangles * 3) { out.error = kTooMany; return true; }
            all.push_back(p);
        } else if (line.at[0] == 'f' && (line.at[1] == ' ' || line.at[1] == '\t')) {
            line.at += 2;
            face.clear();
            double v;
            while (line.number(v)) {
                const double i = v < 0 ? double(all.size()) + v : v - 1;
                if (!(i >= 0 && i < double(all.size()))) { out.error = "The OBJ file is damaged."; return true; }
                face.push_back(size_t(i));
                while (line.at < line.end && *line.at != ' ' && *line.at != '\t') ++line.at; // texture and normal
            }
            if (face.size() < 3) continue;
            if (got.corners.size() + face.size() > kMaxTriangles + 2) { out.error = kTooMany; return true; }
            // Around the corner from which all others can be seen, for faces that are not convex
            const size_t n = face.size();
            Point up{};
            for (size_t i = 0; i < n; ++i) { const Point &a = all[face[i]], &b = all[face[(i + 1) % n]]; for (size_t c = 0; c < 3; ++c) up[c] += (a[(c + 1) % 3] - b[(c + 1) % 3]) * (a[(c + 2) % 3] + b[(c + 2) % 3]); }
            size_t from = 0;
            for (size_t s = 0; n > 3 && s < n; ++s) {
                bool good = true;
                for (size_t i = 1; i + 1 < n && good; ++i) {
                    const Point &o = all[face[s]], &a = all[face[(s + i) % n]], &b = all[face[(s + i + 1) % n]];
                    double side = 0;
                    for (size_t c = 0; c < 3; ++c) side += ((a[(c + 1) % 3] - o[(c + 1) % 3]) * (b[(c + 2) % 3] - o[(c + 2) % 3]) - (a[(c + 2) % 3] - o[(c + 2) % 3]) * (b[(c + 1) % 3] - o[(c + 1) % 3])) * up[c];
                    good = side >= 0;
                }
                if (good) { from = s; break; }
            }
            for (size_t i = 1; i + 1 < n; ++i) weld.triangle({all[face[from]], all[face[(from + i) % n]], all[face[(from + i + 1) % n]]});
        }
    }
    if (got.corners.empty()) return false;
    out = std::move(got);
    return true;
}

// ---- 3MF: a zip with XML inside --------------------------------------------------------------

std::map<std::string, std::string> unzip(const std::string& d, std::string& error) {
    std::map<std::string, std::string> files;
    size_t end = std::string::npos;
    for (size_t i = d.size() >= 22 ? d.size() - 22 : 0, n = 0; d.size() >= 22 && n < 66000; --i, ++n) { if (d.compare(i, 4, "PK\x05\x06") == 0) { end = i; break; } if (!i) break; }
    if (end == std::string::npos) { error = "The 3MF file is damaged."; return files; }
    const int count = read<std::uint16_t>(d.data() + end + 10);
    size_t at = read<std::uint32_t>(d.data() + end + 16), total = 0;
    for (int i = 0; i < count; ++i) {
        if (at + 46 > d.size() || d.compare(at, 4, "PK\x01\x02") != 0) { error = "The 3MF file is damaged."; return files; }
        const auto how = read<std::uint16_t>(d.data() + at + 10), name = read<std::uint16_t>(d.data() + at + 28), extra = read<std::uint16_t>(d.data() + at + 30), note = read<std::uint16_t>(d.data() + at + 32);
        const size_t packed = read<std::uint32_t>(d.data() + at + 20), size = read<std::uint32_t>(d.data() + at + 24), head = read<std::uint32_t>(d.data() + at + 42);
        if (at + 46 + name > d.size()) { error = "The 3MF file is damaged."; return files; }
        std::string called = d.substr(at + 46, name);
        at += size_t(46) + name + extra + note;
        const auto ends = [&](const char* e) { const size_t l = std::strlen(e); return called.size() >= l && called.compare(called.size() - l, l, e) == 0; };
        if (!ends(".model") && !ends(".rels")) continue; // pictures and settings of the slicer
        if (head + 30 > d.size()) { error = "The 3MF file is damaged."; return files; }
        const size_t from = head + 30 + read<std::uint16_t>(d.data() + head + 26) + read<std::uint16_t>(d.data() + head + 28);
        if (from > d.size() || packed > d.size() - from || (how != 0 && how != 8)) { error = "The 3MF file is damaged."; return files; }
        if ((total += size) > kMaxText) { error = "This 3MF file is too large."; return files; }
        std::string text(size, '\0');
        if (how == 0) { if (packed != size) { error = "The 3MF file is damaged."; return files; } text.assign(d, from, size); }
        else if (size) {
            z_stream z{};
            if (inflateInit2(&z, -15) != Z_OK) { error = "There is not enough memory for this."; return files; }
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(d.data() + from));
            z.avail_in = uInt(packed);
            z.next_out = reinterpret_cast<Bytef*>(&text[0]);
            z.avail_out = uInt(size);
            const int r = inflate(&z, Z_FINISH);
            const bool good = r == Z_STREAM_END && z.total_out == size;
            inflateEnd(&z);
            if (!good) { error = "The 3MF file is damaged."; return files; }
        }
        for (char& c : called) if (c == '\\') c = '/';
        files["/" + called] = std::move(text);
    }
    return files;
}

struct Tag { // <name key="value" ...>
    const char *from = nullptr, *to = nullptr; // the text of its values
    std::string name;                          // without the prefix
    bool closes = false, whole = false;        // </name>, <name/>
    bool value(const char* key, const char*& a, const char*& b) const { // the prefix of a key does not count
        const size_t l = std::strlen(key);
        for (const char* p = from; p < to;) {
            while (p < to && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p;
            const char* k = p;
            while (p < to && *p != '=') ++p;
            const char* e = p;
            while (p < to && *p != '"' && *p != '\'') ++p;
            if (p >= to) return false;
            const char quote = *p++;
            const char* v = p;
            while (p < to && *p != quote) ++p;
            while (e > k && (e[-1] == ' ' || e[-1] == '\n' || e[-1] == '\t' || e[-1] == '\r')) --e;
            for (const char* c = k; c < e; ++c) if (*c == ':') k = c + 1;
            if (size_t(e - k) == l && std::memcmp(k, key, l) == 0) { a = v; b = p; return true; }
            ++p;
        }
        return false;
    }
    std::string text(const char* key) const { const char *a, *b; return value(key, a, b) ? std::string(a, b) : ""; }
    bool number(const char* key, double& v) const { const char *a, *b; if (!value(key, a, b)) return false; Text t{a, b}; return t.number(v); }
};
struct Xml {
    const char *at, *end;
    bool next(Tag& t) {
        for (;;) {
            const char* p = static_cast<const char*>(std::memchr(at, '<', size_t(end - at)));
            if (!p || p + 1 >= end) return false;
            if (end - p > 4 && std::memcmp(p, "<!--", 4) == 0) {
                const std::string stop = "-->";
                const char* e = std::search(p, end, stop.begin(), stop.end());
                if (e == end) return false;
                at = e + 3;
                continue;
            }
            const char* e = p + 1;
            char quote = 0;
            for (; e < end && (quote || *e != '>'); ++e) if (quote ? *e == quote : *e == '"' || *e == '\'') quote = quote ? 0 : *e;
            if (e >= end) return false;
            at = e + 1;
            if (p[1] == '?' || p[1] == '!') continue;
            t.closes = p[1] == '/';
            const char* n = p + (t.closes ? 2 : 1);
            const char* m = n;
            while (m < e && *m != ' ' && *m != '/' && *m != '\n' && *m != '\r' && *m != '\t') ++m;
            for (const char* c = n; c < m; ++c) if (*c == ':') n = c + 1;
            t.name.assign(n, m);
            t.whole = e[-1] == '/';
            t.from = m;
            t.to = t.whole ? e - 1 : e;
            return true;
        }
    }
};

using Transform = std::array<double, 12>; // rows of the matrix; a point is a row in front of it
constexpr Transform kSame{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
Point moved(const Transform& t, const Point& p) { Point r; for (size_t c = 0; c < 3; ++c) r[c] = p[0] * t[c] + p[1] * t[3 + c] + p[2] * t[6 + c] + t[9 + c]; return r; }
Transform after(const Transform& first, const Transform& then) {
    Transform r{};
    for (size_t row = 0; row < 4; ++row) for (size_t c = 0; c < 3; ++c) { for (size_t k = 0; k < 3; ++k) r[row * 3 + c] += first[row * 3 + k] * then[k * 3 + c]; if (row == 3) r[9 + c] += then[9 + c]; }
    return r;
}
struct Placed { std::string file, id; Transform at = kSame; };
struct Object3 { std::vector<Point> points; std::vector<std::array<std::uint32_t, 3>> corners; std::vector<Placed> parts; };
struct Model3 {
    std::map<std::string, Object3> objects; // by file and id
    std::vector<Placed> items;
    bool read(const std::string& file, const std::string& xml, bool main, std::string& error) {
        Xml x{xml.data(), xml.data() + xml.size()};
        Tag t;
        double unit = 1;
        Object3* now = nullptr;
        const auto placed = [&](const Tag& g) {
            Placed p;
            p.id = g.text("objectid");
            p.file = g.text("path");
            if (p.file.empty()) p.file = file;
            const std::string m = g.text("transform");
            Text n{m.data(), m.data() + m.size()};
            Transform w = kSame;
            size_t i = 0;
            for (; i < 12 && n.number(w[i]); ++i) {}
            if (i == 12) { for (size_t c = 9; c < 12; ++c) w[c] *= unit; p.at = w; }
            return p;
        };
        while (x.next(t)) {
            if (t.closes) { if (t.name == "object") now = nullptr; continue; }
            if (t.name == "vertex" && now) {
                Point p;
                if (!t.number("x", p[0]) || !t.number("y", p[1]) || !t.number("z", p[2])) { error = "The 3MF file is damaged."; return false; }
                for (double& v : p) v *= unit;
                if (!fine(p)) { error = "The 3MF file is damaged."; return false; }
                now->points.push_back(p);
            } else if (t.name == "triangle" && now) {
                double v[3];
                for (int k = 0; k < 3; ++k) if (!t.number(k == 0 ? "v1" : k == 1 ? "v2" : "v3", v[k]) || !(v[k] >= 0 && v[k] < double(now->points.size()))) { error = "The 3MF file is damaged."; return false; }
                if (now->corners.size() >= kMaxTriangles) { error = kTooMany; return false; }
                now->corners.push_back({std::uint32_t(v[0]), std::uint32_t(v[1]), std::uint32_t(v[2])});
            } else if (t.name == "model") {
                const std::string u = t.text("unit");
                unit = u == "micron" ? 1e-3 : u == "centimeter" ? 10 : u == "inch" ? 25.4 : u == "foot" ? 304.8 : u == "meter" ? 1000 : 1;
            } else if (t.name == "object" && !t.whole) {
                const std::string kind = t.text("type");
                now = &objects[file + "#" + t.text("id")];
                if (kind == "support" || kind == "other") now = nullptr;
            } else if (t.name == "component" && now) now->parts.push_back(placed(t));
            else if (t.name == "item" && main) items.push_back(placed(t));
        }
        return true;
    }
    bool collect(const Placed& p, const Transform& at, int depth, Welder& weld, std::string& error) const {
        const auto o = objects.find(p.file + "#" + p.id);
        if (o == objects.end()) return true;
        if (depth > 12) { error = "The 3MF file is damaged."; return false; }
        const Transform all = after(p.at, at);
        const double turn = all[0] * (all[4] * all[8] - all[5] * all[7]) - all[1] * (all[3] * all[8] - all[5] * all[6]) + all[2] * (all[3] * all[7] - all[4] * all[6]);
        for (const auto& t : o->second.corners) {
            Point q[3] = {moved(all, o->second.points[t[0]]), moved(all, o->second.points[t[1]]), moved(all, o->second.points[t[2]])};
            if (!fine(q[0]) || !fine(q[1]) || !fine(q[2])) { error = "The 3MF file is damaged."; return false; }
            if (turn < 0) std::swap(q[1], q[2]); // a mirrored one
            if (weld.to.corners.size() >= kMaxTriangles) { error = kTooMany; return false; }
            weld.triangle(q);
        }
        for (const auto& c : o->second.parts) if (!collect(c, all, depth + 1, weld, error)) return false;
        return true;
    }
};
bool parse3mf(const std::string& d, Triangles& out) {
    if (d.compare(0, 4, "PK\x03\x04") != 0) return false;
    const auto files = unzip(d, out.error);
    if (!out.error.empty()) return true;
    std::string main = "/3D/3dmodel.model";
    if (const auto r = files.find("/_rels/.rels"); r != files.end()) { // where the model is
        Xml x{r->second.data(), r->second.data() + r->second.size()};
        Tag t;
        while (x.next(t)) if (t.name == "Relationship" && t.text("Type").find("3dmodel") != std::string::npos) { main = t.text("Target"); if (main.empty() || main[0] != '/') main = "/" + main; }
    }
    if (!files.count(main)) { out.error = "There is no 3D model in this file."; return true; }
    Model3 m;
    for (const auto& [name, text] : files) if (name.size() > 6 && name.compare(name.size() - 6, 6, ".model") == 0 && !m.read(name, text, name == main, out.error)) return true;
    Triangles got;
    Welder weld{got, 1, {}};
    if (m.items.empty()) for (const auto& [key, o] : m.objects) if (!o.corners.empty()) m.items.push_back({key.substr(0, key.find('#')), key.substr(key.find('#') + 1), kSame});
    for (const auto& i : m.items) if (!m.collect(i, kSame, 0, weld, out.error)) return true;
    if (got.corners.empty()) out.error = "There is no 3D model in this file."; else out = std::move(got);
    return true;
}
} // namespace

Triangles parseTriangles(const std::string& data) {
    Triangles t;
    if (!parse3mf(data, t)) {
        if (!parseStl(data, t, 1)) parseObj(data, t, 1);
        // STL and OBJ do not tell their unit. Nobody prints what is smaller than a millimetre, so these are metres.
        double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
        for (const auto& p : t.points) for (size_t c = 0; c < 3; ++c) { lo[c] = std::min(lo[c], p[c]); hi[c] = std::max(hi[c], p[c]); }
        if (t.error.empty() && !t.points.empty() && std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}) < 1) {
            t = {};
            if (!parseStl(data, t, 1000)) parseObj(data, t, 1000);
            t.metres = true;
        }
    }
    if (!t.error.empty()) { t.points.clear(); t.corners.clear(); }
    return t;
}

} // namespace tabcad
