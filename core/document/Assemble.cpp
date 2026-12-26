// The Assemble tab: moving joints, parts that are in each other, the list of parts and the exploded view
#include "Document.h"
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <algorithm>
#include <cmath>
#include <locale>
#include <set>
#include <sstream>

namespace tabcad {
namespace {
std::string text(double v) { // for a value that is entered, so with a dot in every language
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(10);
    out << (std::abs(v) < 1e-9 ? 0. : v);
    return out.str();
}
const char* const kNoMesh = "Meshes cannot be edited yet.";
std::map<std::string, double> valuesOf(const std::string& spec) {
    std::map<std::string, double> v;
    std::istringstream lines(spec);
    for (std::string line; std::getline(lines, line);) {
        const size_t is = line.find('=');
        if (is == std::string::npos) continue;
        std::istringstream in(line.substr(is + 1));
        in.imbue(std::locale::classic());
        double d = 0;
        if (in >> d) v[line.substr(0, is)] = d;
    }
    return v;
}
} // namespace

std::vector<Item> Document::wholeComponent(const TopoDS_Shape& picked) const {
    std::vector<Item> items;
    const Body& b = model().steps[base() - 1]->body;
    if (picked.IsNull() || b.empty()) return items;
    const auto own = bodiesAt(b, picked);
    const auto around = [&](std::string id) { // the largest component that it is in
        std::string found;
        for (int k = 0; k < 10 && !(id = home(id)).empty(); ++k) if (look("group." + id) == "component") found = id;
        return found;
    };
    const std::string component = own.empty() ? "" : around(own[0]);
    const auto keys = bodyKeys(b);
    TopTools_IndexedMapOfShape solids, faces;
    TopExp::MapShapes(b.shape, TopAbs_SOLID, solids);
    TopExp::MapShapes(b.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= solids.Extent(); ++i) {
        const std::string& k = keys[size_t(i - 1)];
        if (std::find(own.begin(), own.end(), k) == own.end() && (component.empty() || around(k) != component)) continue;
        const TopoDS_Face face = TopoDS::Face(TopExp_Explorer(solids(i), TopAbs_FACE).Current());
        items.push_back({"body", "f:" + b.names[size_t(faces.FindIndex(face) - 1)], middle(face)});
    }
    return items;
}
TopoDS_Shape Document::pickedOf(const Item& item) const { // before the step that is made or edited
    const Body& b = model().steps[base() - 1]->body;
    const Item& i = *model().anchor(item);
    if (b.empty()) return {};
    return i.name[0] == 'f' ? TopoDS_Shape(findFace(b, i.name.substr(2), i.near)) : i.name[0] == 'e' ? TopoDS_Shape(findEdge(b, i.name.substr(2), i.near)) : TopoDS_Shape();
}

std::string Document::assembled(int step, Feature& f) const {
    const bool joint = f.kind == "joint" || f.kind == "asbuilt";
    const auto places = [&](const Feature& of) {
        std::string t;
        for (const char* role : {"from", "to", "body"}) if (!joint || role[0] != 'b') for (const Item* i : of.with(role)) t += i->role + i->name + "\n";
        return t;
    };
    // The same places as before: how the parts stand to each other stays as it was, wherever they are now
    if (step >= 0 && places(f) == places(*steps()[size_t(step)]->feature) && (f.kind == "ground" || f.kind == "contact" || !f.value(joint ? "rest" : "rest0").empty())) return {};
    const auto picked = f.with(joint ? "from" : "body");
    std::vector<Item> bodies;
    if (joint && picked.empty()) return {};
    for (const Item* i : picked) for (auto& b : wholeComponent(pickedOf(*i))) if (std::none_of(bodies.begin(), bodies.end(), [&](const Item& k) { return k.name == b.name && k.near.Distance(b.near) < 1e-6; })) bodies.push_back(std::move(b));
    f.items.erase(std::remove_if(f.items.begin(), f.items.end(), [](const Item& i) { return i.role == "body"; }), f.items.end());
    f.items.insert(f.items.end(), bodies.begin(), bodies.end());
    return f.kind == "ground" || f.kind == "contact" ? "" : model().settle(f, model().steps[base() - 1]->body, base());
}

std::vector<std::string> Document::joints() const {
    std::vector<std::string> rows;
    if (meshOnly()) return rows;
    for (size_t i = 1; i <= size_t(step()); ++i) {
        const Step& s = *steps()[i];
        if (!s.isJoint() || !s.stands()) continue;
        const Feature& f = *s.feature;
        const auto& moves = movesOf(jointKind(f.value("type")));
        if (moves.empty()) continue;
        const int leader = f.value("link").empty() ? -1 : model().find(std::atoi(f.value("link").c_str()));
        std::string row = std::to_string(i) + "\t" + s.label + "\t" + std::to_string(leader);
        const bool limits = f.value("limits") == "1";
        for (size_t k = 0; k < moves.size(); ++k) {
            const auto& m = moves[k];
            const std::string key = m.key;
            const double now = key == "turn" ? s.pose.turn : key == "slide" ? s.pose.slide : key == "slide2" ? s.pose.slide2 : key == "turnx" ? s.pose.turnx : s.pose.turny;
            const double most = key[0] == 't' ? 180 : 100;
            const double low = limits && *m.low ? parameters().value(f.value(m.low, "0")).number : std::min(-most, now), high = limits && *m.high ? parameters().value(f.value(m.high, "0")).number : std::max(most, now);
            row += "\t" + key + "\t" + m.name + "\t" + text(now) + "\t" + text(low) + "\t" + text(high);
        }
        for (const char* k : {"linka", "linkb"}) row += "\t" + text(parameters().value(f.value(k, "1")).number); // the leader goes by the first one
        rows.push_back(row);
    }
    return rows;
}

std::string Document::moveJoint(int step, const std::map<std::string, double>& values, State& s) const {
    s = m_history[m_now];
    auto& steps = s.model.steps;
    auto f = std::make_shared<Feature>(*steps[size_t(step)]->feature);
    // What did not change stays as it was entered, it may be an expression
    for (const auto& [k, v] : values) if (std::abs(s.model.parameters.value(f->value(k, "0")).number - v) > 1e-9) f->values[k] = text(v);
    Step next = s.model.compute(f, size_t(step));
    if (!next.error.empty()) return next.error;
    std::vector<bool> stood;
    for (const auto& k : steps) stood.push_back(k->stands());
    steps[size_t(step)] = std::make_shared<const Step>(std::move(next));
    s.model.computeFrom(size_t(step) + 1, true);
    for (size_t i = size_t(step) + 1; i <= size_t(s.at); ++i) if (stood[i] && !steps[i]->error.empty()) return steps[i]->label + ": " + steps[i]->error;
    return {};
}
std::string Document::drive(int step, const std::string& spec, int revision, bool preview, std::string& reached) {
    if (meshOnly() || step < 1 || step > this->step() || !steps()[size_t(step)]->isJoint() || !steps()[size_t(step)]->stands()) return "This joint does not exist any more.";
    if (revision != m_scene->content().revision) return "The part changed in the meantime. Select again.";
    const Feature& f = *steps()[size_t(step)]->feature;
    std::map<std::string, double> to, from;
    const auto asked = valuesOf(spec);
    for (const auto& m : movesOf(jointKind(f.value("type")))) {
        from[m.key] = parameters().value(f.value(m.key, "0")).number;
        const auto v = asked.find(m.key);
        to[m.key] = v == asked.end() ? from[m.key] : v->second;
    }
    const std::string key = std::to_string(step) + "|" + std::to_string(revision);
    if (m_driven.key != key) { // pairs of a contact set that are in each other already do not stop anything
        m_driven = {key, from, {}};
        for (size_t i = 1; i <= size_t(this->step()); ++i) if (const Step& s = *steps()[i]; s.feature->kind == "contact" && s.stands())
            for (size_t a = 0; a < s.marked.size(); ++a) for (size_t b = a + 1; b < s.marked.size(); ++b) if (!clash(body(), s.marked[a], s.marked[b])) m_driven.pairs.push_back({s.marked[a], s.marked[b]});
    }
    State s;
    const auto hits = [&] { return std::any_of(m_driven.pairs.begin(), m_driven.pairs.end(), [&](const auto& p) { return clash(s.model.steps[size_t(s.at)]->body, p.first, p.second); }); };
    std::string note;
    if (m_driven.pairs.empty()) {
        if (const auto why = moveJoint(step, to, s); !why.empty()) return why;
    } else { // in small moves, so that it does not jump over what is in the way
        const auto start = m_driven.at;
        double far = 0;
        for (const auto& [k, v] : to) far = std::max(far, std::abs(v - start.at(k)) / (k[0] == 't' ? 5 : 2));
        const auto part = [&](double t) { auto v = start; for (auto& [k, x] : v) x += (to.at(k) - x) * t; return v; };
        const int parts = std::clamp(int(std::ceil(far)), 1, 40);
        double good = 0, bad = 0;
        for (int i = 1; i <= parts && bad == 0; ++i) {
            if (const auto why = moveJoint(step, part(double(i) / parts), s); !why.empty()) return why;
            if (hits()) bad = double(i) / parts; else good = double(i) / parts;
        }
        if (bad > 0) {
            for (int i = 0; i < 9 && (bad - good) * far > 1e-3; ++i) {
                const double t = (good + bad) / 2;
                if (const auto why = moveJoint(step, part(t), s); why.empty() && !hits()) good = t; else bad = t;
            }
            note = "Contact";
        }
        to = good == 1 ? to : part(good);
        if (const auto why = moveJoint(step, to, s); !why.empty()) return why;
    }
    m_driven.at = to;
    reached = note;
    for (const auto& [k, v] : to) reached += "\t" + k + "\t" + text(v);
    if (!preview) { m_driven = {}; commit(std::move(s)); return {}; }
    const Body& whole = s.model.steps[size_t(s.at)]->body;
    const Body& now = seen(whole);
    auto mesh = std::make_shared<Mesh>(*buildMesh(now.shape));
    std::vector<std::string> keys;
    const auto hidden = hiddenBodies();
    for (const auto& k : bodyKeys(whole)) if (std::find(hidden.begin(), hidden.end(), k) == hidden.end()) keys.push_back(k);
    mesh->bodies = painted(*mesh, keys);
    m_scene->setPreview(mesh);
    return {};
}

std::string Document::link(int first, int second, const std::string& a, const std::string& b) {
    if (meshOnly()) return kNoMesh;
    const auto good = [&](int i) { return i >= 1 && i <= step() && steps()[size_t(i)]->isJoint() && steps()[size_t(i)]->stands(); };
    if (!good(first) || !good(second)) return "This joint does not exist any more.";
    if (first == second) return "Select two different joints.";
    const bool turned = first > second; // the later one follows, because it is worked out after the other
    const int leader = turned ? second : first, follower = turned ? first : second;
    auto f = std::make_shared<Feature>(*steps()[size_t(follower)]->feature);
    if (a.empty()) for (const char* k : {"link", "linka", "linkb"}) f->values.erase(k);
    else {
        f->values["link"] = std::to_string(steps()[size_t(leader)]->feature->id);
        f->values["linka"] = turned ? b : a;
        f->values["linkb"] = turned ? a : b;
    }
    Step next = model().compute(f, size_t(follower));
    if (!next.error.empty()) return next.error;
    commit(changed(follower, std::make_shared<const Step>(std::move(next))));
    return {};
}

std::vector<std::string> Document::interference() {
    std::vector<std::string> rows;
    if (meshOnly() || shown().empty()) return rows;
    const auto on = m_scene->content().mesh;
    std::map<std::string, std::string> names;
    for (const auto& e : browser()) names[e.id] = e.name;
    auto mesh = on ? std::make_shared<Mesh>(*on) : std::make_shared<Mesh>();
    mesh->planes.clear();
    mesh->frames.clear();
    mesh->through = true; // what they have in common is inside
    for (const auto& c : clashes(steps()[base() - 1]->body, shownBodies())) {
        rows.push_back(names[c.a] + "\t" + names[c.b] + "\t" + text(c.volume));
        const auto part = buildMesh(c.common);
        for (auto v : part->triangles) { v.id = 0; mesh->planes.push_back(v); }
        for (auto l : part->segments) { l.id = 0; mesh->frames.push_back(l); }
    }
    m_scene->setPreview(mesh);
    return rows;
}

std::vector<std::string> Document::partsList() const {
    std::vector<std::string> rows;
    if (meshOnly() || shown().empty()) return rows;
    const auto tree = browser();
    const auto keys = shownBodies();
    TopTools_IndexedMapOfShape solids;
    TopExp::MapShapes(shown().shape, TopAbs_SOLID, solids);
    struct Kind { std::string name, material, likeness; int count; double volume; };
    std::vector<Kind> parts;
    const auto plain = [](std::string n) { // "bolt 2" is one more "bolt"
        const size_t at = n.find_last_not_of("0123456789");
        return at != std::string::npos && at + 1 < n.size() && at > 0 && n[at] == ' ' ? n.substr(0, at) : n;
    };
    const auto add = [&](std::vector<Kind>& to, const Kind& k) {
        for (auto& p : to) if (p.likeness == k.likeness && p.material == k.material && plain(p.name) == plain(k.name)) { ++p.count; return; }
        to.push_back(k);
    };
    const auto bodyAt = [&](size_t i, Kind& k) {
        const auto at = std::find(keys.begin(), keys.end(), tree[i].id);
        if (tree[i].kind != "body" || at == keys.end()) return false;
        const TopoDS_Shape& solid = solids(int(at - keys.begin()) + 1);
        const std::string paint = tree[i].paint;
        k = {tree[i].name, paint.substr(0, paint.find(' ')), likeness(solid), 1, volumeOf(solid)};
        return true;
    };
    std::vector<std::pair<Kind, std::vector<Kind>>> all; // a component with what it is made of, or a body alone
    for (size_t i = 0; i < tree.size(); ++i) {
        Kind own;
        if (tree[i].kind == "component") {
            std::vector<Kind> inside;
            const int depth = tree[i].depth;
            for (size_t k = i + 1; k < tree.size() && tree[k].depth > depth; i = k++) if (bodyAt(k, own)) add(inside, own);
            if (inside.empty()) continue;
            size_t head = i;
            while (tree[head].kind != "component" || tree[head].depth != depth) --head;
            own = {tree[head].name, "", "", 1, 0};
            std::multiset<std::string> like;
            for (const auto& k : inside) { like.insert(k.likeness + "*" + std::to_string(k.count) + k.material); own.volume += k.volume * k.count; }
            for (const auto& l : like) own.likeness += l + ";";
            const auto same = std::find_if(all.begin(), all.end(), [&](const auto& p) { return !p.second.empty() && p.first.likeness == own.likeness && plain(p.first.name) == plain(own.name); });
            if (same != all.end()) ++same->first.count; else all.push_back({own, inside});
        } else if (bodyAt(i, own)) {
            const auto same = std::find_if(all.begin(), all.end(), [&](const auto& p) { return p.second.empty() && p.first.likeness == own.likeness && p.first.material == own.material && plain(p.first.name) == plain(own.name); });
            if (same != all.end()) ++same->first.count; else all.push_back({own, {}});
        }
    }
    int number = 0;
    const auto row = [&](const std::string& item, const Kind& k) { rows.push_back(item + "\t" + (k.count > 1 ? plain(k.name) : k.name) + "\t" + std::to_string(k.count) + "\t" + text(std::round(k.volume * 100) / 100) + "\t" + k.material); };
    for (const auto& [head, inside] : all) {
        row(std::to_string(++number), head);
        for (size_t k = 0; k < inside.size(); ++k) row(std::to_string(number) + "." + std::to_string(k + 1), inside[k]);
    }
    return rows;
}
std::string Document::partsCsv() const {
    const auto cell = [](std::string t) {
        if (!t.empty() && std::string("=+-@").find(t[0]) != std::string::npos) t = "'" + t; // a name is no formula
        if (t.find_first_of(",\"\n") == std::string::npos) return t;
        std::string out = "\"";
        for (const char c : t) { if (c == '"') out += '"'; out += c; }
        return out + "\"";
    };
    std::string csv = "Item,Part,Quantity,Volume mm3,Material\r\n";
    for (const auto& row : partsList()) {
        std::istringstream in(row);
        std::string word, line;
        for (int i = 0; i < 5; ++i) { word.clear(); std::getline(in, word, '\t'); line += (i ? "," : "") + cell(word); }
        csv += line + "\r\n";
    }
    return csv;
}

void Document::explode(double factor) {
    const auto on = m_scene->content().mesh;
    if (!on || factor <= 0 || on->bodies.size() < 2) { m_scene->setPreview(nullptr); return; }
    const auto keys = shownBodies();
    struct Part { double low[3] = {1e30, 1e30, 1e30}, high[3] = {-1e30, -1e30, -1e30}; double by[3] = {}; };
    std::map<std::string, Part> parts; // components go as a whole
    std::vector<std::string> of;
    const auto around = [&](const std::string& key) {
        std::string id = key, found = key;
        for (int k = 0; k < 10 && !(id = home(id)).empty(); ++k) if (look("group." + id) == "component") found = id;
        return found;
    };
    const auto& bodies = on->bodies;
    for (size_t i = 0; i < bodies.size(); ++i) {
        of.push_back(i < keys.size() ? around(keys[i]) : std::to_string(i));
        Part& p = parts[of[i]];
        for (int v = bodies[i].first; v < bodies[i].first + bodies[i].count; ++v) for (int k = 0; k < 3; ++k) { p.low[k] = std::min(p.low[k], double(on->triangles[size_t(v)].p[k])); p.high[k] = std::max(p.high[k], double(on->triangles[size_t(v)].p[k])); }
    }
    double middle[3], size = 0;
    for (int k = 0; k < 3; ++k) { middle[k] = (on->min[k] + on->max[k]) / 2.; size = std::max(size, double(on->max[k]) - on->min[k]); }
    int same = 0;
    for (auto& [key, p] : parts) {
        double far = 0;
        for (int k = 0; k < 3; ++k) { p.by[k] = ((p.low[k] + p.high[k]) / 2 - middle[k]) * factor; far = std::max(far, std::abs(p.by[k])); }
        if (far < size * factor * 0.01 && same++) p.by[2] = size * factor * 0.5 * ((same + 1) / 2) * (same % 2 ? -1 : 1); // several in one place: over each other
    }
    auto mesh = std::make_shared<Mesh>();
    mesh->triangles = on->triangles;
    mesh->segments = on->segments;
    mesh->bodies = painted(*on, keys);
    for (int k = 0; k < 3; ++k) { mesh->min[k] = 1e30f; mesh->max[k] = -1e30f; }
    for (size_t i = 0; i < bodies.size(); ++i) {
        const Part& p = parts[of[i]];
        for (int k = 0; k < 3; ++k) {
            const float by = float(p.by[k]);
            for (int v = bodies[i].first; v < bodies[i].first + bodies[i].count; ++v) mesh->triangles[size_t(v)].p[k] += by;
            for (int v = bodies[i].line; v < bodies[i].line + bodies[i].lines; ++v) { mesh->segments[size_t(v)].a[k] += by; mesh->segments[size_t(v)].b[k] += by; }
            mesh->min[k] = std::min(mesh->min[k], float(p.low[k] + p.by[k]));
            mesh->max[k] = std::max(mesh->max[k], float(p.high[k] + p.by[k]));
        }
    }
    m_scene->setPreview(mesh);
}

} // namespace tabcad
