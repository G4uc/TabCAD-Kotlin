#include "Taper.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <GProp_GProps.hxx>
#include <GeomConvert.hxx>
#include <GeomFill.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Precision.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array2OfReal.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <cmath>
#include <functional>
#include <gp_Circ.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
Dot unit(Dot d) { const double l = size(d); return l > 1e-12 ? d * (1 / l) : Dot{1, 0}; }
Dot right(Dot d) { return {d.y, -d.x}; }

struct Side { // a piece of the outline; the material is on its left
    CurveKind kind = CurveKind::Line;
    Dot a, b, c;
    double r = 0;
    bool left = true; // an arc that runs counter-clockwise
    bool gone = false; // it is only a point, at a and b
    std::string name;
    Dot way(Dot at) const { // the direction in which it runs there
        if (kind == CurveKind::Line) return unit(b - a);
        const Dot u = unit(at - c);
        return left ? Dot{-u.y, u.x} : Dot{u.y, -u.x};
    }
    double from() const { return std::atan2(a.y - c.y, a.x - c.x); }
    double sweep() const { // always positive
        if (kind == CurveKind::Circle) return 2 * kPi;
        const double w = std::remainder(std::atan2(b.y - c.y, b.x - c.x) - from(), 2 * kPi), v = left ? w : -w;
        return v <= 0 ? v + 2 * kPi : v;
    }
    Dot at(double f) const {
        if (kind == CurveKind::Line) return a + (b - a) * f;
        const double u = from() + (left ? 1 : -1) * sweep() * f;
        return {c.x + r * std::cos(u), c.y + r * std::sin(u)};
    }
};
using Outline = std::vector<Side>;

Side reversed(Side s) { std::swap(s.a, s.b); s.left = !s.left; return s; }
double areaOf(const Outline& o) {
    double sum = 0;
    for (const auto& s : o) { const int n = s.kind == CurveKind::Line ? 1 : 32; for (int i = 0; i < n; ++i) sum += cross(s.at(double(i) / n), s.at(double(i + 1) / n)) / 2; }
    return sum;
}

// Any other curve as arcs that go on smoothly into each other, no farther than two thousandths of a millimetre away
void arcsOf(const BRepAdaptor_Curve& c, const gp_Ax3& frame, const std::string& name, Outline& out) {
    const auto at = [&](double u, Dot& way) {
        gp_Pnt p;
        gp_Vec v;
        c.D1(u, p, v);
        way = unit({v.Dot(gp_Vec(frame.XDirection())), v.Dot(gp_Vec(frame.YDirection()))});
        return flat(frame, p);
    };
    const auto arc = [&](Dot p, Dot way, Dot q) { // from p in this direction to q
        Side s;
        s.a = p;
        s.b = q;
        s.name = name;
        const Dot d = q - p, n{-way.y, way.x};
        const double k = 2 * dot(n, d);
        if (std::abs(k) < 1e-9 * size(d)) return s;
        const double r = dot(d, d) / k;
        s.kind = CurveKind::Arc;
        s.c = p + n * r;
        s.r = std::abs(r);
        s.left = r > 0;
        return s;
    };
    const auto off = [&](const Side& s, Dot x) { return s.kind == CurveKind::Line ? std::abs(cross(unit(s.b - s.a), x - s.a)) : std::abs(size(x - s.c) - s.r); };
    const std::function<void(double, double, int)> cover = [&](double u, double v, int depth) {
        Dot s, t, w;
        const Dot p = at(u, s), q = at(v, t), d = q - p, both = s + t;
        const double k = 2 * (1 - dot(s, t)), b = dot(d, both);
        const double l = k > 1e-9 ? (std::sqrt(b * b + k * dot(d, d)) - b) / k : dot(d, d) / std::max(2 * b, 1e-12);
        const Dot m = (p + q + (s - t) * l) * 0.5;
        const Side first = arc(p, s, m);
        Side last = arc(q, t * -1, m);
        last = reversed(last);
        bool fine = dot(s, t) > 0.5;
        for (double f : {.125, .25, .375, .5, .625, .75, .875}) { const Dot x = at(u + (v - u) * f, w); fine = fine && std::min(off(first, x), off(last, x)) < 2e-3; }
        if (!fine && depth < 14) { cover(u, (u + v) / 2, depth + 1); cover((u + v) / 2, v, depth + 1); return; }
        out.push_back(first);
        out.push_back(last);
    };
    std::vector<double> cuts{c.FirstParameter()};
    if (c.GetType() == GeomAbs_BSplineCurve) { const auto b = c.BSpline(); for (int i = 1; i <= b->NbKnots(); ++i) if (b->Knot(i) > cuts.back() + 1e-9 && b->Knot(i) < c.LastParameter() - 1e-9) cuts.push_back(b->Knot(i)); }
    cuts.push_back(c.LastParameter());
    for (size_t i = 0; i + 1 < cuts.size(); ++i) for (int k = 0; k < 2; ++k) { const double w = (cuts[i + 1] - cuts[i]) / 2; cover(cuts[i] + w * k, cuts[i] + w * (k + 1), 0); }
}

