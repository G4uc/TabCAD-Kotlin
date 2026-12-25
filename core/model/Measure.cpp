#include "Measure.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>
#include <optional>

namespace tabcad {
namespace {
constexpr double kDegrees = 180 / 3.14159265358979323846;

std::string text(double v, const char* unit) {
    char b[64];
    std::snprintf(b, sizeof b, "%.3f", std::abs(v) < 5e-4 ? 0. : v);
    std::string s = b;
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.') s.pop_back();
    return s + unit;
}
std::string mm(double v) { return text(v, " mm"); }

double lengthOf(const TopoDS_Edge& e) {
    const BRepAdaptor_Curve c(e);
    return GCPnts_AbscissaPoint::Length(c, 1e-6);
}
bool endless(const TopoDS_Shape& s) {
    if (s.ShapeType() == TopAbs_EDGE) { const BRepAdaptor_Curve c(TopoDS::Edge(s)); return c.GetType() == GeomAbs_Line && c.LastParameter() - c.FirstParameter() > 1.9 * kEndless; }
    if (s.ShapeType() != TopAbs_FACE) return false;
    const BRepAdaptor_Surface f(TopoDS::Face(s));
    return f.GetType() == GeomAbs_Plane && f.LastUParameter() - f.FirstUParameter() > 1.9 * kEndless;
}
double areaOf(const TopoDS_Face& f) {
    GProp_GProps p;
    BRepGProp::SurfaceProperties(f, p);
    return std::abs(p.Mass());
}
double outlineOf(const TopoDS_Face& f) {
    double sum = 0;
    for (TopExp_Explorer e(f, TopAbs_EDGE); e.More(); e.Next())
        if (const auto& edge = TopoDS::Edge(e.Current()); !BRep_Tool::Degenerated(edge) && !BRep_Tool::IsClosed(edge, f)) sum += lengthOf(edge);
    return sum;
}

// What an item has in common with others of its kind
struct Traits {
    std::optional<gp_Lin> line;  // a straight edge
    std::optional<gp_Pln> plane; // a flat face
    std::optional<gp_Lin> axis;  // of a round face or edge, through its centre
    std::optional<gp_Pnt> point;
    bool round = false;          // a circle or arc: `axis` starts at its centre
};
Traits look(const TopoDS_Shape& s) {
    Traits t;
    if (s.ShapeType() == TopAbs_VERTEX) t.point = BRep_Tool::Pnt(TopoDS::Vertex(s));
    else if (s.ShapeType() == TopAbs_EDGE) {
        const BRepAdaptor_Curve c(TopoDS::Edge(s));
        if (c.GetType() == GeomAbs_Line) t.line = endless(s) ? c.Line() : gp_Lin(c.Value(c.FirstParameter()), c.Line().Direction());
        if (c.GetType() == GeomAbs_Circle) { t.axis = gp_Lin(c.Circle().Location(), c.Circle().Axis().Direction()); t.round = true; }
    } else {
        const BRepAdaptor_Surface f(TopoDS::Face(s));
        if (f.GetType() == GeomAbs_Plane) t.plane = f.Plane();
        if (f.GetType() == GeomAbs_Cylinder) t.axis = gp_Lin(f.Cylinder().Axis());
        if (f.GetType() == GeomAbs_Cone) t.axis = gp_Lin(f.Cone().Axis());
        if (f.GetType() == GeomAbs_Torus) t.axis = gp_Lin(f.Torus().Axis());
    }
    return t;
}

// The circle that is the whole outline, if there is one
std::optional<gp_Circ> roundBy(const TopoDS_Wire& w) {
    std::optional<gp_Circ> all;
    double angle = 0;
    for (TopExp_Explorer e(w, TopAbs_EDGE); e.More(); e.Next()) {
        const BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
        if (c.GetType() != GeomAbs_Circle) return {};
        if (all && (all->Location().Distance(c.Circle().Location()) > 1e-6 || std::abs(all->Radius() - c.Circle().Radius()) > 1e-6)) return {};
        all = c.Circle();
        angle += c.LastParameter() - c.FirstParameter();
    }
    return std::abs(angle * kDegrees - 360) < 1e-6 ? all : std::nullopt;
}

void describe(const TopoDS_Shape& s, const std::string& number, Measured& out) {
    const auto title = [&](const char* kind) { out.rows.push_back({number + kind, ""}); };
    if (s.ShapeType() == TopAbs_VERTEX) {
        const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(s));
        title("Point");
        out.rows.insert(out.rows.end(), {{"X", mm(p.X())}, {"Y", mm(p.Y())}, {"Z", mm(p.Z())}});
        return;
    }
    if (s.ShapeType() == TopAbs_EDGE) {
        const BRepAdaptor_Curve c(TopoDS::Edge(s));
        if (endless(s)) return title("Axis");
        const double angle = (c.LastParameter() - c.FirstParameter()) * kDegrees;
        const bool circle = c.GetType() == GeomAbs_Circle, whole = circle && angle > 360 - 1e-6;
        title(c.GetType() == GeomAbs_Line ? "Straight edge" : whole ? "Circle" : circle ? "Arc" : "Edge");
        out.rows.push_back({"Length", mm(lengthOf(TopoDS::Edge(s)))});
        if (circle) out.rows.insert(out.rows.end(), {{"Diameter", mm(2 * c.Circle().Radius())}, {"Radius", mm(c.Circle().Radius())}});
        if (circle && !whole) out.rows.push_back({"Angle", text(angle, "°")});
        return;
    }
    const TopoDS_Face face = TopoDS::Face(s);
    const BRepAdaptor_Surface f(face);
    const auto kind = f.GetType();
    if (endless(s)) return title("Plane");
    if (kind == GeomAbs_Plane) {
        const TopoDS_Wire outline = BRepTools::OuterWire(face);
        if (const auto round = outline.IsNull() ? std::nullopt : roundBy(outline)) {
            std::vector<TopoDS_Wire> holes;
            for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next()) if (!w.Current().IsSame(outline)) holes.push_back(TopoDS::Wire(w.Current()));
            const auto hole = holes.size() == 1 ? roundBy(holes[0]) : std::nullopt;
            const bool ring = hole && hole->Location().Distance(round->Location()) < 1e-6;
            title(ring ? "Ring" : "Circle");
            out.rows.insert(out.rows.end(), {{"Area", text(areaOf(face), " mm²")}, {"Radius", mm(round->Radius())}, {"Diameter", mm(2 * round->Radius())}});
            if (ring) out.rows.insert(out.rows.end(), {{"Inner radius", mm(hole->Radius())}, {"Inner diameter", mm(2 * hole->Radius())}});
            return;
        }
    }
    title(kind == GeomAbs_Plane ? "Flat face" : kind == GeomAbs_Cylinder ? "Round face" : kind == GeomAbs_Cone ? "Conical face" : kind == GeomAbs_Sphere ? "Spherical face" : "Face");
    out.rows.insert(out.rows.end(), {{"Area", text(areaOf(face), " mm²")}, {"Perimeter", mm(outlineOf(face))}});
    const double r = kind == GeomAbs_Cylinder ? f.Cylinder().Radius() : kind == GeomAbs_Sphere ? f.Sphere().Radius() : kind == GeomAbs_Torus ? f.Torus().MinorRadius() : 0;
    if (r > 0 && kind != GeomAbs_Torus) out.rows.push_back({"Diameter", mm(2 * r)});
    if (r > 0) out.rows.push_back({"Radius", mm(r)});
    if (kind == GeomAbs_Cone) out.rows.push_back({"Cone angle", text(2 * std::abs(f.Cone().SemiAngle()) * kDegrees, "°")});
}

