#include "Assembly.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <GProp_PrincipalProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846, kLeast = 1e-3; // mm³ that count as being in each other
// Across `z`, towards the first of these points that is not on the axis. They belong to the part, so the direction turns with it.
gp_Dir across(const gp_Pnt& at, const gp_Dir& z, const std::vector<gp_Pnt>& points) {
    for (const auto& p : points) {
        const gp_Vec v(at, p), flat = v - gp_Vec(z) * v.Dot(gp_Vec(z));
        if (flat.Magnitude() > 1e-6) return gp_Dir(flat);
    }
    return gp_Ax3(at, z).XDirection();
}
std::vector<gp_Pnt> pointsOf(const TopoDS_Shape& shape) {
    std::vector<gp_Pnt> all;
    for (TopExp_Explorer v(shape, TopAbs_VERTEX); v.More(); v.Next()) all.push_back(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())));
    return all;
}
std::vector<TopoDS_Shape> solidsAt(const Body& body, const std::vector<std::string>& keys) { // in the order of the keys, null when it is not there
    const auto all = bodyKeys(body);
    TopTools_IndexedMapOfShape solids;
    if (!body.empty()) TopExp::MapShapes(body.shape, TopAbs_SOLID, solids);
    std::vector<TopoDS_Shape> found;
    for (const auto& k : keys) {
        const auto i = std::find(all.begin(), all.end(), k);
        found.push_back(i == all.end() ? TopoDS_Shape() : solids(int(i - all.begin()) + 1));
    }
    return found;
}
double common(const TopoDS_Shape& a, const TopoDS_Shape& b, TopoDS_Shape* shape) {
    if (a.IsNull() || b.IsNull()) return 0;
    Bnd_Box p, q;
    BRepBndLib::AddOptimal(a, p, Standard_False, Standard_False);
    BRepBndLib::AddOptimal(b, q, Standard_False, Standard_False);
    if (p.IsOut(q)) return 0;
    try {
        BRepAlgoAPI_Common both(a, b);
        if (!both.IsDone() || both.Shape().IsNull()) return 0;
        const TopoDS_Shape solid = onlySolids(both.Shape());
        const double v = solid.IsNull() ? 0 : volumeOf(solid);
        if (v > kLeast && shape) *shape = solid;
        return v > kLeast ? v : 0;
    } catch (const Standard_Failure&) { return 0; }
}
} // namespace