bool outlineOf(const TopoDS_Wire& wire, const ProfileFace& profile, const gp_Ax3& frame, Outline& out, size_t& used) {
    for (BRepTools_WireExplorer e(wire, TopoDS::Face(profile.face)); e.More(); e.Next()) {
        const BRepAdaptor_Curve c(e.Current());
        Side s;
        ++used;
        for (const auto& [edge, name] : profile.edges) if (edge.IsSame(e.Current())) s.name = name;
        const double u = c.FirstParameter(), v = c.LastParameter();
        s.a = flat(frame, c.Value(u));
        s.b = flat(frame, c.Value(v));
        if (c.GetType() == GeomAbs_Circle) {
            s.c = flat(frame, c.Circle().Location());
            s.r = c.Circle().Radius();
            s.left = c.Circle().Axis().Direction().Dot(frame.Direction()) > 0;
            s.kind = v - u > 2 * kPi - 1e-9 ? CurveKind::Circle : CurveKind::Arc;
        } else if (c.GetType() == GeomAbs_Ellipse || c.GetType() == GeomAbs_BSplineCurve) {
            Outline arcs;
            arcsOf(c, frame, s.name, arcs);
            if (e.Current().Orientation() == TopAbs_REVERSED) { std::reverse(arcs.begin(), arcs.end()); for (auto& a : arcs) a = reversed(a); }
            out.insert(out.end(), arcs.begin(), arcs.end());
            continue;
        } else if (c.GetType() != GeomAbs_Line) return false;
        out.push_back(e.Current().Orientation() == TopAbs_REVERSED ? reversed(s) : s);
    }
    return !out.empty() && (out.size() > 1 || out[0].kind == CurveKind::Circle);
}

