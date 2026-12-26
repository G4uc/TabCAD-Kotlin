#include "Document.h"
#include "core/sketch/Svg.h"
#include "core/sketch/Bent.h"
#include "core/kernel/TestPart.h"
#include <unordered_map>
#include <set>
#include <TopoDS_Vertex.hxx>
#include <BRep_Tool.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <locale>
#include <sstream>

namespace tabcad {
namespace {
constexpr size_t kMaxSteps = 1000;
constexpr size_t kMaxHistory = 200;
const char* const kNoMesh = "Meshes cannot be edited yet.";
// Of the solids that are left without the hidden ones; they keep their order.
std::vector<std::string> keysOf(const Body& body, const std::vector<std::string>& hidden) {
    std::vector<std::string> keys;
    for (const auto& k : bodyKeys(body)) if (std::find(hidden.begin(), hidden.end(), k) == hidden.end()) keys.push_back(k);
    return keys;
}
}

void Scene::setMesh(std::shared_ptr<const Mesh> mesh, bool changed) {
    static std::atomic<int> next{0};
    std::lock_guard<std::mutex> l(m_mutex);
    m_mesh = std::move(mesh);
    m_bodies = m_mesh ? std::make_shared<const std::vector<MeshBody>>(m_mesh->bodies) : nullptr;
    m_preview = nullptr;
    if (changed) m_revision = ++next;
}

Document::Document(Model model, int at) { m_history.push_back({std::move(model), at, nullptr}); m_scene->setMesh(nullptr, true); }
Document::Document(std::shared_ptr<const Mesh> mesh) { m_scene->setMesh(std::move(mesh), true); }

std::unique_ptr<Document> Document::with(const TopoDS_Shape& shape, const char* kind, const std::string& name) {
    auto f = std::make_shared<Feature>();
    f->kind = kind;
    f->values["name"] = name;
    auto s = std::make_shared<Step>();
    s->feature = f;
    s->body = baseBody(shape, "0");
    s->bodies = solidsOf(s->body);
    s->label = name;
    Model m;
    m.steps.push_back(s);
    return std::unique_ptr<Document>(new Document(std::move(m)));
}
std::unique_ptr<Document> Document::empty() { return with({}, "new", "New file"); }
std::unique_ptr<Document> Document::block() { return with(BRepPrimAPI_MakeBox(60., 40., 20.).Shape(), "body", "Block"); }
std::unique_ptr<Document> Document::testPart() { return with(TestPart::make(), "body", "Plate with pocket"); }
std::unique_ptr<Document> Document::open(const std::string& data, std::string& error) {
    LoadedFile f = parseFile(data);
    error = f.error;
    if (!error.empty()) return nullptr;
    if (f.mesh) {
        std::unique_ptr<Document> d(new Document(f.mesh));
        d->m_note = f.why;
        return d;
    }
    std::unique_ptr<Document> d = f.model.steps.empty() ? with(f.shape, "body", f.timelineLost ? "Body, its timeline was damaged" : "Imported body")
                                                        : std::unique_ptr<Document>(new Document(std::move(f.model), f.at));
    d->refresh(false);
    if (!f.shape.IsNull() && d->m_scene->content().mesh->triangles.empty()) { error = "The file is damaged and cannot be displayed."; return nullptr; }
    d->m_native = f.native;
    if (!f.native) {
        const Mesh& m = *d->m_scene->content().mesh;
        char size[120];
        std::snprintf(size, sizeof size, "%.4g x %.4g x %.4g mm", double(m.max[0]) - double(m.min[0]), double(m.max[1]) - double(m.min[1]), double(m.max[2]) - double(m.min[2]));
        const size_t n = d->body().names.size();
        d->m_note = std::to_string(n) + (n == 1 ? " face, " : " faces, ") + size + (f.metres ? ", read as metres" : "");
    }
    if (!d->meshOnly()) d->m_history[0].drawing = f.drawing;
    return d;
}

void Document::setActive(bool active) {
    if (meshOnly()) return;
    m_last = {};
    if (!active) m_scene->setMesh(nullptr, false);
    else if (!m_scene->content().mesh) refresh(false);
}

// ---- what the view shows ------------------------------------------------------------

bool Document::visible(int step) const {
    const auto& s = *steps()[size_t(step)];
    if (s.isConstruction()) return s.stands() && s.feature->value("visible") != "0";
    if (!s.sketch) return false;
    if (s.feature->id == m_lit) return true;
    if (const std::string v = s.feature->value("visible"); !v.empty()) return v == "1";
    for (size_t i = size_t(step) + 1; i < base(); ++i) if (model().uses(i, s.feature->id)) return false; // used: out of the way
    return true;
}

const Body& Document::seen(const Body& body) const {
    const auto hidden = hiddenBodies();
    if (body.empty() || hidden.empty()) return body;
    for (const auto& s : m_seen) if (s.of.IsSame(body.shape) && s.hidden == hidden) return s.body;
    m_seen.push_front({body.shape, hidden, without(body, hidden)});
    if (m_seen.size() > 4) m_seen.pop_back();
    return m_seen.front().body;
}

// ---- the browser -----------------------------------------------------------------------

std::string Document::look(const std::string& key) const {
    if (!meshOnly()) return steps()[0]->feature->value(key);
    const auto i = m_looks.find(key);
    return i == m_looks.end() ? "" : i->second;
}

std::string Document::home(const std::string& id) const {
    const std::string g = look("in." + id);
    return g.empty() || look("group." + g).empty() ? "" : g;
}
bool Document::folded(std::string id) const {
    for (int k = 0; k < 10 && !(id = home(id)).empty(); ++k) if (look("hide." + id) == "1") return true;
    return false;
}
std::vector<std::string> Document::hiddenBodies() const {
    std::vector<std::string> all;
    const auto& values = steps()[0]->feature->values;
    if (std::none_of(values.begin(), values.end(), [](const auto& v) { return v.first.rfind("hide.", 0) == 0; })) return all;
    for (size_t i = 0; i < steps().size(); ++i) for (const auto& b : steps()[i]->bodies)
        if ((look("hide." + b.key) == "1" || folded(b.key)) && std::find(all.begin(), all.end(), b.key) == all.end()) all.push_back(b.key);
    return all;
}
std::string Document::title(int step) const {
    const auto& s = *steps()[size_t(step)];
    const std::string name = s.isSketch() || s.isConstruction() ? look("name.s" + std::to_string(s.feature->id)) : "";
    return name.empty() ? s.label : name;
}
std::vector<Document::Entry> Document::browser() const {
    std::vector<Entry> out;
    if (meshOnly()) return out;
    std::vector<std::string> met; // every body so far; its place is its number
    for (size_t i = 0; i < base(); ++i) for (const auto& b : steps()[i]->bodies) if (std::find(met.begin(), met.end(), b.key) == met.end()) met.push_back(b.key);
    auto bodies = steps()[base() - 1]->bodies;
    const auto place = [&](const Solids& b) { return std::find(met.begin(), met.end(), b.key) - met.begin(); };
    std::sort(bodies.begin(), bodies.end(), [&](const Solids& a, const Solids& b) { return place(a) < place(b); });
    std::map<std::string, std::vector<Entry>> inside; // by what is around them
    for (const auto& b : bodies) {
        const std::string name = look("name." + b.key);
        inside[home(b.key)].push_back({"body", b.key, name.empty() ? "Body" + std::to_string(place(b) + 1) : name, 0, look("hide." + b.key) != "1", -1, look("paint." + b.key)});
    }
    for (size_t i = 1; i < base(); ++i) {
        const auto& s = *steps()[i];
        if (!(s.isSketch() || s.isConstruction()) || s.feature->suppressed) continue;
        const std::string id = "s" + std::to_string(s.feature->id);
        std::string around = home(id);
        for (size_t k = i + 1; s.isSketch() && k < base() && around.empty(); ++k) if (model().uses(k, s.feature->id)) // the first body that it made a part of
            for (const auto& b : bodies) if (std::binary_search(b.steps.begin(), b.steps.end(), steps()[k]->feature->id)) { around = b.key; break; }
        inside[around].push_back({s.isSvg() ? "svg" : s.isSketch() ? "sketch" : s.isPlane() ? "plane" : s.isAxis() ? "axis" : "canvas", id, title(int(i)), 0, visible(int(i)), int(i), ""});
    }
    for (const auto& [k, v] : steps()[0]->feature->values) if (k.rfind("group.", 0) == 0) {
        const std::string id = k.substr(6), name = look("name." + id);
        inside[home(id)].push_back({v, id, name.empty() ? v == "folder" ? "Folder" : "Component" : name, 0, look("hide." + id) != "1", -1, ""});
    }
    const std::function<void(const std::string&, int)> add = [&](const std::string& around, int depth) {
        if (depth > 8) return;
        for (Entry e : inside[around]) { e.depth = depth; out.push_back(e); if (e.step < 0) add(e.id, depth + 1); }
    };
    add("", 0);
    return out;
}
void Document::setLook(State& s, const std::map<std::string, std::string>& values) {
    auto step = std::make_shared<Step>(*s.model.steps[0]);
    auto f = std::make_shared<Feature>(*step->feature);
    for (const auto& [k, v] : values) if (v.empty()) f->values.erase(k); else f->values[k] = v;
    step->feature = f;
    s.model.steps[0] = step;
}
std::string Document::arrange(const std::string& command) {
    if (meshOnly()) return kNoMesh;
    std::istringstream in(command);
    std::string what, id, rest;
    in >> what >> id;
    std::getline(in >> std::ws, rest);
    for (char& c : rest) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    State next = m_history[m_now];
    if (what == "new") {
        if (id != "folder" && id != "component") return "Unknown command.";
        int n = 1, same = 1;
        while (!look("group.g" + std::to_string(n)).empty()) ++n;
        for (const auto& [k, v] : steps()[0]->feature->values) same += k.rfind("group.", 0) == 0 && v == id;
        const std::string g = "g" + std::to_string(n);
        std::map<std::string, std::string> values{{"group." + g, id}, {"name." + g, (id == "folder" ? "Folder" : "Component") + std::to_string(same)}};
        std::istringstream keys(rest);
        for (std::string k; keys >> k;) if (k[0] == 'b') values["in." + k] = g;
        setLook(next, values);
        record(std::move(next));
        return {};
    }
    const auto all = browser();
    const auto it = std::find_if(all.begin(), all.end(), [&](const Entry& e) { return e.id == id; });
    if (it == all.end()) return "It does not exist any more.";
    const bool group = id[0] == 'g';
    if (what == "hide") { // like the eye of a sketch, this is no step to undo
        for (auto& s : m_history) setLook(s, {{"hide." + id, rest == "1" ? "1" : ""}});
        refresh();
        return {};
    }
    if (what == "name") {
        if (rest.empty()) return "Type a name.";
        if (rest.size() > 100) return "This name is too long.";
        setLook(next, {{"name." + id, rest}});
    } else if (what == "in") {
        const std::string kind = rest == "-" ? "" : look("group." + rest);
        if (rest != "-" && kind.empty()) return "This folder does not exist any more.";
        if (group && (rest != "-" && (kind != "component" || it->kind != "folder"))) return "Only a folder can go into a component.";
        setLook(next, {{"in." + id, rest == "-" ? "" : rest}});
    } else if (what == "delete" && group) { // what is in it stays
        std::map<std::string, std::string> gone{{"group." + id, ""}, {"name." + id, ""}, {"hide." + id, ""}, {"in." + id, ""}};
        for (const auto& [k, v] : steps()[0]->feature->values) if (k.rfind("in.", 0) == 0 && v == id) gone[k] = "";
        setLook(next, gone);
    } else return "Unknown command.";
    record(std::move(next));
    refresh();
    return {};
}

// Points where edges meet; the one where a circle starts is not a corner.
static void corners(const Body& body, Mesh& mesh, std::vector<gp_Pnt>& points) {
    if (body.empty()) return;
    std::set<std::uint32_t> shown;
    for (const auto& s : mesh.segments) shown.insert(s.id);
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(body.shape, TopAbs_EDGE, edges);
    std::unordered_map<int, size_t> known; // by the number of the vertex
    TopTools_IndexedMapOfShape vertices;
    for (int i = 1; i <= edges.Extent(); ++i) {
        const std::uint32_t id = kEdgeBit | std::uint32_t(i);
        TopoDS_Vertex a, b;
        TopExp::Vertices(TopoDS::Edge(edges(i)), a, b);
        if (!shown.count(id) || a.IsNull() || b.IsNull() || a.IsSame(b)) continue;
        for (const auto& v : {a, b}) {
            const auto [at, fresh] = known.insert({vertices.Add(v), points.size()});
            if (fresh) {
                const gp_Pnt p = BRep_Tool::Pnt(v);
                points.push_back(p);
                mesh.points.push_back({{float(p.X()), float(p.Y()), float(p.Z())}, kPointBit | std::uint32_t(points.size()), {}});
            }
            mesh.points[at->second].on.push_back(id);
        }
    }
}

void Document::addConstruction(const Step& s, std::uint32_t id, const Mesh& around, Mesh& to) {
    const auto f = [](const gp_Pnt& p, float* v) { v[0] = float(p.X()); v[1] = float(p.Y()); v[2] = float(p.Z()); };
    const auto border = [&](const gp_Pnt& a, const gp_Pnt& b) { Segment l{{}, {}, id}; f(a, l.a); f(b, l.b); to.frames.push_back(l); };
    const bool some = !around.triangles.empty() || !around.curves.empty();
    const auto spread = [&](const gp_Pnt& from, const gp_Dir& way) { // of what is there, with a margin
        double low = 1e300, high = -1e300;
        for (int i = 0; i < 8; ++i) {
            const gp_Pnt p = some ? gp_Pnt(i & 1 ? around.max[0] : around.min[0], i & 2 ? around.max[1] : around.min[1], i & 4 ? around.max[2] : around.min[2]) : gp_Pnt(i & 1 ? 30 : -30, i & 2 ? 30 : -30, i & 4 ? 30 : -30);
            const double d = gp_Vec(from, p).Dot(gp_Vec(way));
            low = std::min(low, d);
            high = std::max(high, d);
        }
        const double more = std::max(2., (high - low) * 0.12);
        return std::pair<double, double>(low - more, high + more);
    };
    if (s.isOrigin()) { // a small cross, and a longer line where the part goes on
        const gp_Pnt o = s.plane.Location();
        double size = 0;
        for (int k = 0; some && k < 3; ++k) size = std::max(size, double(around.max[k]) - around.min[k]);
        size = std::max(1., (some ? size : 60) * 0.05);
        const gp_Vec ways[3] = {gp_Vec(s.plane.XDirection()) * size, gp_Vec(s.plane.YDirection()) * size, gp_Vec(s.plane.Direction()) * size};
        for (int k = 0; k < 3; ++k) border(k < 2 ? o.Translated(-ways[k]) : o, o.Translated(ways[k] * (k < 2 ? 1 : 2)));
        for (int k = 0; k < 4; ++k) border(o.Translated(ways[k % 2] * (k < 2 ? 0.6 : -0.6)), o.Translated(ways[(k + 1) % 2] * (k == 0 || k == 3 ? 0.6 : -0.6)));
        return;
    }
    if (s.isAxis()) { // long and short dashes, like a centreline
        const gp_Pnt from = s.axis.Location();
        const gp_Vec way(s.axis.Direction());
        const auto [low, high] = spread(from, s.axis.Direction());
        const int parts = 12 * 8 - 5;
        const auto at = [&](int k) { return from.Translated(way * (low + (high - low) * k / parts)); };
        for (int k = 0; k < parts; ++k) if (k % 12 < 7 || k % 12 == 9) border(at(k), at(k + 1));
        return;
    }
    const gp_Pnt from = s.plane.Location();
    const gp_Vec x(s.plane.XDirection()), y(s.plane.YDirection());
    if (s.isCanvas()) {
        CanvasMark m{{}, float(s.alpha), s.feature->picture};
        for (int k = 0; k < 4; ++k) f(from.Translated(x * (s.wide * (k == 1 || k == 2 ? 0.5 : -0.5)) + y * (s.high * (k > 1 ? 0.5 : -0.5))), m.at[k]);
        to.canvases.push_back(std::move(m));
        return;
    }
    const auto [left, right] = spread(from, s.plane.XDirection());
    const auto [bottom, top] = spread(from, s.plane.YDirection());
    const gp_Pnt c[4] = {from.Translated(x * left + y * bottom), from.Translated(x * right + y * bottom), from.Translated(x * right + y * top), from.Translated(x * left + y * top)};
    const gp_Dir up = s.plane.Direction();
    for (const int k : {0, 1, 2, 0, 2, 3}) { TriVertex v{{}, {float(up.X()), float(up.Y()), float(up.Z())}, id}; f(c[k], v.p); to.planes.push_back(v); }
    for (int k = 0; k < 4; ++k) border(c[k], c[(k + 1) % 4]);
}

static bool same(const gp_Ax3& a, const gp_Ax3& b) {
    return a.Location().Distance(b.Location()) == 0 && a.XDirection().XYZ().IsEqual(b.XDirection().XYZ(), 0) && a.YDirection().XYZ().IsEqual(b.YDirection().XYZ(), 0);
}
static double fineness(const Sketch& s) { // for the straight ways of its curves, in mm
    Dot lo{1e30, 1e30}, hi{-1e30, -1e30};
    for (const auto& p : s.points) { lo = {std::min(lo.x, p.at.x), std::min(lo.y, p.at.y)}; hi = {std::max(hi.x, p.at.x), std::max(hi.y, p.at.y)}; }
    for (const auto& c : s.curves) if (c.kind == CurveKind::Circle) hi.x = std::max(hi.x, lo.x + c.r);
    return std::clamp(size(hi - lo) / 8000, 0.001, 0.02);
}
std::shared_ptr<const Document::Drawn> Document::draw(const Step& s) {
    auto out = std::make_shared<Drawn>();
    out->sketch = s.sketch;
    out->regions = s.regions;
    out->plane = s.plane;
    const double fine = fineness(*s.sketch);
    for (const auto& r : *s.regions) {
        try { out->areas.push_back(buildMesh(profileFace(*s.sketch, r, s.plane).face)); }
        catch (const Standard_Failure&) { out->areas.push_back(std::make_shared<Mesh>()); }
    }
    for (const auto& c : s.sketch->curves) {
        const Track track(*s.sketch, c);
        const double length = c.construction ? lengthOf(*s.sketch, c, 0, track.end) : 0;
        const int dashes = c.construction ? std::clamp(int(length / 4), 3, 60) : 0; // 4 of each 6 parts are drawn, or 7 of 12 and 2 of 12
        std::vector<Dot> p;
        if (dashes) { const int parts = dashes * (c.centre ? 12 : 6) - (c.centre ? 5 : 2); for (int k = 0; k <= parts; ++k) p.push_back(track.at(track.end * k / parts)); }
        else p = polyline(track, 0, track.end, fine);
        Drawn::Curve to;
        to.a = place(s.plane, track.at(0));
        to.b = place(s.plane, track.at(track.end));
        gp_Pnt a = to.a;
        for (size_t k = 1; k < p.size(); ++k) {
            const gp_Pnt b = place(s.plane, p[k]);
            if (!dashes || (c.centre ? (k - 1) % 12 < 7 || (k - 1) % 12 == 9 : (k - 1) % 6 < 4)) to.lines.push_back({{float(a.X()), float(a.Y()), float(a.Z())}, {float(b.X()), float(b.Y()), float(b.Z())}, 0});
            a = b;
        }
        out->curves.push_back(std::move(to));
    }
    return out;
}

// The body together with the sketches; ids of sketch items are positions in m_areas and m_curves.
std::shared_ptr<const Mesh> Document::mesh(const Body& body) {
    auto all = std::make_shared<Mesh>(*buildMesh(body.shape));
    m_areas.clear();
    m_curves.clear();
    m_planes.clear();
    m_points.clear();
    std::multimap<double, size_t> places; // along an odd direction, so that hardly two of them are at one place there
    const auto place1 = [](const gp_Pnt& p) { return p.X() * 0.577 + p.Y() * 0.613 + p.Z() * 0.539; };
    const auto point = [&](const gp_Pnt& p, std::uint32_t on) {
        const double key = place1(p);
        for (auto k = places.lower_bound(key - 1e-6); k != places.end() && k->first < key + 1e-6; ++k) if (m_points[k->second].Distance(p) < 1e-7) { all->points[k->second].on.push_back(on); return; }
        places.insert({key, m_points.size()});
        m_points.push_back(p);
        all->points.push_back({{float(p.X()), float(p.Y()), float(p.Z())}, kPointBit | std::uint32_t(m_points.size()), {on}});
    };
    corners(body, *all, m_points);
    for (size_t i = 0; i < m_points.size(); ++i) places.insert({place1(m_points[i]), i});
    std::map<int, std::shared_ptr<const Drawn>> drawn;
    std::vector<TriVertex> used;
    const auto isUsed = [&](size_t from, const std::string& name) {
        for (size_t k = from; k < base(); ++k) if (const auto& f = *steps()[k]->feature; !f.suppressed) for (const auto& i : f.items) if (i.name == name) return true;
        return false;
    };
    for (size_t i = 0; i < base(); ++i) {
        const Step& s = *steps()[i];
        if (!s.sketch || !visible(int(i)) || int(i) == m_draftStep || folded("s" + std::to_string(s.feature->id))) continue;
        const std::string id = std::to_string(s.feature->id);
        try {
            auto& look = drawn[s.feature->id] = m_drawn[s.feature->id];
            if (!look || look->sketch != s.sketch || look->regions != s.regions || !same(look->plane, s.plane)) look = draw(s);
            size_t region = 0;
            std::map<std::string, std::uint32_t> texts; // all parts of a text are one area
            for (const auto& r : *s.regions) {
                const bool text = r.key[0] == 't';
                const auto known = text ? texts.find(r.key) : texts.end();
                if (known == texts.end()) m_areas.push_back({{}, "r:" + id + ":" + r.key, gp_Pnt(r.inside.x, r.inside.y, 0)});
                const std::uint32_t area = kAreaBit | (known == texts.end() ? std::uint32_t(m_areas.size()) : known->second);
                if (text) texts[r.key] = area & ~kAreaBit;
                const auto& flatMesh = look->areas[region++];
                auto& to = isUsed(i + 1, m_areas[(area & ~kAreaBit) - 1].name) ? used : all->areas;
                for (auto v : flatMesh->triangles) { v.id = area; to.push_back(v); }
            }
            for (size_t k = 0; k < look->curves.size(); ++k) {
                const auto& c = s.sketch->curves[k];
                std::uint32_t own;
                if (c.text) { // it cannot be picked alone
                    const auto area = texts.find("t" + std::to_string(c.text));
                    if (area == texts.end()) continue;
                    own = kAreaBit | area->second;
                } else {
                    m_curves.push_back({{}, "c:" + id + ":" + std::to_string(c.id), {}});
                    own = kCurveBit | std::uint32_t(m_curves.size());
                    if (!isClosed(c)) { point(look->curves[k].a, own); point(look->curves[k].b, own); }
                }
                for (auto l : look->curves[k].lines) { l.id = own; all->curves.push_back(l); }
            }
        } catch (const Standard_Failure&) { // an area that cannot be shown can still be missing
        }
    }
    m_drawn = std::move(drawn);
    all->freeAreas = int(all->areas.size());
    all->areas.insert(all->areas.end(), used.begin(), used.end());
    if (body.empty() && !all->curves.empty()) { // the camera fits what there is
        for (int k = 0; k < 3; ++k) { all->min[k] = 1e30f; all->max[k] = -1e30f; }
        for (const auto& c : all->curves) for (int k = 0; k < 3; ++k) { all->min[k] = std::min({all->min[k], c.a[k], c.b[k]}); all->max[k] = std::max({all->max[k], c.a[k], c.b[k]}); }
    }
    for (size_t i = 0; i < base(); ++i) { // hidden ones keep their numbers, so that a step that uses one can be edited
        const Step& s = *steps()[i];
        if (!s.isConstruction() || !s.stands()) continue;
        if (s.isCanvas()) { if (visible(int(i)) && !folded("s" + std::to_string(s.feature->id))) addConstruction(s, 0, *all, *all); continue; }
        auto& list = s.isPlane() ? m_planes : m_curves;
        list.push_back({{}, (s.isPlane() ? "w:" : "x:") + std::to_string(s.feature->id) + ":", {}});
        Step here = s;
        if (Mount m; s.isOrigin() && model().originOf(*s.feature, steps()[base() - 1]->body, m).empty()) here.plane = m.frame; // it went with its part
        if (visible(int(i)) && !folded("s" + std::to_string(s.feature->id))) addConstruction(here, (s.isPlane() ? kPlaneBit : kCurveBit) | std::uint32_t(list.size()), *all, *all);
    }
    if (all->triangles.empty() && !all->canvases.empty()) { // a picture alone, or with sketches
        if (all->curves.empty()) for (int k = 0; k < 3; ++k) { all->min[k] = 1e30f; all->max[k] = -1e30f; }
        for (const auto& c : all->canvases) for (const auto& p : c.at) for (int k = 0; k < 3; ++k) { all->min[k] = std::min(all->min[k], p[k]); all->max[k] = std::max(all->max[k], p[k]); }
    } else if (all->triangles.empty() && all->curves.empty() && !all->frames.empty()) { // the camera looks at the first plane
        for (int k = 0; k < 3; ++k) { all->min[k] = 1e30f; all->max[k] = -1e30f; }
        for (const auto& c : all->frames) for (int k = 0; k < 3; ++k) { all->min[k] = std::min({all->min[k], c.a[k], c.b[k]}); all->max[k] = std::max({all->max[k], c.a[k], c.b[k]}); }
    }
    return all;
}
void Document::refresh(bool changed) {
    m_last = {};
    m_scene->setMesh(mesh(shown()), changed);
    paintBodies();
}

bool Document::item(std::uint32_t id, Item& out) const {
    if (id & (kAreaBit | kCurveBit)) {
        const auto& all = id & kAreaBit ? m_areas : m_curves;
        const size_t i = id & 0xFFFFF;
        if (i < 1 || i > all.size()) return false;
        out = all[i - 1];
        return true;
    }
    if (isPlaneId(id)) {
        const size_t i = id & ~kPlaneBit;
        if (i < 1 || i > m_planes.size()) return false;
        out = m_planes[i - 1];
        return true;
    }
    const Body& b = shown();
    if (b.empty()) return false;
    TopTools_IndexedMapOfShape map;
    TopExp::MapShapes(b.shape, id & kEdgeBit ? TopAbs_EDGE : TopAbs_FACE, map);
    const int i = int(id & ~kEdgeBit);
    if (i < 1 || i > map.Extent()) return false;
    if (id & kEdgeBit) { const auto e = TopoDS::Edge(map(i)); out.name = "e:" + edgeName(b, e); out.near = middle(e); }
    else { out.name = "f:" + b.names[size_t(i - 1)]; out.near = middle(TopoDS::Face(map(i))); }
    return true;
}
std::uint32_t Document::idOf(const Item& item) const {
    const char kind = item.name[0];
    if (kind == 'r' || kind == 'c' || kind == 'w' || kind == 'x') {
        const auto& all = kind == 'r' ? m_areas : kind == 'w' ? m_planes : m_curves;
        std::uint32_t best = 0;
        double nearest = 1e300;
        for (size_t i = 0; i < all.size(); ++i) if (all[i].name == item.name && all[i].near.Distance(item.near) < nearest) { nearest = all[i].near.Distance(item.near); best = std::uint32_t(i + 1); }
        return best ? best | (kind == 'r' ? kAreaBit : kind == 'w' ? kPlaneBit : kCurveBit) : 0;
    }
    const Body& b = shown();
    if (b.empty() || (kind != 'f' && kind != 'e')) return 0;
    TopTools_IndexedMapOfShape map;
    TopExp::MapShapes(b.shape, kind == 'e' ? TopAbs_EDGE : TopAbs_FACE, map);
    const std::string name = item.name.substr(2);
    const TopoDS_Shape s = kind == 'e' ? TopoDS_Shape(findEdge(b, name, item.near)) : TopoDS_Shape(findFace(b, name, item.near));
    return s.IsNull() ? 0 : std::uint32_t(map.FindIndex(s)) | (kind == 'e' ? kEdgeBit : 0);
}

TopoDS_Shape Document::shapeOf(std::uint32_t id) const {
    const size_t i = id & (isPlaneId(id) ? ~kPlaneBit : 0xFFFFF);
    if (i < 1) return {};
    if (const Item* on = isPlaneId(id) && i <= m_planes.size() ? &m_planes[i - 1] : id & kCurveBit && i <= m_curves.size() && m_curves[i - 1].name[0] == 'x' ? &m_curves[i - 1] : nullptr) { // without an end, as far as measuring goes
        const int at = model().find(std::atoi(on->name.c_str() + 2));
        if (at < 0) return {};
        const Step& s = *steps()[size_t(at)];
        if (Mount m; s.isOrigin() && model().originOf(*s.feature, steps()[base() - 1]->body, m).empty()) return BRepBuilderAPI_MakeEdge(gp_Lin(m.frame.Axis()), -kEndless, kEndless).Edge();
        if (s.isAxis()) return BRepBuilderAPI_MakeEdge(gp_Lin(s.axis), -kEndless, kEndless).Edge();
        return BRepBuilderAPI_MakeFace(gp_Pln(s.plane), -kEndless, kEndless, -kEndless, kEndless).Face();
    }
    if (isPlaneId(id)) return {};
    if (id & kPointBit) return i > m_points.size() ? TopoDS_Shape() : TopoDS_Shape(BRepBuilderAPI_MakeVertex(m_points[i - 1]).Vertex());
    if (id & (kAreaBit | kCurveBit)) {
        const auto& all = id & kAreaBit ? m_areas : m_curves;
        if (i > all.size()) return {};
        const Item& item = all[i - 1];
        const size_t colon = item.name.find(':', 2);
        const int at = model().find(std::atoi(item.name.c_str() + 2));
        if (at < 0 || colon == std::string::npos || !steps()[size_t(at)]->sketch) return {};
        const Step& s = *steps()[size_t(at)];
        const std::string rest = item.name.substr(colon + 1);
        if (id & kCurveBit) { const auto* c = s.sketch->curve(std::atoi(rest.c_str())); return c ? TopoDS_Shape(curveEdge(*s.sketch, *c, s.plane)) : TopoDS_Shape(); }
        if (rest[0] == 't') {
            TopoDS_Compound parts;
            BRep_Builder builder;
            builder.MakeCompound(parts);
            for (const auto& r : *s.regions) if (r.key == rest) builder.Add(parts, profileFace(*s.sketch, r, s.plane).face);
            return parts;
        }
        for (const auto& r : *s.regions) if (r.key == rest && item.near.Distance({r.inside.x, r.inside.y, 0}) < 1e-9) return profileFace(*s.sketch, r, s.plane).face;
        return {};
    }
    const Body& b = shown();
    if (b.empty()) return {};
    TopTools_IndexedMapOfShape map;
    TopExp::MapShapes(b.shape, id & kEdgeBit ? TopAbs_EDGE : TopAbs_FACE, map);
    return int(i) > map.Extent() ? TopoDS_Shape() : map(int(i));
}
bool Document::stepPlane(int step, gp_Dir& up, double& at) const {
    if (meshOnly() || step < 0 || size_t(step) >= steps().size() || !steps()[size_t(step)]->isPlane() || !steps()[size_t(step)]->stands()) return false;
    up = steps()[size_t(step)]->plane.Direction();
    at = gp_Vec(gp_Pnt(), steps()[size_t(step)]->plane.Location()).Dot(gp_Vec(up));
    return true;
}
bool Document::facePlane(std::uint32_t id, int revision, gp_Dir& up, double& at) const {
    if (meshOnly() || revision != m_scene->content().revision || (id & (kEdgeBit | kAreaBit | kCurveBit | kPointBit))) return false;
    if (Item on; isPlaneId(id)) {
        return item(id, on) && stepPlane(model().find(std::atoi(on.name.c_str() + 2)), up, at);
    }
    const TopoDS_Shape s = shapeOf(id);
    ProfileFace p;
    if (s.IsNull() || s.ShapeType() != TopAbs_FACE || !profileFace(shown(), TopoDS::Face(s), p)) return false;
    up = p.up;
    at = gp_Vec(gp_Pnt(), middle(TopoDS::Face(s))).Dot(gp_Vec(up));
    return true;
}
Measured Document::measured(const std::vector<std::uint32_t>& ids, int revision) const {
    if (meshOnly() || revision != m_scene->content().revision) return {};
    std::vector<TopoDS_Shape> items;
    for (const auto id : ids) if (const TopoDS_Shape s = shapeOf(id); !s.IsNull()) items.push_back(s);
    return measure(items);
}

std::vector<std::uint32_t> Document::areaIds(int step, const std::string& text) {
    std::vector<std::uint32_t> ids;
    if (meshOnly() || step < 1 || step >= int(steps().size())) return ids;
    if (!visible(step)) { // hidden, because an earlier step was made from it; now the next one is
        m_lit = steps()[size_t(step)]->feature->id;
        refresh();
    }
    std::istringstream in(text);
    std::string key;
    double x, y;
    while (in >> key >> x >> y) if (const auto id = idOf({"", "r:" + std::to_string(steps()[size_t(step)]->feature->id) + ":" + key, gp_Pnt(x, y, 0)})) ids.push_back(id);
    return ids;
}

std::uint32_t Document::centreOf(const std::vector<std::uint32_t>& areas) const {
    std::string of; // "c:3:"
    for (const auto id : areas) {
        Item area;
        if (!(id & kAreaBit) || !item(id, area)) return 0;
        const std::string sketch = "c" + area.name.substr(1, area.name.find(':', 2));
        if (!of.empty() && sketch != of) return 0;
        of = sketch;
    }
    std::uint32_t found = 0;
    if (!of.empty()) for (size_t i = 0; i < m_curves.size(); ++i) {
        if (m_curves[i].name.compare(0, of.size(), of) != 0) continue;
        const int step = model().find(std::atoi(of.c_str() + 2));
        const auto* c = step < 0 || !steps()[size_t(step)]->sketch ? nullptr : steps()[size_t(step)]->sketch->curve(std::atoi(m_curves[i].name.c_str() + of.size()));
        if (!c || !c->centre) continue;
        if (found) return 0; // it is not clear which one is meant
        found = kCurveBit | std::uint32_t(i + 1);
    }
    return found;
}

std::vector<std::uint32_t> Document::idsOf(const std::string& entry) const {
    std::vector<std::uint32_t> ids;
    if (meshOnly() || entry.size() < 2) return ids;
    if (entry[0] == 's') {
        const std::string id = entry.substr(1) + ":";
        for (const auto* all : {&m_areas, &m_curves, &m_planes}) for (size_t i = 0; i < all->size(); ++i)
            if ((*all)[i].name.compare(2, id.size(), id) == 0) ids.push_back((all == &m_areas ? kAreaBit : all == &m_planes ? kPlaneBit : kCurveBit) | std::uint32_t(i + 1));
        return ids;
    }
    const auto hidden = hiddenBodies();
    if (entry[0] != 'b' || std::find(hidden.begin(), hidden.end(), entry) != hidden.end()) return ids;
    const auto keys = shownBodies();
    const Body& b = shown();
    TopTools_IndexedMapOfShape solids, faces;
    if (!b.empty()) { TopExp::MapShapes(b.shape, TopAbs_SOLID, solids); TopExp::MapShapes(b.shape, TopAbs_FACE, faces); }
    for (int i = 1; i <= solids.Extent() && size_t(i) <= keys.size(); ++i) if (keys[size_t(i - 1)] == entry)
        for (TopExp_Explorer f(solids(i), TopAbs_FACE); f.More(); f.Next()) ids.push_back(std::uint32_t(faces.FindIndex(f.Current())));
    return ids;
}

std::vector<std::string> Document::shownBodies() const { return meshOnly() ? std::vector<std::string>{"b0"} : shown().empty() ? std::vector<std::string>() : keysOf(steps()[base() - 1]->body, hiddenBodies()); }
std::vector<std::string> Document::bodiesOf(const std::vector<std::uint32_t>& ids) const {
    std::vector<std::string> found;
    const auto content = m_scene->content();
    if (!content.mesh) return found;
    const std::set<std::uint32_t> wanted(ids.begin(), ids.end());
    const auto keys = shownBodies();
    const Mesh& m = *content.mesh;
    for (size_t i = 0; i < m.bodies.size() && i < keys.size(); ++i) {
        const MeshBody& b = m.bodies[i];
        const auto face = m.triangles.begin() + b.first;
        const auto edge = m.segments.begin() + b.line;
        if (std::any_of(face, face + b.count, [&](const TriVertex& v) { return wanted.count(v.id); }) || std::any_of(edge, edge + b.lines, [&](const Segment& l) { return wanted.count(l.id); })) found.push_back(keys[i]);
    }
    return found;
}

// ---- the Render mode ---------------------------------------------------------------

std::vector<MeshBody> Document::painted(const Mesh& mesh, const std::vector<std::string>& keys) const {
    auto bodies = mesh.bodies;
    for (size_t i = 0; i < bodies.size() && i < keys.size(); ++i) readPaint(look("paint." + keys[i]), bodies[i].paint);
    return bodies;
}
void Document::paintBodies() { if (const auto c = m_scene->content(); c.mesh) m_scene->setBodies(painted(*c.mesh, shownBodies())); }

StudioLook Document::studio() const {
    StudioLook s;
    const auto number = [&](const char* key, double usual, double low, double high) {
        const std::string t = look(key);
        std::istringstream in(t);
        in.imbue(std::locale::classic());
        double v = usual;
        return t.empty() || !(in >> v) || !(v >= low && v <= high) ? usual : v;
    };
    s.backdrop = Backdrop(int(number("render.backdrop", 0, 0, int(Backdrop::Count) - 1)));
    s.light = float(number("render.light", 0, -360, 360));
    s.bright = float(number("render.bright", 1, 0.2, 3));
    s.floor = look("render.floor") != "0";
    return s;
}
std::string Document::render(const std::string& command) {
    std::istringstream in(command);
    std::string what, id, rest;
    in >> what;
    if (what == "paint") {
        in >> id;
        std::getline(in >> std::ws, rest);
        Paint p;
        if (rest != "none" && !readPaint(rest, p)) return "There is no such material.";
        const auto shown = shownBodies();
        std::map<std::string, std::string> values;
        std::istringstream list(id);
        if (id == "-") for (const auto& k : shown) values["paint." + k] = rest == "none" ? "" : rest;
        else for (std::string k; std::getline(list, k, ',');) if (std::find(shown.begin(), shown.end(), k) != shown.end()) values["paint." + k] = rest == "none" ? "" : rest;
        if (values.empty()) return "It does not exist any more.";
        if (std::all_of(values.begin(), values.end(), [&](const auto& v) { return look(v.first) == v.second; })) return {};
        if (meshOnly()) for (const auto& [k, v] : values) m_looks[k] = v;
        else { State next = m_history[m_now]; const int editing = m_editing; setLook(next, values); record(std::move(next)); m_editing = editing; }
        paintBodies();
        return {};
    }
    in >> rest;
    if (what != "backdrop" && what != "light" && what != "bright" && what != "floor") return "Unknown command.";
    if (rest.empty() || rest.find_first_not_of("0123456789.-") != std::string::npos) return "This is not a number.";
    if (meshOnly()) m_looks["render." + what] = rest; else for (auto& s : m_history) setLook(s, {{"render." + what, rest}}); // no step to undo
    return {};
}

// ---- commands --------------------------------------------------------------------

std::string Document::offer(const std::string& data, const std::string& name, double& beside) {
    beside = 0;
    if (meshOnly()) return kNoMesh;
    std::string error;
    const auto other = open(data, error);
    if (!other) return error;
    if (other->meshOnly()) return other->note().empty() ? "This file can only be looked at." : other->note();
    const Body& body = other->shown();
    if (body.empty()) return "There is no body in this file.";
    Offer o{std::make_shared<const Body>(body), name.empty() ? "Part" : name, {}, {}, {}, {}};
    for (char& c : o.name) if ((unsigned char)c < 32) c = ' '; // the name becomes a line of the file
    const auto tree = other->browser();
    for (const auto& k : other->shownBodies()) {
        const auto e = std::find_if(tree.begin(), tree.end(), [&](const Entry& t) { return t.id == k; });
        o.looks.push_back({e == tree.end() ? "" : e->name, other->look("paint." + k)});
    }
    m_offer = std::move(o);
    m_last = {};
    const auto side = [](const Body& b, bool right) {
        Bnd_Box box;
        BRepBndLib::AddOptimal(b.shape, box, Standard_False, Standard_False);
        return right ? box.CornerMax().X() : box.CornerMin().X();
    };
    if (!shown().empty()) beside = std::ceil((side(shown(), true) - side(body, false)) / 5 + 1) * 5;
    return {};
}
std::string Document::offerPicture(int width, int height, std::vector<std::uint8_t> rgba) {
    if (meshOnly()) return kNoMesh;
    Offer o;
    o.picture = Picture::make(width, height, std::move(rgba));
    if (!o.picture) return "This picture cannot be used.";
    m_offer = std::move(o);
    m_last = {};
    return {};
}
std::string Document::offerSvg(const std::string& file, const std::string& name, Dot& size, bool* texts) {
    if (meshOnly()) return kNoMesh;
    SvgDrawing svg;
    if (const auto e = readSvg(file, svg); !e.empty()) return e;
    if (texts) *texts = svg.texts;
    Offer o;
    o.name = name.empty() ? "SVG" : name;
    for (char& c : o.name) if ((unsigned char)c < 32) c = ' ';
    o.svg = std::make_shared<const Sketch>(std::move(svg.sketch));
    o.size = size = svg.size;
    if (o.size.x < 1e-6) o.size.x = o.size.y; // an upright line: its height is what can be changed
    size = o.size;
    m_offer = std::move(o);
    m_last = {};
    return {};
}
std::string Document::loosen(int step) {
    if (meshOnly() || step < 1 || step >= int(steps().size()) || !steps()[size_t(step)]->isSvg()) return "This is not an SVG.";
    const Step& s = *steps()[size_t(step)];
    if (!s.sketch) return s.error.empty() ? "This SVG is suppressed." : s.error;
    auto f = std::make_shared<Feature>(*s.feature);
    f->kind = "sketch";
    f->sketch = *s.sketch;
    for (const char* k : {"name", "size", "width", "x", "y", "angle", "flip"}) f->values.erase(k);
    Step next = model().compute(f, size_t(step));
    if (!next.error.empty()) return next.error;
    commit(changed(step, std::make_shared<const Step>(std::move(next))));
    return {};
}
void Document::nameParts(State& s, const Step& inserted) const {
    const std::string first = "b" + std::to_string(inserted.feature->id);
    const auto keyAt = [&](size_t i) { return i ? first + "." + std::to_string(i + 1) : first; };
    const auto taken = [&](const std::string& name) {
        const auto& values = steps()[0]->feature->values;
        return std::any_of(values.begin(), values.end(), [&](const auto& v) { return v.first.rfind("name.", 0) == 0 && v.second == name; });
    };
    std::string name = m_offer.name;
    for (int n = 2; taken(name); ++n) name = m_offer.name + " " + std::to_string(n);
    std::map<std::string, std::string> values;
    std::string group;
    if (m_offer.looks.size() > 1) { // several bodies stay together as a component
        int n = 1;
        while (!look("group.g" + std::to_string(n)).empty()) ++n;
        group = "g" + std::to_string(n);
        values["group." + group] = "component";
        values["name." + group] = name;
    }
    for (size_t i = 0; i < m_offer.looks.size(); ++i) {
        const auto& [own, paint] = m_offer.looks[i];
        values["name." + keyAt(i)] = group.empty() ? name : own;
        values["in." + keyAt(i)] = group;
        values["paint." + keyAt(i)] = paint;
    }
    setLook(s, values);
}
void Document::withComponent(Feature& f) const {
    f.items.erase(std::remove_if(f.items.begin(), f.items.end(), [](const Item& i) { return i.role == "body"; }), f.items.end());
    const auto from = f.with("from");
    if (!from.empty()) for (auto& i : wholeComponent(pickedOf(*from[0]))) f.items.push_back(std::move(i));
}

std::string Document::feature(int step, const std::string& spec, int revision, std::shared_ptr<Feature>& out) const {
    if (meshOnly()) return kNoMesh;
    if (step >= int(steps().size()) || step == 0) return "This step cannot be changed.";
    if (revision != m_scene->content().revision) return "The part changed in the meantime. Select again.";
    out = step < 0 ? std::make_shared<Feature>() : std::make_shared<Feature>(*steps()[size_t(step)]->feature);
    if (step < 0) out->id = model().nextId();
    std::istringstream lines(spec);
    for (std::string line; std::getline(lines, line);) {
        const size_t is = line.find('=');
        if (is == std::string::npos) continue;
        const std::string key = line.substr(0, is), value = line.substr(is + 1);
        if (key == "kind") { out->kind = value; continue; }
        if (key == "offer") { if (value == "1" && m_offer.body) { out->part = m_offer.body; out->values["name"] = m_offer.name; } else if (value == "1" && m_offer.svg) { out->sketch = *m_offer.svg; out->values["name"] = m_offer.name; out->values["size"] = std::to_string(m_offer.size.x); } else if (value == "1" && m_offer.picture) out->picture = m_offer.picture; continue; }
        if (key[0] != '@') { out->values[key] = value; continue; }
        const std::string role = key.substr(1);
        const std::vector<Item> old = out->items;
        out->items.erase(std::remove_if(out->items.begin(), out->items.end(), [&](const Item& i) { return i.role == role; }), out->items.end());
        std::istringstream words(value);
        for (std::string w; words >> w;) {
            Item i;
            if (w.size() > 2 && w[1] == ':') {
                i.name = w;
                for (const auto& o : old) if (o.role == role && o.name == w) i.near = o.near; // not in the view, but as it was
            }
            else if (!item(std::uint32_t(std::strtoul(w.c_str(), nullptr, 10)), i)) return "Select an item first.";
            i.role = role;
            out->items.push_back(std::move(i));
        }
    }
    if (out->kind == "align" && spec.find("@from=") != std::string::npos) withComponent(*out);
    if (Step now; now.feature = out, now.isAssembly()) if (const auto why = assembled(step, *out); !why.empty()) return why;
    if (step < 0 && !out->value("operation").empty()) { // hidden bodies are left alone
        std::string skip;
        for (const auto& k : hiddenBodies()) skip += (skip.empty() ? "" : " ") + k;
        if (!skip.empty()) out->values["skip"] = skip;
    }
    if (out->value("operation") == "auto") { // out of a face adds material, into it or through all takes it away
        const auto from = out->with("profile");
        const bool body = !model().steps[base() - 1]->body.empty();
        bool face = !from.empty() && body;
        for (const Item* i : from) {
            if (i->name[0] == 'f') continue;
            const int at = model().find(std::atoi(i->name.c_str() + 2));
            const auto on = at < 0 ? std::vector<const Item*>() : steps()[size_t(at)]->feature->with("plane");
            face = face && !on.empty() && on[0]->name[0] == 'f';
        }
        const Value d = parameters().value(out->value("distance", "1"));
        const std::string way = out->value("direction", "one");
        out->values["operation"] = out->kind == "extrude" && (out->value("extent") == "all" ? body : face && way == "one" && d.ok() && d.number < 0) ? "cut" : "join";
    }
    return {};
}

std::string Document::apply(int step, const std::string& spec, int revision, bool preview) {
    const std::string key = std::to_string(step) + "|" + std::to_string(revision) + "|" + spec;
    if (m_last.key != key || !m_last.step.feature) {
        m_last = {};
        std::shared_ptr<Feature> f;
        if (const auto e = feature(step, spec, revision, f); !e.empty()) { m_scene->setPreview(nullptr); return e; }
        m_last.step = model().compute(f, step < 0 ? base() : size_t(step));
        if (m_last.step.error.empty()) {
            const Body& now = seen(m_last.step.body);
            auto mesh = std::make_shared<Mesh>(*buildMesh(now.shape));
            mesh->bodies = painted(*mesh, keysOf(m_last.step.body, hiddenBodies()));
            if (m_last.step.isConstruction()) addConstruction(m_last.step, 0, m_scene->content().mesh ? *m_scene->content().mesh : *mesh, *mesh);
            if (m_last.step.isSvg()) addCurves(m_last.step, *mesh);
            m_last.mesh = mesh;
            if (!now.empty() && m_last.mesh->triangles.empty()) m_last.step.error = "The result cannot be displayed. The part is unchanged.";
        }
        m_last.key = key;
    }
    if (!m_last.step.error.empty()) { m_scene->setPreview(nullptr); return m_last.step.error; }
    if (preview) { m_scene->setPreview(m_last.mesh); return {}; }
    if (step < 0 && steps().size() >= kMaxSteps) return "The timeline is full.";
    const auto next = std::make_shared<const Step>(std::move(m_last.step));
    State state = changed(step, next);
    if (step < 0 && next->feature->part) nameParts(state, *next);
    if (next->feature->part || next->feature->picture || next->isSvg()) m_offer = {};
    commit(std::move(state));
    return {};
}
void Document::addCurves(const Step& s, Mesh& to) const {
    if (!s.sketch) return;
    const double fine = fineness(*s.sketch) * 2;
    to.through = true;
    if (to.triangles.empty()) for (int k = 0; k < 3; ++k) { to.min[k] = 1e30f; to.max[k] = -1e30f; }
    for (const auto& c : s.sketch->curves) {
        const Track track(*s.sketch, c);
        Segment l{};
        const auto row = polyline(track, 0, track.end, fine);
        for (size_t i = 0; i < row.size(); ++i) {
            const gp_Pnt p = place(s.plane, row[i]);
            std::copy(l.b, l.b + 3, l.a);
            l.b[0] = float(p.X()); l.b[1] = float(p.Y()); l.b[2] = float(p.Z());
            for (int k = 0; k < 3; ++k) { to.min[k] = std::min(to.min[k], l.b[k]); to.max[k] = std::max(to.max[k], l.b[k]); }
            if (i) to.frames.push_back(l);
        }
    }
}
std::string Document::pulled(int step, const std::string& spec, int revision) {
    std::shared_ptr<Feature> f;
    if (const auto e = feature(step, spec, revision, f); !e.empty()) return e;
    const auto on = m_scene->content().mesh;
    if (!on) return kNoMesh;
    const auto fresh = [&] {
        auto mesh = std::make_shared<Mesh>();
        mesh->through = true; // a cut goes into the body
        mesh->triangles = on->triangles;
        mesh->segments = on->segments;
        mesh->bodies = on->bodies;
        std::copy(on->min, on->min + 3, mesh->min);
        std::copy(on->max, on->max + 3, mesh->max);
        return mesh;
    };
    if (f->kind == "svg") {
        const size_t count = step < 0 ? base() : size_t(step);
        Step s;
        s.feature = f;
        if (const auto e = model().placeSvg(*f, model().steps[count - 1]->body, count, s); !e.empty()) return e;
        auto mesh = fresh();
        addCurves(s, *mesh);
        m_scene->setPreview(mesh);
        return {};
    }
    if (f->kind != "extrude" || f->value("extent") == "all") return "Only an extrusion with a distance can be shown soon.";
    std::string key = std::to_string(step) + "|" + std::to_string(revision);
    std::istringstream lines(spec);
    for (std::string line; std::getline(lines, line);) if (line[0] == '@') key += "\n" + line;
    if (key != m_flatsKey) {
        m_flats.clear();
        m_flatsKey.clear();
        std::vector<ProfileFace> faces;
        const size_t count = step < 0 ? base() : size_t(step);
        if (const auto e = model().profiles(*f, model().steps[count - 1]->body, count, false, faces); !e.empty()) return e;
        for (const auto& p : faces) m_flats.push_back({buildMesh(p.face), p.up});
        m_flatsKey = key;
    }
    const std::string way = f->value("direction", "one");
    const Value d = parameters().value(f->value("distance")), other = way == "two" ? parameters().value(f->value("distance2")) : Value{};
    if (!d.ok() || !other.ok() || std::abs(d.number) > 1e5 || std::abs(other.number) > 1e5) return "Enter a distance.";
    const double to = way == "symmetric" ? d.number / 2 : d.number, from = way == "symmetric" ? -to : way == "two" ? -other.number : 0;
    auto mesh = fresh();
    const bool none = on->triangles.empty() && on->curves.empty();
    if (none) for (int k = 0; k < 3; ++k) { mesh->min[k] = 1e30f; mesh->max[k] = -1e30f; }
    for (const auto& flat : m_flats) {
        const float up[3] = {float(flat.up.X()), float(flat.up.Y()), float(flat.up.Z())};
        const auto at = [&](const float* p, double h, float* q) { for (int k = 0; k < 3; ++k) { q[k] = p[k] + up[k] * float(h); mesh->min[k] = std::min(mesh->min[k], q[k]); mesh->max[k] = std::max(mesh->max[k], q[k]); } };
        for (const double h : {from, to}) {
            for (auto v : flat.mesh->triangles) { at(v.p, h, v.p); v.id = 0; mesh->planes.push_back(v); }
            for (auto s : flat.mesh->segments) { at(s.a, h, s.a); at(s.b, h, s.b); s.id = 0; mesh->frames.push_back(s); }
        }
        for (const auto& s : flat.mesh->segments) {
            float c[4][3];
            at(s.a, from, c[0]); at(s.b, from, c[1]); at(s.b, to, c[2]); at(s.a, to, c[3]);
            const float x = s.b[0] - s.a[0], y = s.b[1] - s.a[1], z = s.b[2] - s.a[2];
            for (const int k : {0, 1, 2, 0, 2, 3}) mesh->planes.push_back({{c[k][0], c[k][1], c[k][2]}, {y * up[2] - z * up[1], z * up[0] - x * up[2], x * up[1] - y * up[0]}, 0});
        }
    }
    m_scene->setPreview(mesh);
    return {};
}
bool Document::works(int step, const std::string& spec, int revision) const {
    std::shared_ptr<Feature> f;
    return feature(step, spec, revision, f).empty() && model().compute(f, step < 0 ? base() : size_t(step)).error.empty();
}
std::vector<double> Document::shellLimits(int step) const {
    const size_t count = step < 0 ? base() : size_t(step);
    return count ? tabcad::shellLimits(model().steps[count - 1]->body.shape) : std::vector<double>();
}
bool Document::darken() {
    if (!m_lit) return false;
    m_lit = 0;
    refresh();
    return true;
}
void Document::endPreview() {
    m_scene->setPreview(nullptr);
    m_last = {};
    m_driven = {};
    m_flats.clear();
    m_flatsKey.clear();
}

Document::State Document::changed(int step, StepPtr next) const {
    State s = m_history[m_now];
    auto& steps = s.model.steps;
    if (step < 0) { // its id can be the one of a step that was deleted
        std::map<std::string, std::string> old;
        const std::string id = std::to_string(next->feature->id);
        for (const auto& [k, v] : steps[0]->feature->values) for (const char* w : {".s", ".b"}) if (const size_t p = k.find(w); p != std::string::npos && (k.substr(p + 2) == id || k.compare(p + 2, id.size() + 1, id + ".") == 0)) old[k] = "";
        if (!old.empty()) setLook(s, old);
        step = s.at + 1; steps.insert(steps.begin() + step, std::move(next)); s.at = step; }
    else steps[size_t(step)] = std::move(next);
    s.model.computeFrom(size_t(step) + 1, true);
    return s;
}
void Document::commit(State state) {
    record(std::move(state));
    refresh();
}
void Document::record(State state) {
    m_lit = 0;
    m_history.resize(m_now + 1);
    m_history.push_back(std::move(state));
    if (m_history.size() > kMaxHistory) m_history.erase(m_history.begin());
    m_now = m_history.size() - 1;
    m_editing = -1;
}
std::string Document::travel(int by) {
    if (meshOnly() || (by < 0 ? !canUndo() : !canRedo())) return "Nothing to change.";
    m_now = size_t(int(m_now) + by);
    m_editing = -1;
    m_chosen = {};
    refresh();
    return {};
}

std::string Document::goTo(int step) {
    if (meshOnly() || step < 0 || step >= int(steps().size()) || (step == this->step() && m_editing < 0)) return "Nothing to change.";
    m_editing = -1;
    const int old = m_history[m_now].at;
    m_history[m_now].at = step;
    refresh();
    if (!shown().empty() && m_scene->content().mesh->triangles.empty()) { m_history[m_now].at = old; refresh(); return "This step is damaged and cannot be shown."; }
    return {};
}

std::string Document::edit(int step) {
    if (meshOnly() || step < 1 || step >= int(steps().size())) return "This step cannot be changed.";
    m_editing = step;
    refresh();
    return {};
}
void Document::endEdit() {
    if (m_editing < 0) return;
    m_editing = -1;
    refresh();
}
std::string Document::describe(int step) const {
    if (meshOnly() || step < 0 || step >= int(steps().size())) return {};
    const Feature& f = *steps()[size_t(step)]->feature;
    std::string t = "kind=" + f.kind + "\n", role;
    for (const auto& [k, v] : f.values) t += k + "=" + v + "\n";
    for (const auto& i : f.items) {
        if (i.role != role) { t += (role.empty() ? "@" : "\n@") + i.role + "="; role = i.role; } else t += " ";
        const std::uint32_t id = idOf(i);
        t += id ? std::to_string(id) : i.name;
    }
    return t;
}

std::string Document::remove(int step) {
    if (meshOnly() || step < 1 || step >= int(steps().size())) return "This step cannot be deleted.";
    State s = m_history[m_now];
    s.model.steps.erase(s.model.steps.begin() + step);
    if (s.at >= step) --s.at;
    s.model.computeFrom(size_t(step), true);
    commit(std::move(s));
    return {};
}
std::string Document::suppress(int step, bool on) {
    if (meshOnly() || step < 1 || step >= int(steps().size())) return "This step cannot be suppressed.";
    auto f = std::make_shared<Feature>(*steps()[size_t(step)]->feature);
    f->suppressed = on;
    commit(changed(step, std::make_shared<const Step>(model().compute(f, size_t(step)))));
    return {};
}
std::string Document::show(int step, bool on) {
    if (meshOnly() || step < 1 || step >= int(steps().size()) || !(steps()[size_t(step)]->isSketch() || steps()[size_t(step)]->isConstruction())) return "This is not a sketch.";
    auto s = std::make_shared<Step>(*steps()[size_t(step)]);
    auto f = std::make_shared<Feature>(*s->feature);
    f->values["visible"] = on ? "1" : "0";
    s->feature = f;
    m_history[m_now].model.steps[size_t(step)] = s;
    refresh();
    return {};
}

// ---- parameters -------------------------------------------------------------------

std::string Document::setParameter(int index, const std::string& name, const std::string& text) {
    if (meshOnly()) return kNoMesh;
    auto items = parameters().items;
    if (index < 0 || index > int(items.size())) return "This parameter does not exist.";
    if (const auto e = parameters().check(size_t(index), name, text); !e.empty()) return e;
    State s = m_history[m_now];
    if (index == int(items.size())) s.model.parameters.items.push_back({name, text});
    else {
        const std::string old = items[size_t(index)].name;
        if (old != name) s.model.rename(old, name);
        s.model.parameters.items[size_t(index)] = {name, text};
    }
    s.model.computeFrom(1, false);
    commit(std::move(s));
    return {};
}
std::string Document::removeParameter(int index) {
    if (meshOnly() || index < 0 || index >= int(parameters().items.size())) return "This parameter does not exist.";
    const std::string name = parameters().items[size_t(index)].name;
    if (model().mentions(name)) return "\"" + name + "\" is still used.";
    State s = m_history[m_now];
    s.model.parameters.items.erase(s.model.parameters.items.begin() + index);
    commit(std::move(s));
    return {};
}

// ---- sketches ------------------------------------------------------------------------

std::string Document::beginSketch(const std::string& spec, int revision, std::string& text) {
    std::shared_ptr<Feature> f;
    if (const auto e = feature(-1, "kind=sketch\n" + spec, revision, f); !e.empty()) return e;
    const Step s = model().compute(f, base());
    if (!s.error.empty()) return s.error;
    if (const auto on = f->with("plane"); on[0]->name[0] == 'f') { // the outline of the face helps to place things
        const TopoDS_Face face = findFace(shown(), on[0]->name.substr(2), on[0]->near);
        ProfileFace p;
        profileFace(shown(), face, p);
        for (const auto& [e, n] : p.edges) {
            Projection follow;
            const TopoDS_Edge edge = TopoDS::Edge(e);
            if (tabcad::project(f->sketch, s.plane, edge, follow.id)) { follow.edge = {"", "e:" + edgeName(shown(), edge), middle(edge)}; f->projections.push_back(follow); }
        }
    }
    m_draft = f;
    m_draftStep = -1;
    m_draftPlane = s.plane;
    m_draftText = text = f->sketch.text();
    return {};
}
std::string Document::editSketch(int step, std::string& text) {
    if (meshOnly() || step < 1 || step >= int(steps().size()) || steps()[size_t(step)]->feature->kind != "sketch") return "This is not a sketch.";
    const Step& s = *steps()[size_t(step)];
    if (!s.sketch) return s.error.empty() ? "This sketch is suppressed." : s.error;
    m_draft = std::make_shared<Feature>(*s.feature);
    m_draftStep = step;
    m_draftPlane = s.plane;
    m_draftText = text = s.sketch->text();
    return edit(step);
}
std::string Document::project(const std::vector<std::uint32_t>& ids, int revision, std::string& text) {
    if (!m_draft || revision != m_scene->content().revision) return "Select again.";
    Sketch s;
    if (!Sketch::read(text, s)) return "The sketch is damaged.";
    auto next = m_draft->projections;
    TopTools_IndexedMapOfShape edges;
    if (!shown().empty()) TopExp::MapShapes(shown().shape, TopAbs_EDGE, edges);
    for (const auto id : ids) {
        Projection p;
        const int i = int(id & ~kEdgeBit);
        if (!(id & kEdgeBit) || i > edges.Extent() || !item(id, p.edge)) return "Select edges of the body.";
        if (std::any_of(next.begin(), next.end(), [&](const Projection& q) { return q.edge.name == p.edge.name && q.edge.near.Distance(p.edge.near) < 1e-6 && (s.curve(q.id) || s.point(q.id)); })) continue;
        if (!tabcad::project(s, m_draftPlane, TopoDS::Edge(edges(i)), p.id)) return "Only straight edges and circles parallel to the sketch can be projected.";
        next.push_back(std::move(p));
    }
    m_draft->projections = std::move(next);
    m_draftText = text = s.text();
    return {};
}
std::string Document::finishSketch(const std::string& text) {
    if (!m_draft) return "No sketch is open.";
    auto f = std::make_shared<Feature>(*m_draft);
    if (!Sketch::read(text, f->sketch)) return "The sketch is damaged.";
    const int at = m_draftStep;
    Step s = model().compute(f, at < 0 ? base() : size_t(at));
    if (!s.error.empty()) return s.error;
    m_draft = nullptr;
    m_draftStep = -1;
    m_draftText.clear();
    commit(changed(at, std::make_shared<const Step>(std::move(s))));
    return {};
}
void Document::cancelSketch() {
    m_draft = nullptr;
    m_draftStep = -1;
    m_draftText.clear();
    endEdit();
}

// ---- the 2D drawing ------------------------------------------------------------------

const Projector& Document::projector() {
    const Body& b = seen(body());
    if (!m_projector || !m_projector->of(b)) { m_projector = std::make_unique<Projector>(b); m_chosen.edges.clear(); }
    return *m_projector;
}
Plot Document::plot(bool withChosen) { return hasDrawing() ? tabcad::plot(*drawing(), projector(), withChosen ? m_chosen : Chosen{}) : Plot{}; }

std::vector<Dot> Document::edgeNear(Dot at, double reach) {
    Side side{};
    int edge = -1;
    if (!hasDrawing() || seen(body()).empty() || !edgeAt(*drawing(), projector(), at, reach, side, edge)) return {};
    return outline(*drawing(), projector(), side, edge);
}
std::string Document::draw(const std::string& command) {
    if (meshOnly()) return "Drawings need a body. Meshes cannot be used yet.";
    if (noBody()) return "There is no body to draw yet.";
    if (seen(body()).empty()) return "All bodies are hidden.";
    const size_t space = command.find(' ');
    const std::string what = command.substr(0, space), rest = space == std::string::npos ? "" : command.substr(space + 1);
    State next = m_history[m_now];
    const auto keep = [&](Drawing d) { next.drawing = std::make_shared<const Drawing>(std::move(d)); record(std::move(next)); return std::string(); };
    if (what == "open") { // "open 2026-12-24|Title", and lines of a title block to begin with; an existing drawing stays as it is
        if (hasDrawing()) return {};
        std::istringstream lines(rest);
        std::string first;
        std::getline(lines, first);
        const size_t bar = first.find('|');
        Drawing d = Drawing::standard(bar == std::string::npos ? first : first.substr(bar + 1));
        if (bar != std::string::npos) d.words["date"] = first.substr(0, bar);
        for (std::string l; std::getline(lines, l);) if (const size_t at = l.find(' '); at != std::string::npos) d.readBlock(l.substr(0, at), l.substr(at + 1));
        return keep(std::move(d));
    }
    if (!hasDrawing()) return "There is no drawing yet.";
    Drawing d = *drawing();
    const Projector& p = projector();
    std::istringstream in(rest);
    in.imbue(std::locale::classic());
    int n = 0;
    if (what == "clear") { m_chosen = {}; return {}; }
    if (what == "tap") {
        Dot at;
        double reach = 0;
        int dimension = 0;
        if (!(in >> at.x >> at.y >> reach >> dimension)) return "This is not a place on the paper.";
        Side side{};
        int edge = -1;
        const Plot now = tabcad::plot(d, p);
        const auto on = [&](bool wantDimension, bool line) {
            for (const auto& b : now.boxes)
                if (b.dimension == wantDimension && b.line == line && at.x > b.min.x - reach && at.x < b.max.x + reach && at.y > b.min.y - reach && at.y < b.max.y + reach) {
                    m_chosen = {};
                    (wantDimension ? m_chosen.dimension : m_chosen.view) = b.id;
                    return true;
                }
            return false;
        };
        if (dimension) {
            auto& picks = m_chosen.edges;
            if (picks.empty() && on(true, false)) return {}; // the number of a dimension that is there
            const bool hit = edgeAt(d, p, at, reach, side, edge);
            if (picks.empty() && !hit && on(true, true)) return {};
            m_chosen.view = m_chosen.dimension = -1;
            if (hit && picks.size() < 2 && (picks.empty() || picks[0].first == side)) {
                const auto same = std::find(picks.begin(), picks.end(), std::make_pair(side, edge));
                if (same == picks.end()) picks.emplace_back(side, edge); else picks.erase(same);
                return {};
            }
            if (picks.empty()) return {};
            std::vector<int> edges;
            for (const auto& e : picks) edges.push_back(e.second);
            DrawingDimension m;
            const std::string why = measure(d, p, picks[0].first, edges, at, m);
            picks.clear();
            if (!why.empty()) return why;
            d.dimensions.push_back(std::move(m));
            return keep(std::move(d));
        }
        m_chosen = {};
        on(true, false) || on(true, true) || on(false, false); // dimensions lie on top of the views
        return {};
    }
    if (what == "move") { // 1 = a dimension, 0 = a view
        int dimension = 0;
        Dot by;
        if (!(in >> dimension >> n >> by.x >> by.y) || !(std::abs(by.x) + std::abs(by.y) < 1e5)) return "This cannot be moved.";
        if (dimension) { for (auto& m : d.dimensions) if (m.id == n) { moveLabel(d, p, m, by); return keep(std::move(d)); } }
        else for (auto& v : d.views) if (int(v.side) == n) { moveView(d, v.side, by); return keep(std::move(d)); }
        return "This cannot be moved.";
    }
    if (what == "delete") {
        if (m_chosen.dimension >= 0) d.dimensions.erase(std::remove_if(d.dimensions.begin(), d.dimensions.end(), [&](const DrawingDimension& m) { return m.id == m_chosen.dimension; }), d.dimensions.end());
        else if (m_chosen.view >= 0) { if (d.views.size() < 2) return "A drawing needs at least one view."; n = m_chosen.view; }
        else return "Select a view or a dimension first.";
        if (m_chosen.dimension < 0) {
            d.views.erase(std::remove_if(d.views.begin(), d.views.end(), [&](const DrawingView& v) { return int(v.side) == n; }), d.views.end());
            d.dimensions.erase(std::remove_if(d.dimensions.begin(), d.dimensions.end(), [&](const DrawingDimension& m) { return int(m.side) == n; }), d.dimensions.end());
        }
        m_chosen = {};
        return keep(std::move(d));
    }
    if (what == "view") {
        if (!(in >> n) || n < 0 || n >= int(Side::Count)) return "There is no such view.";
        if (d.view(Side(n))) { m_chosen = {}; m_chosen.view = n; return draw("delete"); }
        DrawingView v;
        v.side = Side(n);
        d.views.push_back(v);
        return keep(std::move(d));
    }
    if (rest.find('\n') != std::string::npos) return "This is more than one line.";
    if (what == "add" || what == "remove") { // a field of the title block
        if (!blockField(rest)) return "There is no such field.";
        d.block.erase(std::remove(d.block.begin(), d.block.end(), rest), d.block.end());
        if (what == "add") d.block.push_back(rest);
    } else if (what == "standard") d.block = Drawing::standardBlock();
    else if (what == "paper") d.paper = rest;
    else if (what == "landscape") d.landscape = rest == "1";
    else if (what == "first") { // the views change sides
        d.firstAngle = rest == "1";
        for (auto& v : d.views) v.moved = {};
    } else if (what == "hidden") d.hidden = rest == "1";
    else if (what == "tangent") d.tangent = rest == "1";
    else if (what == "overall") d.setOverall(rest == "1");
    else if (what == "arrange") for (auto& v : d.views) v.moved = {};
    else if (what == "scale") { double s = 0; if (!(in >> s) || !(s >= 0 && s <= 1000)) return "This is not a scale."; d.scale = s; }
    else if (what == "block" || !d.readBlock(what, rest)) return "Unknown command.";
    if (d.text() == drawing()->text()) return {};
    return keep(std::move(d));
}

// ---- files --------------------------------------------------------------------------

std::vector<std::string> Document::labels() const {
    std::vector<std::string> l;
    if (!meshOnly()) for (size_t i = 0; i < steps().size(); ++i) l.push_back(title(int(i)));
    return l;
}
// An opened mesh is what it is; its quality cannot change.
std::shared_ptr<const Mesh> Document::printed(Quality quality) {
    return meshOnly() ? m_scene->content().mesh : seen(body()).empty() ? nullptr : meshFor(seen(body()).shape, quality);
}
std::string Document::exportMesh(MeshFormat format, Quality quality) {
    const auto m = printed(quality);
    return m ? meshBytes(*m, format) : std::string();
}
PrintCheck Document::printCheck(Quality quality) {
    const auto m = printed(quality);
    return m ? checkForPrint(*m) : PrintCheck{};
}
std::string Document::save() {
    if (meshOnly()) return {};
    std::string bytes = nativeBytes(model(), step(), drawing());
    m_timelineSaved = !bytes.empty();
    if (bytes.empty() && !noBody()) bytes = nativeBytes(body().shape); // too long a history must not cost the part
    return bytes;
}
std::string Document::backup() {
    if (meshOnly()) return exportStl();
    if (m_draft) { // what is drawn at the moment counts as finished in the backup
        auto f = std::make_shared<Feature>(*m_draft);
        if (Sketch::read(m_draftText, f->sketch)) {
            Step s = model().compute(f, m_draftStep < 0 ? base() : size_t(m_draftStep));
            if (s.error.empty()) {
                const State state = changed(m_draftStep, std::make_shared<const Step>(std::move(s)));
                const std::string bytes = nativeBytes(state.model, state.at, state.drawing.get());
                if (!bytes.empty()) return bytes;
            }
        }
    }
    return save();
}
} // namespace tabcad
