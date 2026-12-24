#include "Drawing.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepLib.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <HLRBRep_PolyAlgo.hxx>
#include <HLRBRep_PolyHLRToShape.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <algorithm>
#include <cmath>
#include <map>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
struct Axes { gp_Dir right, up, out; }; // `out` points to the viewer
Axes axes(Side s) {
    const gp_Dir x = gp::DX(), y = gp::DY(), z = gp::DZ();
    switch (s) {
    case Side::Top: return {x, y, z};
    case Side::Bottom: return {x, y.Reversed(), z.Reversed()};
    case Side::Left: return {y.Reversed(), z, x.Reversed()};
    case Side::Right: return {y, z, x};
    case Side::Back: return {x.Reversed(), z, y};
    case Side::Iso: return {gp_Dir(1, 1, 0), gp_Dir(-1, 1, 2), gp_Dir(1, -1, 1)};
    default: return {x, z, y.Reversed()};
    }
}
std::vector<gp_Pnt> points(const BRepAdaptor_Curve& c, double fine) {
    std::vector<gp_Pnt> p;
    if (c.GetType() == GeomAbs_Line) return {c.Value(c.FirstParameter()), c.Value(c.LastParameter())};
    GCPnts_TangentialDeflection t(c, 0.12, fine);
    for (int i = 1; i <= t.NbPoints(); ++i) p.push_back(t.Value(i));
    return p;
}
// Threads wind around in surfaces with very many pieces, for which exact hidden lines take minutes.
bool winding(const TopoDS_Shape& shape) {
    int faces = 0;
    for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next(), ++faces) {
        const auto s = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(TopoDS::Face(it.Current())));
        if (!s.IsNull() && s->NbUKnots() * s->NbVKnots() > 60) return true;
    }
    return faces > 1500;
}
// Joins short pieces that go on in the same direction, so that dashes run through them.
void chain(std::vector<PlotLine>& lines) {
    const double tiny = 1e-4;
    std::map<std::pair<long long, long long>, std::vector<size_t>> ends;
    const auto cell = [&](Dot p) { return std::make_pair(std::llround(p.x / tiny / 4), std::llround(p.y / tiny / 4)); };
    for (size_t i = 0; i < lines.size(); ++i) for (Dot p : {lines[i].points.front(), lines[i].points.back()}) ends[cell(p)].push_back(i);
    std::vector<bool> used(lines.size());
    std::vector<PlotLine> out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (used[i]) continue;
        used[i] = true;
        PlotLine l = lines[i];
        for (int side = 0; side < 2; ++side) {
            for (bool more = true; more;) {
                more = false;
                const Dot at = l.points.back(), way = at - l.points[l.points.size() - 2];
                const auto c = cell(at);
                size_t best = 0;
                double straight = 0.86; // 30 degrees
                for (long long dx = -1; dx <= 1; ++dx) for (long long dy = -1; dy <= 1; ++dy) {
                    const auto found = ends.find({c.first + dx, c.second + dy});
                    if (found == ends.end()) continue;
                    for (size_t k : found->second) {
                        if (used[k] || lines[k].pen != l.pen) continue;
                        const auto& p = lines[k].points;
                        const bool front = size(p.front() - at) < 4 * tiny;
                        if (!front && size(p.back() - at) >= 4 * tiny) continue;
                        const Dot on = front ? p[1] - p[0] : p[p.size() - 2] - p.back();
                        const double turn = dot(on, way) / std::max(1e-12, size(on) * size(way));
                        if (turn > straight) { straight = turn; best = k; more = true; }
                    }
                }
                if (!more) break;
                used[best] = true;
                auto p = lines[best].points;
                if (size(p.front() - at) >= 4 * tiny) std::reverse(p.begin(), p.end());
                l.points.insert(l.points.end(), p.begin() + 1, p.end());
            }
            std::reverse(l.points.begin(), l.points.end());
        }
        out.push_back(std::move(l));
    }
    lines = std::move(out);
}
bool whole(const BRepAdaptor_Curve& c) { return c.LastParameter() - c.FirstParameter() > 2 * kPi - 1e-6; }
} // namespace