// The outline farther out by `grow`; `sharp` tells at which starts of pieces there is a corner.
// A piece that is too small for it, such as a tight round, ends in the point where its neighbours meet.
bool grown(const Outline& in, double grow, Outline& out, std::vector<char>& sharp) {
    const size_t n = in.size();
    out = in;
    sharp.assign(n, 0);
    if (n == 1) {
        if ((out[0].r += out[0].left ? grow : -grow) < 1e-3) return false;
        out[0].a = out[0].b = in[0].c + unit(in[0].a - in[0].c) * out[0].r;
        return true;
    }
    for (auto& s : out) if (s.kind != CurveKind::Line) { s.r += s.left ? grow : -grow; s.gone = s.r < 1e-3; }
    const auto off = [&](const Side& s, Dot x, Dot& slope) { // how far outside of the moved piece x is
        if (s.kind == CurveKind::Line) { slope = right(unit(s.b - s.a)); return dot(x - s.a, slope) - grow; }
        slope = unit(x - s.c) * (s.left ? 1 : -1);
        return (size(x - s.c) - s.r) * (s.left ? 1 : -1) - grow;
    };
    for (size_t left = n + 1; left > 0; --left) { // every round at least one more goes, or it is done
        std::vector<size_t> stay;
        for (size_t i = 0; i < n; ++i) if (!out[i].gone) stay.push_back(i);
        if (stay.size() < 2) return false;
        for (size_t k = 0; k < stay.size(); ++k) {
            const size_t i = stay[k], before = stay[(k + stay.size() - 1) % stay.size()];
            const Side &p = in[before], &q = in[i];
            const bool next = (before + 1) % n == i;
            const Dot at = next ? q.a : (p.b + q.a) * 0.5, u = p.way(p.b), v = q.way(q.a);
            const double both = 1 + dot(u, v), bend = std::abs(cross(u, v));
            if (both < 0.02) return false; // it turns back
            Dot to = at + (right(u) + right(v)) * (grow / both);
            const bool lines = p.kind == CurveKind::Line && q.kind == CurveKind::Line, corner = !next || (bend > 1e-5 && !lines);
            if (!next && bend < 1e-3) return false;
            if (corner && (!next || bend > 0.05)) { // where the two really meet
                const Dot first = to;
                for (int step = 0; step < 30; ++step) {
                    Dot f, g;
                    const double a = off(p, to, f), b = off(q, to, g), d = cross(f, g);
                    if (std::abs(d) < 1e-6) return false;
                    const Dot by{(a * g.y - b * f.y) / d, (b * f.x - a * g.x) / d};
                    to = to - by;
                    if (size(by) < 1e-12) break;
                }
                if (!(size(to - first) < 2 * std::abs(grow) + size(p.b - q.a))) return false;
            }
            for (size_t j = (before + 1) % n; ; j = (j + 1) % n) { // the pieces between them end here
                sharp[j] = corner;
                out[j].a = to;
                if (j == i) break;
                out[j].b = to;
            }
            out[before].b = to;
        }
        bool fits = true;
        for (size_t i : stay) { // nothing may turn around
            const Side &s = in[i], &t = out[i];
            if (s.kind == CurveKind::Line ? dot(t.b - t.a, s.b - s.a) > 1e-6 * size(s.b - s.a) : std::abs(t.sweep() - s.sweep()) < 2 && t.sweep() * t.r > 1e-6) continue;
            out[i].gone = true;
            fits = false;
        }
        if (fits) return true;
    }
    return false;
}

// Two outlines that touch or cross would close other areas than one with its holes.
bool apart(const std::vector<Outline>& all) {
    Sketch s;
    for (const auto& whole : all) {
        Outline o;
        for (const auto& k : whole) if (!k.gone) o.push_back(k);
        std::vector<int> p;
        for (const auto& k : o) if (k.kind != CurveKind::Circle) p.push_back(s.addPoint(k.a));
        for (size_t i = 0; i < o.size(); ++i) {
            const auto& k = o[i];
            if (k.kind == CurveKind::Circle) { s.addCircle(s.addPoint(k.c), k.r); continue; }
            const int from = p[i], to = p[(i + 1) % p.size()];
            if (k.kind == CurveKind::Line) s.addLine(from, to);
            else { const int c = s.addPoint(k.c); if (k.left) s.addArc(c, from, to); else s.addArc(c, to, from); }
        }
    }
    const auto regions = findRegions(s);
    return regions.size() == all.size() && std::any_of(regions.begin(), regions.end(), [&](const Region& r) { return r.holes.size() + 1 == all.size(); });
}
} // namespace

