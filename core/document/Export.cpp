#include "Export.h"
#include "core/document/FileFormats.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <zlib.h>

namespace tabcad {
namespace {
struct Indexed {
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<std::uint32_t, 3>> triangles;
};
struct PointHash {
    size_t operator()(const std::array<float, 3>& p) const {
        std::uint32_t b[3];
        std::memcpy(b, p.data(), sizeof b);
        return (size_t(b[0]) * 73856093u) ^ (size_t(b[1]) * 19349663u) ^ (size_t(b[2]) * 83492791u);
    }
};
// Triangles that touch share their points; the ones without an area are left out.
Indexed indexed(const Mesh& mesh) {
    Indexed r;
    std::unordered_map<std::array<float, 3>, std::uint32_t, PointHash> known;
    known.reserve(mesh.triangles.size() / 4);
    for (size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
        std::array<std::uint32_t, 3> t{};
        for (size_t k = 0; k < 3; ++k) {
            std::array<float, 3> p{};
            // a hundred thousandth of a millimetre: neighbours agree in spite of rounding
            for (size_t c = 0; c < 3; ++c) p[c] = float(std::round(double(mesh.triangles[i + k].p[c]) * 1e5) / 1e5) + 0.f;
            const auto [at, fresh] = known.try_emplace(p, std::uint32_t(r.points.size()));
            if (fresh) r.points.push_back(p);
            t[k] = at->second;
        }
        if (t[0] != t[1] && t[1] != t[2] && t[2] != t[0]) r.triangles.push_back(t);
    }
    return r;
}

void add(std::string& out, const char* format, double x, double y, double z) {
    char b[120];
    out.append(b, size_t(std::snprintf(b, sizeof b, format, x, y, z)));
}
std::string objBytes(const Indexed& m) {
    std::string o = "# TabCAD export, units: millimetres\no Body\n";
    o.reserve(m.points.size() * 36 + m.triangles.size() * 24);
    for (const auto& p : m.points) add(o, "v %.7g %.7g %.7g\n", p[0], p[1], p[2]);
    for (const auto& t : m.triangles) o += "f " + std::to_string(t[0] + 1) + ' ' + std::to_string(t[1] + 1) + ' ' + std::to_string(t[2] + 1) + '\n';
    return o;
}

template <class T> void put(std::string& b, T v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); }
struct Zip { // small files only; 3MF needs nothing more
    std::string data, directory;
    std::uint16_t count = 0;
    bool good = true;
    void add(const std::string& name, const std::string& content) {
        z_stream z{};
        if (content.size() > 0x7fffffffu || deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) { good = false; return; }
        std::string packed(deflateBound(&z, uLong(content.size())), '\0');
        z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(content.data()));
        z.avail_in = uInt(content.size());
        z.next_out = reinterpret_cast<Bytef*>(&packed[0]);
        z.avail_out = uInt(packed.size());
        good &= deflate(&z, Z_FINISH) == Z_STREAM_END;
        packed.resize(z.total_out);
        deflateEnd(&z);
        std::string head;
        put(head, std::uint16_t(20)); // version, flags, deflate, time and date (1 January 1980)
        put(head, std::uint16_t(0));
        put(head, std::uint16_t(8));
        put(head, std::uint16_t(0));
        put(head, std::uint16_t(33));
        put(head, std::uint32_t(crc32(0, reinterpret_cast<const Bytef*>(content.data()), uInt(content.size()))));
        put(head, std::uint32_t(packed.size()));
        put(head, std::uint32_t(content.size()));
        put(head, std::uint16_t(name.size()));
        put(head, std::uint16_t(0));
        const auto at = std::uint32_t(data.size());
        data += "PK\x03\x04" + head + name + packed;
        directory += std::string("PK\x01\x02") + '\x14' + '\0' + head;
        put(directory, std::uint16_t(0)); // comment, disk, attributes
        put(directory, std::uint16_t(0));
        put(directory, std::uint16_t(0));
        put(directory, std::uint32_t(0));
        put(directory, at);
        directory += name;
        ++count;
    }
    std::string finish() {
        const auto at = std::uint32_t(data.size());
        std::string end("PK\x05\x06\0\0\0\0", 8);
        put(end, count);
        put(end, count);
        put(end, std::uint32_t(directory.size()));
        put(end, at);
        put(end, std::uint16_t(0));
        return good ? data + directory + end : std::string();
    }
};
std::string threeMfBytes(const Indexed& m) {
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
                    "<metadata name=\"Application\">TabCAD</metadata>\n<resources><object id=\"1\" type=\"model\"><mesh>\n<vertices>\n";
    x.reserve(m.points.size() * 56 + m.triangles.size() * 48);
    for (const auto& p : m.points) add(x, "<vertex x=\"%.7g\" y=\"%.7g\" z=\"%.7g\"/>\n", p[0], p[1], p[2]);
    x += "</vertices>\n<triangles>\n";
    for (const auto& t : m.triangles) x += "<triangle v1=\"" + std::to_string(t[0]) + "\" v2=\"" + std::to_string(t[1]) + "\" v3=\"" + std::to_string(t[2]) + "\"/>\n";
    x += "</triangles>\n</mesh></object></resources>\n<build><item objectid=\"1\"/></build>\n</model>\n";
    Zip zip;
    zip.add("[Content_Types].xml", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                                   "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                                   "<Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/></Types>\n");
    zip.add("_rels/.rels", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                           "<Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>\n");
    zip.add("3D/3dmodel.model", x);
    return zip.finish();
}
} // namespace

