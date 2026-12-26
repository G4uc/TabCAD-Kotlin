// The steps of an assembly. A joint keeps where its part stands to the other one, measured from places on both of them.
// So a part follows when an earlier step moves the one that it is joined to, and takes with it what hangs on it.
#include "Model.h"
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <algorithm>

namespace tabcad {
namespace {
constexpr double kFar = 100000, kRound = 36000;
const char* const kGone = "A face or an edge that this step used does not exist any more.";
const char* const kWrong = "Select a flat or round face, or a straight or round edge.";
bool has(const std::vector<std::string>& in, const std::string& key) { return std::find(in.begin(), in.end(), key) != in.end(); }
bool meet(const std::vector<std::string>& a, const std::vector<std::string>& b) { return std::any_of(a.begin(), a.end(), [&](const auto& k) { return has(b, k); }); }
TopoDS_Shape shapeOf(const Item& i, const Body& body) {
    return i.name[0] == 'f' ? TopoDS_Shape(findFace(body, i.name.substr(2), i.near)) : i.name[0] == 'e' ? TopoDS_Shape(findEdge(body, i.name.substr(2), i.near)) : TopoDS_Shape();
}
} // namespace

const Item* Model::anchor(const Item& item) const {
    if (item.name[0] != 'x') return &item;
    const int at = find(std::atoi(item.name.c_str() + 2));
    if (at < 0 || !steps[size_t(at)]->isOrigin()) return &item;
    const auto on = steps[size_t(at)]->feature->with("at");
    return on.empty() ? &item : on[0];
}

std::string Model::originOf(const Feature& f, const Body& body, Mount& mount) const {
    const auto on = f.with("at");
    if (on.empty()) return "Select a face or an edge.";
    const TopoDS_Shape shape = shapeOf(*on[0], body);
    if (shape.IsNull()) return on[0]->name[0] == 'f' || on[0]->name[0] == 'e' ? kGone : kWrong;
    if (!mountOn(body, shape, mount)) return kWrong;
    double by[4] = {};
    const char* const keys[] = {"x", "y", "z", "angle"};
    for (int i = 0; i < 4; ++i) {
        const Value v = parameters.value(f.value(keys[i], "0"));
        if (!v.ok()) return v.error;
        if (std::abs(v.number) > (i < 3 ? kFar : 360)) return "This value is too large.";
        by[i] = v.number;
    }
    gp_Ax3& a = mount.frame;
    a.SetLocation(a.Location().Translated(gp_Vec(a.XDirection()) * by[0] + gp_Vec(a.YDirection()) * by[1] + gp_Vec(a.Direction()) * by[2]));
    a.Rotate(a.Axis(), by[3] * 3.14159265358979323846 / 180);
    if (f.value("flip") == "1") { a = gp_Ax3(a.Location(), a.Direction().Reversed(), a.XDirection()); mount.out = !mount.out; }
    return {};
}

std::string Model::mountOf(const Item& item, const Body& body, size_t count, Mount& mount) const {
    const std::string& name = item.name;
    if (name[0] == 'f' || name[0] == 'e') {
        const TopoDS_Shape shape = shapeOf(item, body);
        return shape.IsNull() ? kGone : mountOn(body, shape, mount) ? "" : kWrong;
    }
    if (name[0] == 'p' || name[0] == 'w' || name[0] == 'c') {
        gp_Ax3 plane;
        if (const auto why = planeOf(item, body, count, plane); !why.empty()) return why;
        mount = {plane, true};
        return {};
    }
    if (name[0] == 'a') { mount = {gp_Ax3(gp_Pnt(), name == "a:X" ? gp::DX() : name == "a:Y" ? gp::DY() : gp::DZ()), false}; return {}; }
    if (name[0] != 'x') return kWrong;
    const Step* s = construction(name, count);
    if (!s) return "The axis that this step used does not exist any more.";
    if (s->isOrigin()) return originOf(*s->feature, body, mount);
    mount = {gp_Ax3(s->axis.Location(), s->axis.Direction()), false};
    return {};
}

std::vector<std::string> Model::hanging(std::vector<std::string> keys, size_t count) const {
    for (bool more = true; more;) {
        more = false;
        for (size_t i = 0; i < count && i < steps.size(); ++i) if (steps[i]->stands()) for (const auto& group : steps[i]->together) if (meet(group, keys))
            for (const auto& k : group) if (!has(keys, k)) { keys.push_back(k); more = true; }
    }
    return keys;
}
std::vector<std::string> Model::grounded(size_t count) const {
    std::vector<std::string> keys;
    for (size_t i = 0; i < count && i < steps.size(); ++i) if (steps[i]->feature->kind == "ground" && steps[i]->stands()) for (const auto& k : steps[i]->marked) if (!has(keys, k)) keys.push_back(k);
    return keys;
}

std::string Model::settle(Feature& f, const Body& body, size_t count) const {
    if (f.kind == "rigidgroup") { // every body by one face of it that has a frame
        std::vector<Item> held;
        std::vector<std::string> met;
        TopTools_IndexedMapOfShape faces;
        if (!body.empty()) TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
        Mount first;
        for (const Item* i : f.with("body")) {
            const TopoDS_Shape face = shapeOf(*i, body);
            const auto keys = face.IsNull() ? std::vector<std::string>() : bodiesAt(body, face);
            if (keys.empty()) return kGone;
            if (has(met, keys[0])) continue;
            Mount m;
            Item own = *i;
            if (!mountOn(body, face, m)) {
                TopTools_IndexedMapOfShape solids;
                TopExp::MapShapes(body.shape, TopAbs_SOLID, solids);
                const auto all = bodyKeys(body);
                bool found = false;
                for (TopExp_Explorer e(solids(int(std::find(all.begin(), all.end(), keys[0]) - all.begin()) + 1), TopAbs_FACE); e.More() && !found; e.Next())
                    if (mountOn(body, e.Current(), m)) { found = true; own.name = "f:" + body.names[size_t(faces.FindIndex(e.Current()) - 1)]; own.near = middle(TopoDS::Face(e.Current())); }
                if (!found) return "This body has no flat or round face to hold it by.";
            }
            if (met.empty()) first = m;
            f.values["rest" + std::to_string(met.size())] = written(at(first.frame).Inverted() * at(m.frame));
            met.push_back(keys[0]);
            held.push_back(own);
        }
        f.items = held;
        return {};
    }
    const auto from = f.with("from"), to = f.with("to");
    if (from.empty() || to.empty()) return {}; // compute() says what is missing
    Mount a, b;
    if (const auto why = mountOf(*from[0], body, count, a); !why.empty()) return why;
    if (const auto why = mountOf(*to[0], body, count, b); !why.empty()) return why;
    f.values["rest"] = written(at(b.frame).Inverted() * (f.kind == "joint" ? meeting(a, b) : gp_Trsf()) * at(a.frame));
    return {};
}

std::string Model::poseOf(const Feature& f, size_t count, Pose& pose) const {
    const JointKind kind = jointKind(f.value("type", "rigid"));
    if (kind == JointKind::Count) return "This step was made by a newer version.";
    std::string problem;
    const auto number = [&](const char* key, const char* name, double most, const char* first = "0") {
        const Value v = parameters.value(f.value(key, first));
        if (problem.empty() && !v.ok()) problem = v.error;
        else if (problem.empty() && std::abs(v.number) > most) problem = std::string(name) + " is too large.";
        return v.number;
    };
    const auto& moves = movesOf(kind);
    double* const places[] = {&pose.turn, &pose.slide, &pose.slide2, &pose.turnx, &pose.turny};
    const char* const keys[] = {"turn", "slide", "slide2", "turnx", "turny"};
    const auto place = [&](const std::string& key) { for (int i = 0; i < 5; ++i) if (key == keys[i]) return places[i]; return places[0]; };
    for (const auto& m : moves) *place(m.key) = number(m.key, m.name, m.key[0] == 't' ? kRound : kFar);
    pose.upright = kind == JointKind::Slider || kind == JointKind::Cylindrical;
    if (kind == JointKind::PinSlot || kind == JointKind::Planar) pose.way = number("way", "The direction", 360);
    if (const std::string leader = f.value("link"); !leader.empty() && !moves.empty()) {
        const int at = find(std::atoi(leader.c_str()));
        if (at < 0 || size_t(at) >= count || !steps[size_t(at)]->isJoint() || !steps[size_t(at)]->stands()) return "The joint that this one follows does not exist any more.";
        const Step& s = *steps[size_t(at)];
        const auto& its = movesOf(jointKind(s.feature->value("type")));
        if (its.empty()) return "The joint that this one follows does not move any more.";
        const double a = number("linka", "The motion", kFar, "1"), b = number("linkb", "The motion", kFar, "1");
        if (problem.empty() && std::abs(a) < 1e-9) return "The motion of the first joint must not be zero.";
        if (problem.empty()) *place(moves[0].key) += (std::string(its[0].key) == "turn" ? s.pose.turn : s.pose.slide) * b / a;
    }
    if (!problem.empty()) return problem;
    if (f.value("limits") != "1") return {};
    const auto text = [](double v) { char t[40]; std::snprintf(t, sizeof t, "%.6g", v); return std::string(t); };
    for (const auto& m : moves) if (*m.low) {
        const double low = number(m.low, m.name, kFar), high = number(m.high, m.name, kFar), v = *place(m.key);
        if (!problem.empty()) return problem;
        if (low > high) return std::string(m.name) + ": the minimum is larger than the maximum.";
        if (v < low - 1e-9 || v > high + 1e-9) return std::string(m.name) + " can be from " + text(low) + " to " + text(high) + ".";
    }
    if (kind == JointKind::Ball) {
        const double most = number("tilt", "The tilt", 180, "180");
        if (!problem.empty()) return problem;
        if (lean(pose) > most + 1e-9) return "The ball can tilt up to " + text(most) + "°.";
    }
    return {};
}

Outcome Model::assemble(const Feature& f, const Body& before, size_t count, const std::string& step, Step& out) const {
    const auto stop = [](const std::string& why) { return Outcome{{}, why}; };
    std::vector<std::string> bodies;
    for (const Item* i : f.with("body")) {
        const TopoDS_Shape face = shapeOf(*i, before);
        const auto keys = face.IsNull() ? std::vector<std::string>() : bodiesAt(before, face);
        if (keys.empty()) return stop(kGone);
        if (!has(bodies, keys[0])) bodies.push_back(keys[0]);
    }
    if (f.kind == "ground" || f.kind == "contact") {
        if (bodies.empty()) return stop("Select a body first.");
        if (f.kind == "contact" && bodies.size() < 2) return stop("Select at least two bodies.");
        out.marked = bodies;
        return {before, {}};
    }
    const auto fixed = grounded(count);
    const char* const stuck = "This part is grounded. Select it as the place where the other one goes.";
    if (f.kind == "rigidgroup") {
        if (bodies.size() < 2) return stop("Select at least two bodies.");
        out.together = {bodies};
        const auto items = f.with("body");
        if (items.size() != bodies.size()) return stop(kGone); // two of them were joined into one body
        Mount first;
        if (const auto why = mountOf(*items[0], before, count, first); !why.empty()) return stop(why);
        Body now = before;
        std::vector<std::string> settled{bodies[0]};
        for (size_t i = 1; i < items.size(); ++i) {
            Mount own;
            gp_Trsf rest;
            if (const auto why = mountOf(*items[i], now, count, own); !why.empty()) return stop(why);
            if (!readPlace(f.value("rest" + std::to_string(i)), rest)) return stop("This step is damaged.");
            const gp_Trsf by = at(first.frame) * rest * at(own.frame).Inverted();
            auto moving = has(settled, bodies[i]) ? std::vector<std::string>() : hanging({bodies[i]}, count);
            moving.erase(std::remove_if(moving.begin(), moving.end(), [&](const auto& k) { return has(settled, k); }), moving.end());
            settled.insert(settled.end(), moving.begin(), moving.end());
            if (still(by) || moving.empty()) continue;
            if (meet(moving, fixed)) return stop("A grounded part of this group would have to move.");
            const Outcome next = carry(now, moving, by, step);
            if (!next.ok()) return next;
            now = next.body;
        }
        return {now, {}};
    }
    // joint and asbuilt
    const auto from = f.with("from"), to = f.with("to");
    if (from.empty()) return stop("Select a face or an edge of the part that moves.");
    if (to.empty()) return stop("Select where it should go.");
    if (bodies.empty()) return stop("Select a place on the part that moves.");
    Mount a, b;
    if (const auto why = mountOf(*from[0], before, count, a); !why.empty()) return stop(why);
    if (const auto why = mountOf(*to[0], before, count, b); !why.empty()) return stop(why);
    const TopoDS_Shape other = shapeOf(*anchor(*to[0]), before);
    const auto beside = other.IsNull() ? std::vector<std::string>() : bodiesAt(before, other);
    if (meet(beside, bodies)) return stop("Both places are on the same part. Select a place on another one.");
    const auto moving = hanging(bodies, count);
    if (meet(moving, beside)) return stop("These parts are joined already.");
    if (meet(moving, fixed)) return stop(stuck);
    gp_Trsf rest;
    if (!readPlace(f.value("rest"), rest)) return stop("This step is damaged.");
    if (const auto why = poseOf(f, count, out.pose); !why.empty()) return stop(why);
    gp_Trsf place = at(b.frame);
    if (f.kind == "joint") {
        const Value offset = parameters.value(f.value("offset", "0")), angle = parameters.value(f.value("angle", "0"));
        if (!offset.ok()) return stop(offset.error);
        if (!angle.ok()) return stop(angle.error);
        if (std::abs(offset.number) > kFar || std::abs(angle.number) > 360) return stop("This value is too large.");
        Pose set;
        set.turn = angle.number;
        gp_Trsf up, over;
        up.SetTranslation(gp_Vec(0, 0, offset.number));
        if (f.value("flip") == "1") over.SetRotation(gp::OX(), 3.14159265358979323846);
        place = place * up * tabcad::moved(set) * tabcad::moved(out.pose) * over * rest;
        out.pulls = {gp_Ax1(b.frame.Location(), b.frame.Direction())};
    } else place = place * rest * tabcad::moved(out.pose);
    bodies.insert(bodies.end(), beside.begin(), beside.end());
    out.together = {bodies};
    const gp_Trsf by = place * at(a.frame).Inverted();
    return still(by) ? Outcome{before, {}} : carry(before, moving, by, step);
}

} // namespace tabcad