Tapered taperedPrism(const ProfileFace& profile, const gp_Dir& way, double length, double grow) {
    Tapered out;
    const TopoDS_Face base = TopoDS::Face(profile.face);
    const gp_Pnt middle = BRepAdaptor_Curve(TopoDS::Edge(TopExp_Explorer(base, TopAbs_EDGE).Current())).Value(0);
    const gp_Ax3 low(middle, way), high(middle.Translated(gp_Vec(way) * length), way, low.XDirection());
    std::vector<Outline> bottom, top;
    const TopoDS_Wire outer = BRepTools::OuterWire(base);
    for (TopExp_Explorer w(base, TopAbs_WIRE); w.More(); w.Next()) {
        Outline o;
        size_t edges = 0, used = 0;
        if (!outlineOf(TopoDS::Wire(w.Current()), profile, low, o, used)) return out;
        for (TopExp_Explorer e(w.Current(), TopAbs_EDGE); e.More(); e.Next()) ++edges;
        if (edges != used) { out.known = true; return out; } // it goes twice through a point
        const bool isOuter = w.Current().IsSame(outer);
        if ((areaOf(o) > 0) != isOuter) { std::reverse(o.begin(), o.end()); for (auto& s : o) s = reversed(s); }
        if (isOuter) bottom.insert(bottom.begin(), std::move(o)); else bottom.push_back(std::move(o));
    }
    out.known = out.exact = true;
    std::vector<std::vector<char>> sharp(bottom.size());
    bool fits = true;
    for (size_t k = 0; k < bottom.size(); ++k) {
        const auto& o = bottom[k];
        for (size_t i = 0; i < o.size() && o.size() > 1; ++i) {
            const Side& p = o[(i + o.size() - 1) % o.size()];
            const bool line = p.kind == CurveKind::Line, other = o[i].kind == CurveKind::Line;
            if (line && other) continue;
            const double bend = std::abs(cross(p.way(o[i].a), o[i].way(o[i].a)));
            if (bend > 1e-5) out.exact = false;
            if (bend < 0.1 || (!line && !other)) out.hard = true;
        }
        top.emplace_back();
        fits = grown(o, grow, top.back(), sharp[k]) && fits;
        if (std::any_of(top.back().begin(), top.back().end(), [](const Side& s) { return s.gone; })) out.exact = false;
    }
    if (!fits || !apart(bottom) || !apart(top)) return out;

    BRepBuilderAPI_Sewing sew(1e-5);
    const auto curve = [&](const Side& s, const gp_Ax3& frame) -> Handle(Geom_Curve) {
        const gp_Pnt a = place(frame, s.a), b = place(frame, s.b);
        if (s.kind == CurveKind::Line) return new Geom_TrimmedCurve(new Geom_Line(a, gp_Dir(gp_Vec(a, b))), 0, a.Distance(b));
        const gp_Dir up = s.left ? frame.Direction() : frame.Direction().Reversed();
        // Through both ends exactly, also when they are only nearly on the circle
        Dot c = s.c;
        double r = s.r;
        if (s.kind == CurveKind::Arc) {
            const Dot m = s.at(0.5), u = m - s.a, v = s.b - s.a;
            const double d = 2 * cross(u, v);
            if (std::abs(d) < 1e-9 * dot(v, v)) return new Geom_TrimmedCurve(new Geom_Line(a, gp_Dir(gp_Vec(a, b))), 0, a.Distance(b));
            c = s.a + Dot{v.y * dot(u, u) - u.y * dot(v, v), u.x * dot(v, v) - v.x * dot(u, u)} * (1 / d);
            r = size(s.a - c);
        }
        const gp_Pnt centre = place(frame, c);
        const Handle(Geom_Circle) circle = new Geom_Circle(gp_Ax2(centre, up, gp_Dir(gp_Vec(centre, a))), r);
        if (s.kind == CurveKind::Circle) return circle;
        Side t = s;
        t.c = c;
        return new Geom_TrimmedCurve(circle, 0, t.sweep());
    };
    const auto cap = [&](const std::vector<Outline>& all, const gp_Ax3& frame, const char* name) {
        const auto wire = [&](const Outline& o) { BRepBuilderAPI_MakeWire w; for (const auto& s : o) if (!s.gone) w.Add(BRepBuilderAPI_MakeEdge(curve(s, frame)).Edge()); return w.Wire(); };
        BRepBuilderAPI_MakeFace face(gp_Pln(frame), wire(all[0]), Standard_True);
        for (size_t i = 1; i < all.size(); ++i) face.Add(wire(all[i]));
        out.names.push_back({face.Face(), name});
    };
    cap(bottom, low, "start");
    cap(top, high, "end");
    for (size_t k = 0; k < bottom.size(); ++k) for (size_t i = 0; i < bottom[k].size(); ++i) {
        const Side &s = bottom[k][i], &t = top[k][i];
        const bool corner = sharp[k][i] || sharp[k][(i + 1) % sharp[k].size()];
        TopoDS_Face face;
        if (t.gone) { // straight lines from everywhere on the piece to the point
            const Handle(Geom_BSplineCurve) from = GeomConvert::CurveToBSplineCurve(curve(s, low));
            const gp_Pnt to = place(high, t.a);
            TColgp_Array2OfPnt poles(1, from->NbPoles(), 1, 2);
            TColStd_Array2OfReal weights(1, from->NbPoles(), 1, 2);
            for (int p = 1; p <= from->NbPoles(); ++p) { poles(p, 1) = from->Pole(p); poles(p, 2) = to; weights(p, 1) = weights(p, 2) = from->Weight(p); }
            TColStd_Array1OfReal knots(1, 2);
            knots(1) = 0; knots(2) = 1;
            TColStd_Array1OfInteger times(1, 2);
            times(1) = times(2) = 2;
            face = BRepBuilderAPI_MakeFace(new Geom_BSplineSurface(poles, weights, from->Knots(), knots, from->Multiplicities(), times, from->Degree(), 1), Precision::Confusion());
        } else if (s.kind == CurveKind::Line) {
            BRepBuilderAPI_MakePolygon edge(place(low, s.a), place(low, s.b), place(high, t.b), place(high, t.a), Standard_True);
            if (BRepBuilderAPI_MakeFace flat(edge.Wire(), Standard_True); flat.IsDone()) face = flat;
            else face = BRepBuilderAPI_MakeFace(GeomFill::Surface(curve(s, low), curve(t, high)), Precision::Confusion());
        } else if (!corner) {
            const double angle = std::atan2(t.r - s.r, length), from = s.left ? s.from() : s.from() - s.sweep();
            const Handle(Geom_ConicalSurface) cone = new Geom_ConicalSurface(gp_Ax3(place(low, s.c), way, low.XDirection()), angle, s.r);
            const double start = s.kind == CurveKind::Circle ? s.from() : from;
            face = BRepBuilderAPI_MakeFace(cone, start, start + s.sweep(), 0, length / std::cos(angle), Precision::Confusion());
        } else {
            const Handle(Geom_Surface) ruled = GeomFill::Surface(curve(s, low), curve(t, high));
            face = BRepBuilderAPI_MakeFace(ruled, Precision::Confusion());
        }
        out.names.push_back({face, s.name});
    }
    for (const auto& f : out.names) { if (f.first.IsNull()) return out; sew.Add(f.first); }
    sew.Perform();
    TopExp_Explorer shell(sew.SewedShape(), TopAbs_SHELL);
    if (!shell.More() || sew.NbFreeEdges()) return out;
    TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shell.Current()));
    BRepLib::OrientClosedSolid(solid);
    for (auto& f : out.names) if (sew.IsModified(f.first)) f.first = sew.Modified(f.first);
    // Its cross-section goes from one end to the other, so the volume has to be between them.
    const auto areaOf = [](const TopoDS_Shape& f) { GProp_GProps p; BRepGProp::SurfaceProperties(f, p); return std::abs(p.Mass()); };
    const double a = areaOf(out.names[0].first) * length, b = areaOf(out.names[1].first) * length, volume = std::abs(volumeOf(solid));
    if (volume < std::min(a, b) * 0.999 || volume > std::max(a, b) * 1.001) return out;
    out.shape = solid;
    return out;
}

} // namespace tabcad