Projector::Projector(const Body& body) : m_body(body) {
    if (body.empty()) return;
    Bnd_Box box;
    BRepBndLib::AddOptimal(body.shape, box, Standard_False, Standard_False);
    double a[3], b[3];
    box.Get(a[0], a[1], a[2], b[0], b[1], b[2]);
    m_centre = gp_Pnt((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2);
    TopExp::MapShapes(body.shape, TopAbs_EDGE, m_edges);
}

Projector::~Projector() { if (m_meshed) BRepTools::Clean(m_body.shape); }

int Projector::find(const Item& edge) const {
    if (empty() || edge.name.size() < 3) return -1;
    const TopoDS_Edge e = findEdge(m_body, edge.name.substr(2), edge.near);
    return e.IsNull() ? -1 : m_edges.FindIndex(e) - 1;
}
Item Projector::item(int edge) const {
    const TopoDS_Edge e = TopoDS::Edge(m_edges(edge + 1));
    return {"", "e:" + edgeName(m_body, e), middle(e)};
}

namespace {
using Span = std::pair<double, double>;
// What is left of 0..1 when `taken` is cut out; tiny rests do not count
std::vector<Span> rest(std::vector<Span> taken, double tiny) {
    std::sort(taken.begin(), taken.end());
    std::vector<Span> left;
    double at = 0;
    for (const auto& [from, to] : taken) {
        if (from >= 1) break;
        if (from - at > tiny) left.push_back({at, from});
        at = std::max(at, to);
    }
    if (1 - at > tiny) left.push_back({at, 1});
    return left;
}
// Every place is drawn once: a visible line goes before a smooth edge, and both before a hidden one.
std::vector<PlotLine> drawnOnce(const std::vector<PlotLine>& lines) {
    const double near = 1e-4;
    std::vector<PlotLine> kept;
    const auto straight = [](const PlotLine& l) { return l.r <= 0 && l.points.size() == 2; };
    for (Pen pen : {Pen::Visible, Pen::Tangent, Pen::Hidden})
        for (const auto& l : lines) {
            if (l.pen != pen) continue;
            std::vector<Span> taken;
            if (straight(l)) {
                const Dot a = l.points[0], d = l.points[1] - a;
                const double length = size(d);
                for (const auto& k : kept) {
                    if (!straight(k) || std::abs(cross(d, k.points[0] - a)) > near * length || std::abs(cross(d, k.points[1] - a)) > near * length) continue;
                    const double t = dot(k.points[0] - a, d) / (length * length), u = dot(k.points[1] - a, d) / (length * length);
                    taken.push_back(std::minmax({t, u}));
                }
                for (const auto& [t, u] : rest(std::move(taken), near / length)) { PlotLine part = l; part.points = {a + d * t, a + d * u}; kept.push_back(std::move(part)); }
            } else if (l.r > 0 && l.sweep > 0) {
                for (const auto& k : kept) {
                    if (k.r <= 0 || std::abs(k.r - l.r) > near || size(k.c - l.c) > near) continue;
                    const double from = std::remainder(k.from - l.from, 2 * kPi);
                    for (double turn : {-2 * kPi, 0., 2 * kPi}) taken.push_back({(from + turn) / l.sweep, (from + turn + k.sweep) / l.sweep});
                }
                const auto left = rest(std::move(taken), near / (l.r * l.sweep));
                if (left.size() == 1 && left[0] == Span{0, 1}) { kept.push_back(l); continue; }
                for (const auto& [t, u] : left) {
                    PlotLine part = l;
                    part.from = l.from + l.sweep * t;
                    part.sweep = l.sweep * (u - t);
                    const int n = std::max(2, int(std::ceil(double(l.points.size()) * (u - t))));
                    part.points.clear();
                    for (int i = 0; i <= n; ++i) { const double w = part.from + part.sweep * i / n; part.points.push_back(l.c + Dot{std::cos(w), std::sin(w)} * l.r); }
                    kept.push_back(std::move(part));
                }
            } else { // other curves only when they are the same from end to end
                const auto same = [&](const PlotLine& k) {
                    if (k.points.size() != l.points.size()) return false;
                    bool on = true, back = true;
                    for (size_t i = 0, n = l.points.size(); i < n && (on || back); ++i) { on = on && size(k.points[i] - l.points[i]) < near; back = back && size(k.points[n - 1 - i] - l.points[i]) < near; }
                    return on || back;
                };
                if (std::none_of(kept.begin(), kept.end(), same)) kept.push_back(l);
            }
        }
    const auto place = [](const PlotLine& l) { return l.pen == Pen::Hidden ? 0 : l.pen == Pen::Tangent ? 1 : 2; };
    std::stable_sort(kept.begin(), kept.end(), [&](const PlotLine& a, const PlotLine& b) { return place(a) < place(b); }); // visible ones on top
    return kept;
}
} // namespace

const Projector::Result& Projector::side(Side s) const {
    auto& known = m_sides[size_t(s)];
    if (known) return *known;
    known = std::make_unique<Result>();
    Result& r = *known;
    if (empty()) { r.half = {10, 10}; return r; }
    const Axes x = axes(s);
    const auto flat = [&](const gp_Pnt& p) { const gp_Vec v(m_centre, p); return Dot{v.Dot(x.right), v.Dot(x.up)}; };
    const auto turn = [&](const gp_Dir& d) { return Dot{d.Dot(x.right), d.Dot(x.up)}; };
    Dot low{1e300, 1e300}, high{-1e300, -1e300};
    const double fine = 0.02;

    for (int i = 1; i <= m_edges.Extent(); ++i) {
        FlatEdge f;
        const TopoDS_Edge e = TopoDS::Edge(m_edges(i));
        try {
            if (!BRep_Tool::Degenerated(e)) {
                const BRepAdaptor_Curve c(e);
                for (const auto& p : points(c, fine)) { f.points.push_back(flat(p)); low = {std::min(low.x, f.points.back().x), std::min(low.y, f.points.back().y)}; high = {std::max(high.x, f.points.back().x), std::max(high.y, f.points.back().y)}; }
                if (c.GetType() == GeomAbs_Line && size(f.points[1] - f.points[0]) > 1e-6) { f.kind = FlatEdge::Straight; f.a = f.points[0]; f.b = f.points[1]; }
                if (c.GetType() == GeomAbs_Circle) {
                    const gp_Circ circle = c.Circle();
                    const double facing = std::abs(circle.Axis().Direction().Dot(x.out));
                    f.c = flat(circle.Location());
                    f.r = circle.Radius();
                    f.full = whole(c);
                    if (facing > 1 - 1e-9) f.kind = FlatEdge::Round;
                    else if (facing < 1e-6 && f.full) {
                        const Dot axis = turn(circle.Axis().Direction()), d{-axis.y * f.r, axis.x * f.r};
                        f.kind = FlatEdge::Straight;
                        f.across = true;
                        f.a = f.c - d;
                        f.b = f.c + d;
                        f.points = {f.a, f.b};
                    }
                }
            }
        } catch (const Standard_Failure&) { f = {}; }
        r.edges.push_back(std::move(f));
    }

    Dot shift{0, 0};
    const auto add = [&](const TopoDS_Shape& lines, Pen pen) {
        if (lines.IsNull()) return;
        BRepLib::BuildCurves3d(lines);
        for (TopExp_Explorer it(lines, TopAbs_EDGE); it.More(); it.Next()) {
            const BRepAdaptor_Curve c(TopoDS::Edge(it.Current()));
            PlotLine l;
            l.pen = pen;
            for (const auto& q : points(c, fine)) { const Dot p = Dot{q.X(), q.Y()} + shift; l.points.push_back(p); low = {std::min(low.x, p.x), std::min(low.y, p.y)}; high = {std::max(high.x, p.x), std::max(high.y, p.y)}; }
            if (l.points.size() < 2 || (l.points.size() == 2 && size(l.points[1] - l.points[0]) < 1e-6)) continue;
            if (c.GetType() == GeomAbs_Circle) {
                const gp_Circ circle = c.Circle();
                const bool up = circle.Axis().Direction().Z() > 0;
                const Dot from = l.points[up ? 0 : l.points.size() - 1];
                l.c = {circle.Location().X(), circle.Location().Y()};
                l.r = circle.Radius();
                l.from = std::atan2(from.y - l.c.y, from.x - l.c.x);
                l.sweep = c.LastParameter() - c.FirstParameter();
            }
            r.lines.push_back(std::move(l));
        }
    };
    if (winding(m_body.shape)) try { // from the triangles: a little less exact, but at once
        if (!m_meshed) BRepMesh_IncrementalMesh(m_body.shape, 0.05, Standard_False, 0.25, Standard_True);
        m_meshed = true;
        Handle(HLRBRep_PolyAlgo) quick = new HLRBRep_PolyAlgo(m_body.shape);
        quick->Projector(HLRAlgo_Projector(gp_Ax2(gp_Pnt(), x.out, x.right))); // this one takes no other origin
        quick->Update();
        shift = flat(gp_Pnt());
        HLRBRep_PolyHLRToShape found;
        found.Update(quick);
        add(found.HCompound(), Pen::Hidden);
        add(found.Rg1LineVCompound(), Pen::Tangent);
        add(found.VCompound(), Pen::Visible);
        add(found.OutLineVCompound(), Pen::Visible);
        chain(r.lines);
    } catch (const Standard_Failure&) { r.lines.clear(); }
    else try {
        Handle(HLRBRep_Algo) hidden = new HLRBRep_Algo;
        hidden->Add(m_body.shape);
        hidden->Projector(HLRAlgo_Projector(gp_Ax2(m_centre, x.out, x.right)));
        hidden->Update();
        hidden->Hide();
        HLRBRep_HLRToShape found(hidden);
        add(found.HCompound(), Pen::Hidden);
        add(found.OutLineHCompound(), Pen::Hidden);
        add(found.Rg1LineVCompound(), Pen::Tangent);
        add(found.VCompound(), Pen::Visible);
        add(found.OutLineVCompound(), Pen::Visible);
    } catch (const Standard_Failure&) { r.lines.clear(); }
    r.lines = drawnOnce(r.lines);
    if (r.lines.empty()) // better every edge than an empty view
        for (const auto& e : r.edges) { PlotLine l; l.points = e.points; if (l.points.size() > 1) r.lines.push_back(std::move(l)); }

    // Axes of holes and shafts, and centres of circles; without hidden edges only of those that are seen
    const auto seen = [&](const std::vector<Dot>& line) { // is a piece of it drawn as a visible line?
        for (const auto& l : r.lines) {
            if (l.pen == Pen::Hidden) continue;
            for (size_t i = 1; i < line.size(); ++i) for (double t : {0.1, 0.3, 0.5, 0.7, 0.9}) {
                const Dot x = line[i - 1] + (line[i] - line[i - 1]) * t;
                for (size_t j = 1; j < l.points.size(); ++j) {
                    const Dot from = l.points[j - 1], way = l.points[j] - from;
                    const double n = dot(way, way), u = n > 0 ? std::clamp(dot(x - from, way) / n, 0., 1.) : 0;
                    const Dot off = x - from - way * u;
                    // in the same direction: a line that only crosses does not count
                    if (size(off) < 0.05 && n > 0 && std::abs(cross(line[i] - line[i - 1], way)) < 0.15 * size(line[i] - line[i - 1]) * std::sqrt(n)) return true;
                }
            }
        }
        return false;
    };
    for (const auto& f : r.edges) {
        if (f.kind != FlatEdge::Round || !f.full) continue;
        const auto put = [&](std::vector<FlatEdge>& to) {
            const auto same = std::find_if(to.begin(), to.end(), [&](const FlatEdge& o) { return size(o.c - f.c) < 1e-6; });
            if (same == to.end()) to.push_back(f);
            else if (same->r < f.r) *same = f;
        };
        put(r.circles);
        if (seen(f.points)) put(r.seenCircles);
    }
    const auto axis = [&](std::vector<Axis>& to, const Axis& a) {
        const auto same = std::find_if(to.begin(), to.end(), [&](const Axis& o) { const Dot d = o.b - o.a; const double n = 1e-6 * (1 + size(d)); return std::abs(cross(d, a.a - o.a)) < n && std::abs(cross(d, a.b - o.a)) < n; });
        if (same == to.end()) { to.push_back(a); return; }
        const Dot from = same->a, d = same->b - same->a; // one line for steps on the same axis
        double t0 = 0, t1 = 1;
        for (Dot p : {a.a, a.b}) { const double t = dot(p - from, d) / dot(d, d); t0 = std::min(t0, t); t1 = std::max(t1, t); }
        *same = {from + d * t0, from + d * t1};
    };
    for (TopExp_Explorer it(m_body.shape, TopAbs_FACE); it.More(); it.Next()) {
        try {
            const BRepAdaptor_Surface f(TopoDS::Face(it.Current()));
            if ((f.GetType() != GeomAbs_Cylinder && f.GetType() != GeomAbs_Cone) || f.LastUParameter() - f.FirstUParameter() < 2 * kPi - 1e-6) continue;
            const gp_Ax1 line = f.GetType() == GeomAbs_Cylinder ? f.Cylinder().Axis() : f.Cone().Axis();
            if (std::abs(line.Direction().Dot(x.out)) > 1e-6) continue;
            const auto on = [&](double v, double& radius) {
                const gp_Pnt p = f.Value(f.FirstUParameter(), v);
                const gp_Pnt q = line.Location().Translated(gp_Vec(line.Direction()) * gp_Vec(line.Location(), p).Dot(gp_Vec(line.Direction())));
                radius = p.Distance(q);
                return flat(q);
            };
            double ra = 0, rb = 0;
            const Dot a = on(f.FirstVParameter(), ra), b = on(f.LastVParameter(), rb), way = turn(line.Direction()), side{-way.y, way.x};
            axis(r.axes, {a, b});
            if (seen({a + side * ra, b + side * rb}) || seen({a - side * ra, b - side * rb})) axis(r.seenAxes, {a, b});
        } catch (const Standard_Failure&) {}
    }

    // The middle of the box is the middle of every view, so that views stay in line.
    r.half = low.x > high.x ? Dot{10, 10} : Dot{std::max({std::abs(low.x), std::abs(high.x), 0.01}), std::max({std::abs(low.y), std::abs(high.y), 0.01})};
    return r;
}

} // namespace tabcad