bool mountOn(const Body& body, const TopoDS_Shape& picked, Mount& mount) {
    Seat seat;
    if (picked.IsNull() || !seatOn(body, picked, seat)) return false;
    gp_Pnt middle = seat.at;
    gp_Dir x;
    if (picked.ShapeType() == TopAbs_FACE) {
        const TopoDS_Face& face = TopoDS::Face(picked);
        const BRepAdaptor_Surface s(face);
        const auto type = s.GetType();
        if (type == GeomAbs_Plane) { // the middle of the box around it, which lies as the face does
            x = s.Plane().Position().XDirection();
            const gp_Ax3 lying(gp_Pnt(), seat.up, x);
            Bnd_Box box;
            BRepBndLib::AddOptimal(BRepBuilderAPI_Transform(face, at(lying).Inverted(), Standard_False).Shape(), box, Standard_False, Standard_False);
            if (box.IsVoid()) return false;
            const gp_Pnt a = box.CornerMin(), b = box.CornerMax();
            middle = gp_Pnt((a.X() + b.X()) / 2, (a.Y() + b.Y()) / 2, (a.Z() + b.Z()) / 2).Transformed(at(lying));
        } else if (type == GeomAbs_Cylinder) x = s.Cylinder().Position().XDirection();
        else if (type == GeomAbs_Cone) x = s.Cone().Position().XDirection();
        else if (type == GeomAbs_Torus) x = s.Torus().Position().XDirection();
        else x = across(middle, seat.up, pointsOf(face));
    } else {
        const BRepAdaptor_Curve c(TopoDS::Edge(picked));
        if (c.GetType() == GeomAbs_Circle) x = c.Circle().XAxis().Direction();
        else { // to the side where a face beside it is
            std::vector<gp_Pnt> points;
            TopTools_IndexedDataMapOfShapeListOfShape around;
            if (!body.empty()) TopExp::MapShapesAndAncestors(body.shape, TopAbs_EDGE, TopAbs_FACE, around);
            if (around.Contains(picked)) for (const auto& f : around.FindFromKey(picked)) for (const auto& p : pointsOf(f)) points.push_back(p);
            x = across(middle, seat.up, points);
        }
    }
    mount = {gp_Ax3(middle, seat.up, x), seat.out};
    return true;
}
gp_Trsf at(const gp_Ax3& frame) {
    gp_Trsf t;
    t.SetTransformation(frame, gp_Ax3());
    return t;
}
gp_Trsf meeting(const Mount& from, const Mount& to) {
    const gp_Ax1 a = from.frame.Axis(), b = to.frame.Axis();
    const bool against = from.out && to.out ? true : a.Direction().Dot(b.Direction()) < 0;
    const gp_Dir aim = against ? b.Direction().Reversed() : b.Direction();
    gp_Trsf turn, go;
    if (a.Direction().IsOpposite(aim, 1e-9)) turn.SetRotation(gp_Ax1(a.Location(), std::abs(aim.Z()) < 0.9 ? gp_Dir(gp_Vec(gp::DZ()) - gp_Vec(aim) * aim.Z()) : gp_Dir(gp_Vec(gp::DX()) - gp_Vec(aim) * aim.X())), kPi); // over, but standing if it can
    else if (!a.Direction().IsEqual(aim, 1e-12)) turn.SetRotation(gp_Ax1(a.Location(), a.Direction().Crossed(aim)), a.Direction().Angle(aim));
    go.SetTranslation(a.Location(), b.Location());
    return go * turn;
}
std::string written(const gp_Trsf& t) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    for (int r = 1; r <= 3; ++r) for (int c = 1; c <= 4; ++c) out << (r + c > 2 ? " " : "") << t.Value(r, c);
    return out.str();
}
bool readPlace(const std::string& text, gp_Trsf& t) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    std::array<double, 12> v{};
    for (double& x : v) if (!(in >> x) || !std::isfinite(x) || std::abs(x) > 1e7) return false;
    const gp_XYZ a(v[0], v[4], v[8]), b(v[1], v[5], v[9]), c(v[2], v[6], v[10]);
    if (std::abs(a.Modulus() - 1) > 1e-6 || std::abs(b.Modulus() - 1) > 1e-6 || a.Crossed(b).Subtracted(c).Modulus() > 1e-6) return false; // it would not be the same part
    t.SetValues(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
    return true;
}
bool still(const gp_Trsf& t) {
    for (int r = 1; r <= 3; ++r) for (int c = 1; c <= 4; ++c) if (std::abs(t.Value(r, c) - (r == c)) > (c == 4 ? 1e-7 : 1e-10)) return false;
    return true;
}

JointKind jointKind(const std::string& type) {
    static const char* const names[] = {"rigid", "revolute", "slider", "cylindrical", "pinslot", "planar", "ball"};
    for (int i = 0; i < int(JointKind::Count); ++i) if (type == names[i]) return JointKind(i);
    return JointKind::Count;
}
const char* jointName(JointKind kind) {
    static const char* const names[] = {"Rigid", "Revolute", "Slider", "Cylindrical", "Pin-Slot", "Planar", "Ball", "Joint"};
    return names[int(kind)];
}
const std::vector<JointMove>& movesOf(JointKind kind) { // the first one is what a motion link takes
    static const JointMove turn{"turn", "Rotate", "turnlow", "turnhigh"}, slide{"slide", "Slide", "slidelow", "slidehigh"}, slide2{"slide2", "Slide 2", "slide2low", "slide2high"}, x{"turnx", "Tilt X", "", ""}, y{"turny", "Tilt Y", "", ""};
    static const std::vector<JointMove> all[] = {{}, {turn}, {slide}, {turn, slide}, {turn, slide}, {turn, slide, slide2}, {turn, x, y}, {}};
    return all[int(kind)];
}
gp_Trsf moved(const Pose& p) {
    const auto spin = [](const gp_Ax1& axis, double degrees) { gp_Trsf t; t.SetRotation(axis, degrees * kPi / 180); return t; };
    const double a = p.way * kPi / 180;
    gp_Trsf go;
    go.SetTranslation(p.upright ? gp_Vec(0, 0, p.slide) : gp_Vec(p.slide * std::cos(a) - p.slide2 * std::sin(a), p.slide * std::sin(a) + p.slide2 * std::cos(a), 0));
    return go * spin(gp::OX(), p.turnx) * spin(gp::OY(), p.turny) * spin(gp::OZ(), p.turn);
}
double lean(const Pose& p) { return std::acos(std::clamp(std::cos(p.turnx * kPi / 180) * std::cos(p.turny * kPi / 180), -1., 1.)) * 180 / kPi; }

