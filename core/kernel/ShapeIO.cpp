#include "ShapeIO.h"
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BinTools.hxx>
#include <Standard_Failure.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_Curve.hxx>
#include <Geom_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <sstream>
#include <stdexcept>

namespace tabcad {
namespace {
bool complete(const TopoDS_Shape& s) {
    if (s.IsNull()) return false;
    for (TopoDS_Iterator it(s); it.More(); it.Next())
        if (!complete(it.Value())) return false;
    return true;
}
// Damaged numbers can still form a shape, but one that crashes the display code or
// keeps it busy forever. Check what that code relies on.
bool sane(const TopoDS_Shape& s) {
    constexpr double kFar = 1e6; // 1 km
    const auto near = [](double v) { return std::abs(v) <= kFar; }; // false for NaN too
    const auto nearPoint = [&](const gp_Pnt& p) { return near(p.X()) && near(p.Y()) && near(p.Z()); };
    for (TopExp_Explorer v(s, TopAbs_VERTEX); v.More(); v.Next())
        if (!nearPoint(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())))) return false;
    for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next()) {
        const TopoDS_Face& face = TopoDS::Face(f.Current());
        const Handle(Geom_Surface) surface = BRep_Tool::Surface(face);
        if (surface.IsNull()) return false;
        for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
            const TopoDS_Edge& edge = TopoDS::Edge(e.Current());
            TopoDS_Vertex from, to;
            TopExp::Vertices(edge, from, to);
            if (from.IsNull() || to.IsNull()) return false;
            double a = 0, b = 0, a2 = 0, b2 = 0;
            const Handle(Geom2d_Curve) flat = BRep_Tool::CurveOnSurface(edge, face, a2, b2);
            if (flat.IsNull() || !near(a2) || !near(b2) || a2 >= b2) return false;
            const bool pole = BRep_Tool::Degenerated(edge);
            const Handle(Geom_Curve) curve = pole ? Handle(Geom_Curve)() : BRep_Tool::Curve(edge, a, b);
            if (!pole && (curve.IsNull() || !near(a) || !near(b) || a >= b)) return false;
            if (curve && curve->IsPeriodic() && b - a > curve->Period() * 1.001) return false;
            for (int i = 0; i <= 8; ++i) {
                const gp_Pnt2d uv = flat->Value(a2 + (b2 - a2) * i / 8);
                if (!near(uv.X()) || !near(uv.Y()) || !nearPoint(surface->Value(uv.X(), uv.Y()))) return false;
                if (curve && !nearPoint(curve->Value(a + (b - a) * i / 8))) return false;
            }
        }
    }
    return true;
}
TopoDS_Shape usable(const TopoDS_Shape& s) {
    return complete(s) && TopExp_Explorer(s, TopAbs_FACE).More() && sane(s) ? s : TopoDS_Shape();
}

// OpenCASCADE reads words into 255 byte buffers without checking their length, so a
// prepared file could overwrite the stack. This source refuses such words.
class SafeSource : public std::streambuf {
public:
    explicit SafeSource(const std::string& data) : m_data(data) {}

protected:
    int_type underflow() override { return m_at < m_data.size() ? traits_type::to_int_type(m_data[m_at]) : traits_type::eof(); }
    int_type uflow() override {
        const int_type c = underflow();
        if (traits_type::eq_int_type(c, traits_type::eof())) return c;
        ++m_at;
        m_word = std::strchr(" \n\r\t", c) && c ? 0 : m_word + 1;
        if (m_word > 200) throw std::runtime_error("damaged file");
        return c;
    }
    std::streamsize xsgetn(char* to, std::streamsize n) override {
        n = std::min<std::streamsize>(n, std::streamsize(m_data.size() - m_at));
        std::memcpy(to, m_data.data() + m_at, size_t(n));
        m_at += size_t(n);
        m_word = 0;
        return n;
    }
    int_type pbackfail(int_type) override { return m_at ? traits_type::to_int_type(m_data[--m_at]) : traits_type::eof(); }
    pos_type seekoff(off_type by, std::ios::seekdir from, std::ios::openmode) override {
        const off_type to = by + (from == std::ios::beg ? 0 : from == std::ios::cur ? off_type(m_at) : off_type(m_data.size()));
        if (to < 0 || to > off_type(m_data.size())) return pos_type(off_type(-1));
        m_at = size_t(to);
        m_word = 0;
        return pos_type(to);
    }
    pos_type seekpos(pos_type to, std::ios::openmode mode) override { return seekoff(off_type(to), std::ios::beg, mode); }

private:
    const std::string& m_data;
    size_t m_at = 0;
    int m_word = 0; // characters since the last space
};
// OpenCASCADE does not look at stream errors: after a damaged count it would keep
// "reading" the rest of the file for hours. An exception ends that at once.
void stopAtDamage(std::istream& in) { in.exceptions(std::ios::failbit | std::ios::badbit); }

// In a BREP text every shape is made of shapes that stand before it, and refers to them with numbers that count from the
// last one. OpenCASCADE takes a number that is not there yet as a shape without content, and crashes.
bool refersBack(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    const auto next = [&] { if (!std::getline(in, line)) return false; if (!line.empty() && line.back() == '\r') line.pop_back(); return true; };
    const auto count = [&](const char* name) { const size_t n = std::strlen(name); return line.compare(0, n, name) == 0 ? std::atoi(line.c_str() + n) : -1; };
    int places = 0, shapes = -1;
    while (shapes < 0) { if (!next()) return false; places = std::max(places, count("Locations ")); shapes = count("TShapes "); }
    const auto fits = [&](const std::string& list, int before) { // pairs of a shape and its place
        std::istringstream words(list);
        std::string shape, place;
        while (words >> shape && shape != "*") {
            const int n = std::atoi(shape.c_str() + 1);
            if (n > shapes || n < 1 || shapes - n + 1 > before) return false;
            if (words >> place; std::atoi(place.c_str()) < 0 || std::atoi(place.c_str()) > places) return false;
        }
        return true;
    };
    for (int i = 0; i < shapes; ++i) {
        do { if (!next()) return false; } while (line.size() != 7 || line.find_first_not_of("01") != std::string::npos); // seven switches end what the shape itself is
        std::string list;
        do { if (!next()) return false; list += line + " "; } while (line.find('*') == std::string::npos);
        if (!fits(list, i)) return false;
    }
    std::string last;
    while (next()) last += line + " ";
    return fits(last, shapes);
}
}

std::string shapeToBytes(const TopoDS_Shape& shape) {
    std::ostringstream out(std::ios::binary);
    BinTools::Write(shape, out, Standard_False, Standard_False, BinTools_FormatVersion_CURRENT);
    return out.good() ? out.str() : std::string();
}
TopoDS_Shape shapeFromBytes(const std::string& bytes) {
    try {
        SafeSource source(bytes);
        std::istream in(&source);
        stopAtDamage(in);
        TopoDS_Shape s;
        BinTools::Read(s, in);
        return usable(s);
    } catch (const Standard_Failure&) {
    } catch (const std::exception&) {
    }
    return {};
}
TopoDS_Shape shapeFromBrepText(const std::string& text) {
    try {
        if (!refersBack(text)) return {};
        SafeSource source(text);
        std::istream in(&source);
        stopAtDamage(in);
        TopoDS_Shape s;
        BRep_Builder b;
        BRepTools::Read(s, in, b);
        return usable(s);
    } catch (const Standard_Failure&) {
    } catch (const std::exception&) {
    }
    return {};
}
} // namespace tabcad