void between(const TopoDS_Shape& a, const TopoDS_Shape& b, Measured& out) {
    const Traits s = look(a), t = look(b);
    out.rows.push_back({"Between them", ""});
    const auto foot = [](const gp_Lin& l, const gp_Pnt& p) { return l.Location().Translated(gp_Vec(l.Direction()) * gp_Vec(l.Location(), p).Dot(gp_Vec(l.Direction()))); };
    const auto down = [](const gp_Pln& l, const gp_Pnt& p) { return p.Translated(gp_Vec(l.Axis().Direction()) * -gp_Vec(l.Location(), p).Dot(gp_Vec(l.Axis().Direction()))); };
    const BRepExtrema_DistShapeShape gap(a, b);
    double distance = -1;
    if (gap.IsDone() && gap.NbSolution() > 0) {
        gp_Pnt p = gap.PointOnShape1(1), q = gap.PointOnShape2(1);
        distance = gap.Value();
        if (endless(a) && endless(b) && distance > 1e-6) { // parallel, or lines that pass each other: show it where the part is
            if (s.plane && t.plane) { p = s.plane->Location(); q = down(*t.plane, p); }
            else if (s.plane || t.plane) { const auto &l = s.plane ? t : s; const gp_Pnt on = l.line->Location(); p = on; q = down(s.plane ? *s.plane : *t.plane, on); }
            else if (s.line->Direction().IsParallel(t.line->Direction(), 1e-7)) { p = s.line->Location(); q = foot(*t.line, p); }
        }
        out.rows.push_back({"Distance", mm(distance)});
        if (distance > 1e-6) {
            out.lines.push_back({p, q});
            const gp_Vec d(p, q);
            if (std::max({std::abs(d.X()), std::abs(d.Y()), std::abs(d.Z())}) < distance - 1e-6) // else it runs along an axis
                out.rows.insert(out.rows.end(), {{"Along X", mm(std::abs(d.X()))}, {"Along Y", mm(std::abs(d.Y()))}, {"Along Z", mm(std::abs(d.Z()))}});
        }
    }
    const auto other = [&](const char* label, double v, const gp_Pnt& p, const gp_Pnt& q) {
        if (std::abs(v - distance) < 1e-6) return;
        out.rows.push_back({label, mm(v)});
        if (v > 1e-6) out.lines.push_back({p, q});
    };
    const double tiny = 1e-7;
    if (s.plane && t.plane && s.plane->Axis().Direction().IsParallel(t.plane->Axis().Direction(), tiny)) {
        const gp_Pnt p = gap.IsDone() && gap.NbSolution() ? gap.PointOnShape1(1) : s.plane->Location(), q = down(*t.plane, p);
        other("Between planes", p.Distance(q), p, q);
    }
    if (s.axis && t.axis) {
        const gp_Pnt p = s.axis->Location(), q = t.axis->Location();
        if (s.round && t.round) other("Between centers", p.Distance(q), p, q);
        else if (s.axis->Direction().IsParallel(t.axis->Direction(), tiny)) other("Between axes", p.Distance(foot(*t.axis, p)), p, foot(*t.axis, p));
    } else if (s.axis || t.axis) {
        const Traits &round = s.axis ? s : t, &with = s.axis ? t : s;
        const gp_Pnt c = round.axis->Location();
        const char* label = round.round ? "From the center" : "From the axis";
        if (with.point) { const gp_Pnt q = round.round ? c : foot(*round.axis, *with.point); other(label, with.point->Distance(q), *with.point, q); }
        if (with.line && (round.round || with.line->Direction().IsParallel(round.axis->Direction(), tiny))) other(label, c.Distance(foot(*with.line, c)), c, foot(*with.line, c));
        if (with.plane && (round.round || with.plane->Axis().Direction().IsNormal(round.axis->Direction(), tiny))) other(label, c.Distance(down(*with.plane, c)), c, down(*with.plane, c));
    }
    // Angles: a flat face counts by its normal, everything round by its axis
    const auto way = [](const Traits& x) -> std::optional<gp_Dir> { if (x.line) return x.line->Direction(); if (x.plane) return x.plane->Axis().Direction(); if (x.axis && !x.round) return x.axis->Direction(); return {}; };
    if (const auto u = way(s), v = way(t); u && v) {
        double angle = u->Angle(*v) * kDegrees;
        if (angle > 90) angle = 180 - angle;
        if (bool(s.plane) != bool(t.plane)) angle = 90 - angle;
        const bool plain = angle < 5e-4 || angle > 90 - 5e-4;
        out.rows.push_back({"Angle", text(angle, "°") + (plain ? "" : " / " + text(180 - angle, "°"))});
    }
}
} // namespace

Measured measure(const std::vector<TopoDS_Shape>& items) {
    Measured out;
    try {
        if (items.size() > 2) {
            double length = 0, area = 0;
            int edges = 0, faces = 0;
            for (const auto& s : items) {
                if (endless(s)) continue;
                if (s.ShapeType() == TopAbs_EDGE) { length += lengthOf(TopoDS::Edge(s)); ++edges; }
                if (s.ShapeType() == TopAbs_FACE) { area += areaOf(TopoDS::Face(s)); ++faces; }
            }
            out.rows.push_back({std::to_string(items.size()) + " items", ""});
            if (edges) out.rows.push_back({edges == 1 ? "Length" : "Total length", mm(length)});
            if (faces) out.rows.push_back({faces == 1 ? "Area" : "Total area", text(area, " mm²")});
            return out;
        }
        for (size_t i = 0; i < items.size(); ++i) describe(items[i], items.size() > 1 ? std::to_string(i + 1) + ": " : "", out);
        if (items.size() == 2) between(items[0], items[1], out);
    } catch (const Standard_Failure&) {
        out.rows.push_back({"This cannot be measured.", ""});
    }
    return out;
}

} // namespace tabcad