std::vector<Clash> clashes(const Body& body, const std::vector<std::string>& among) {
    std::vector<Clash> all;
    const auto solids = solidsAt(body, among);
    for (size_t i = 0; i < solids.size(); ++i) for (size_t k = i + 1; k < solids.size(); ++k) {
        Clash c{among[i], among[k], 0, {}};
        c.volume = common(solids[i], solids[k], &c.common);
        if (c.volume > 0) all.push_back(std::move(c));
    }
    return all;
}
bool clash(const Body& body, const std::string& a, const std::string& b) {
    const auto two = solidsAt(body, {a, b});
    return common(two[0], two[1], nullptr) > 0;
}
// Tells a body from its mirror image; "" for one that is its own mirror image or has no clear axes.
// The middles of the faces are looked at along the main axes: these can only be turned by pairs, which keeps the signs.
static std::string hand(const GProp_GProps& volume, const TopTools_IndexedMapOfShape& faces) {
    const GProp_PrincipalProps main = volume.PrincipalProperties();
    struct Axis { double moment; gp_Vec way; } axes[3];
    main.Moments(axes[0].moment, axes[1].moment, axes[2].moment);
    axes[0].way = main.FirstAxisOfInertia();
    axes[1].way = main.SecondAxisOfInertia();
    axes[2].way = main.ThirdAxisOfInertia();
    std::sort(axes, axes + 3, [](const Axis& a, const Axis& b) { return a.moment < b.moment; });
    const double most = axes[2].moment;
    if (most <= 0 || axes[1].moment - axes[0].moment < 1e-3 * most || axes[2].moment - axes[1].moment < 1e-3 * most) return {};
    axes[2].way = axes[0].way.Crossed(axes[1].way);
    double all = 0, size = 0, turn = 0, lean[3] = {};
    std::vector<std::pair<double, gp_Vec>> middles;
    for (int i = 1; i <= faces.Extent(); ++i) {
        GProp_GProps one;
        BRepGProp::SurfaceProperties(faces(i), one);
        middles.push_back({one.Mass(), gp_Vec(volume.CentreOfMass(), one.CentreOfMass())});
        all += one.Mass();
        size = std::max(size, middles.back().second.Magnitude());
    }
    if (all <= 0 || size <= 0) return {};
    for (const auto& [area, at] : middles) {
        double p[3];
        for (int k = 0; k < 3; ++k) { p[k] = at.Dot(axes[k].way) / size; lean[k] += area / all * p[k] * p[k] * p[k]; }
        turn += area / all * p[0] * p[1] * p[2];
    }
    std::string signs;
    const bool leans = std::abs(lean[0]) > 1e-5 && std::abs(lean[1]) > 1e-5 && std::abs(lean[2]) > 1e-5;
    if (std::abs(turn) > 1e-5) signs += turn > 0 ? " +" : " -";
    if (leans) signs += (lean[0] > 0) ^ (lean[1] > 0) ^ (lean[2] > 0) ? " a" : " b";
    return signs;
}
std::string likeness(const TopoDS_Shape& solid) {
    GProp_GProps volume, area;
    BRepGProp::VolumeProperties(solid, volume);
    BRepGProp::SurfaceProperties(solid, area);
    double m[3];
    volume.PrincipalProperties().Moments(m[0], m[1], m[2]);
    std::sort(m, m + 3);
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(solid, TopAbs_FACE, faces);
    char text[160];
    std::snprintf(text, sizeof text, "%d %.5g %.5g %.4g %.4g %.4g", faces.Extent(), volume.Mass(), area.Mass(), m[0], m[1], m[2]);
    return text + hand(volume, faces);
}

} // namespace tabcad