// Finer than a printer can print would only make the file large.
std::shared_ptr<const Mesh> meshFor(const TopoDS_Shape& shape, Quality quality) {
    switch (quality) {
    case Quality::Coarse: return buildMesh(shape, 0.3, 0.6);
    case Quality::Fine: return buildMesh(shape, 0.02, 0.2);
    default: return buildMesh(shape, 0.1, 0.35);
    }
}

PrintCheck checkForPrint(const Mesh& mesh) {
    PrintCheck c;
    const Indexed m = indexed(mesh);
    c.triangles = int(m.triangles.size());
    for (int k = 0; k < 3; ++k) c.size[k] = double(mesh.max[k]) - double(mesh.min[k]);
    // Every side of a triangle needs one neighbour that runs the other way.
    std::vector<std::uint64_t> sides;
    sides.reserve(m.triangles.size() * 3);
    for (const auto& t : m.triangles) {
        for (size_t k = 0; k < 3; ++k) sides.push_back(std::uint64_t(t[k]) << 32 | t[(k + 1) % 3]);
        const auto &a = m.points[t[0]], &b = m.points[t[1]], &d = m.points[t[2]];
        c.volume += (double(a[0]) * (double(b[1]) * d[2] - double(b[2]) * d[1]) - double(a[1]) * (double(b[0]) * d[2] - double(b[2]) * d[0]) + double(a[2]) * (double(b[0]) * d[1] - double(b[1]) * d[0])) / 6;
    }
    std::sort(sides.begin(), sides.end());
    for (size_t i = 0; i < sides.size();) {
        const std::uint64_t s = sides[i];
        size_t n = 0;
        while (i < sides.size() && sides[i] == s) { ++i; ++n; }
        const auto back = std::equal_range(sides.begin(), sides.end(), s << 32 | s >> 32);
        const auto others = size_t(back.second - back.first);
        if (n > others) c.open += int(n - others);
    }
    return c;
}

std::string meshBytes(const Mesh& mesh, MeshFormat format) {
    if (mesh.triangles.empty()) return {};
    if (format == MeshFormat::Stl) return stlBytes(mesh);
    const Indexed m = indexed(mesh);
    return format == MeshFormat::Obj ? objBytes(m) : threeMfBytes(m);
}

} // namespace tabcad
