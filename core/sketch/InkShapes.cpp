#include "InkShapes.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kSame = 5e-6; // mm; areas are found with points that are 1e-6 apart at most
constexpr double kBeside = 1e-5;
// Curves that lie on top of each other have no clear crossings. Then the new outline moves by some thousandths of a
// millimetre, which nobody can see.
const Dot kNudge[] = {{0, 0}, {0.83e-3, -0.56e-3}, {1.4e-3, 2.1e-3}, {-4.7e-3, 3.8e-3}};
constexpr int kTries = 4;
using Want = std::function<bool(Dot)>;

bool has(const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); }
double whole(const Sketch& s, const SketchCurve& c) { return c.kind == CurveKind::Line ? 1 : sweep(s, c); }
double perUnit(const Sketch& s, const SketchCurve& c) { return c.kind == CurveKind::Line ? size(s.at(c.b) - s.at(c.a)) : c.r * kPi / 180; }
Box around(const Sketch& s, const std::vector<int>& curves) {
    Box b{{1e300, 1e300}, {-1e300, -1e300}};
    for (int id : curves) {
        const Box c = boxOf(s, *s.curve(id));
        b.low = {std::min(b.low.x, c.low.x), std::min(b.low.y, c.low.y)};
        b.high = {std::max(b.high.x, c.high.x), std::max(b.high.y, c.high.y)};
    }
    return b;
}
double areaOf(const Sketch& s, const Loop& l) {
    double a = 0;
    for (const auto& p : l) {
        a += cross(p.a - l[0].a, p.b - l[0].a) / 2;
        const auto& c = *s.curve(p.curve);
        if (c.kind != CurveKind::Line) { const double w = (p.to - p.from) * kPi / 180; a += c.r * c.r / 2 * (w - std::sin(w)); }
    }
    return std::abs(a);
}
int nextInk(const Sketch& s) { int n = 0; for (const auto& c : s.curves) n = std::max(n, c.ink); return n + 1; }

// Pieces of one curve that follow each other become one again.
Loop fused(const Sketch& s, const Loop& l) {
    const auto goesOn = [&](const Piece& p, const Piece& q) {
        if (p.curve != q.curve || (p.to > p.from) != (q.to > q.from)) return false;
        const auto& c = *s.curve(p.curve);
        double gap = std::abs(p.to - q.from);
        if (c.kind == CurveKind::Circle) gap = std::abs(gap - 360 * std::round(gap / 360));
        return gap * perUnit(s, c) < kSame;
    };
    Loop o;
    for (const auto& p : l) if (!o.empty() && goesOn(o.back(), p)) { o.back().to += p.to - p.from; o.back().b = p.b; } else o.push_back(p);
    if (o.size() > 1 && goesOn(o.back(), o.front())) { o.front().from -= o.back().to - o.back().from; o.front().a = o.back().a; o.pop_back(); }
    return o;
}

// The outline of everything that is wanted, made of parts of the curves in `t`. False when it is not certain that it
// is right, which happens when curves lie on top of each other. Only what is in `where` can have changed.
bool outlineOf(const Sketch& t, const Want& want, const Box& where, std::vector<Region>& out) {
    out.clear();
    const auto all = findRegions(t);
    std::vector<int> chosen;
    for (size_t i = 0; i < all.size(); ++i) if (want(all[i].inside)) chosen.push_back(int(i));
    if (!chosen.empty()) out = joinRegions(t, all, chosen);
    std::map<int, std::vector<std::pair<double, double>>> used;
    const auto look = [&](const SketchCurve& c, double at, double way) { // what is wanted to the left and to the right
        const Dot q = along(t, c, at), d = along(t, c, at + way) - along(t, c, at - way), n = Dot{-d.y, d.x} * (kBeside / size(d));
        return std::pair{want(q + n), want(q - n)};
    };
    for (auto& r : out) {
        r.outer = fused(t, r.outer);
        for (auto& h : r.holes) h = fused(t, h);
        const auto check = [&](const Loop& l) {
            for (const auto& p : l) {
                used[p.curve].push_back({std::min(p.from, p.to), std::max(p.from, p.to)});
                const auto& c = *t.curve(p.curve);
                if (boxOf(t, c).meets(where) && look(c, (p.from + p.to) / 2, (p.to - p.from) * 1e-4) != std::pair{true, false}) return false;
            }
            return true;
        };
        if (!check(r.outer) || !std::all_of(r.holes.begin(), r.holes.end(), check)) return false;
    }
    for (const auto& c : t.curves) if (boxOf(t, c).meets(where)) for (double f : {.11, .37, .5, .71, .93}) {
        const double end = whole(t, c), at = f * end;
        const auto [l, r] = look(c, at, end * 1e-5);
        if (l == r) continue;
        const auto& u = used[c.id];
        if (std::none_of(u.begin(), u.end(), [&](const auto& v) { for (double turn : {-360., 0., 360.}) if ((!turn || c.kind == CurveKind::Circle) && v.first <= at + turn && at + turn <= v.second) return true; return false; })) return false;
    }
    return true;
}

// Puts the new outlines in place of the curves `old`. Curves that stay whole keep their ids. Curves of `t` that
// are not in `old` are new ones. The first shape gets the number `ink`.
void replace(Sketch& s, const Sketch& t, const std::vector<int>& old, const std::vector<Region>& shapes, int ink, std::vector<std::pair<int, int>>* made) {
    std::map<int, int> centres;
    std::vector<int> kept, taken;
    const auto isWhole = [&](const Piece& p) {
        const auto& c = *t.curve(p.curve);
        return has(old, p.curve) && std::abs(std::abs(p.to - p.from) - whole(t, c)) * perUnit(t, c) < kSame;
    };
    const auto isRound = [&](const Piece& p) { return t.curve(p.curve)->kind == CurveKind::Circle && std::abs(p.to - p.from) > 360 - 1e-6; };
    const auto isShort = [&](const Piece& p) { return std::abs(p.to - p.from) * perUnit(t, *t.curve(p.curve)) < 2 * kSame; }; // too short to be seen
    // The point that a curve has at one end of its piece already
    const auto own = [&](const Piece& p, bool start) {
        const auto& c = *t.curve(p.curve);
        if (!has(old, p.curve) || c.kind == CurveKind::Circle) return 0;
        const double at = start ? p.from : p.to, tiny = kSame / perUnit(t, c);
        return at < tiny ? c.a : at > whole(t, c) - tiny ? c.b : 0;
    };
    int number = ink;
    std::vector<int> numbers;
    for (size_t i = 0; i < shapes.size(); ++i) { numbers.push_back(number); if (i && made) made->push_back({number, ink}); number = i ? number + 1 : std::max(nextInk(s), nextInk(t)); }
    struct Part { Piece p; int ink; int a = 0, b = 0; };
    std::vector<Part> parts;
    std::vector<std::pair<size_t, size_t>> rings;
    for (size_t i = 0; i < shapes.size(); ++i) {
        const auto ring = [&](const Loop& l) {
            const size_t first = parts.size();
            for (const auto& p : l) if (isRound(p) || !isShort(p)) parts.push_back({p, numbers[i]});
            if (parts.size() > first) rings.push_back({first, parts.size()});
        };
        ring(shapes[i].outer);
        for (const auto& h : shapes[i].holes) ring(h);
    }
    // Every joint has a point of its own, also where an outline touches itself or another one: four ends at one point
    // would leave open how they go on. First come the ends of whole curves, which are there already.
    for (int pass = 0; pass < 3; ++pass) for (const auto& [from, to] : rings) for (size_t i = from; i < to; ++i) {
        Part &u = parts[i], &v = parts[i + 1 < to ? i + 1 : from];
        if (u.b || isRound(u.p)) continue;
        int id = 0;
        if (pass == 2) id = s.addPoint(u.p.b);
        else for (const auto& [p, start] : {std::pair{&u.p, false}, std::pair{&v.p, true}})
            if (const int k = pass || isWhole(*p) ? own(*p, start) : 0; !id && k && !has(taken, k)) id = k;
        if (!id) continue;
        taken.push_back(id);
        u.b = v.a = id;
    }
    for (const auto& q : parts) {
        const SketchCurve c = *t.curve(q.p.curve);
        const bool known = has(old, c.id), forward = q.p.to > q.p.from;
        const int a = forward ? q.a : q.b, b = forward ? q.b : q.a;
        if (isWhole(q.p)) {
            auto& k = *std::find_if(s.curves.begin(), s.curves.end(), [&](const SketchCurve& x) { return x.id == c.id; });
            k.ink = q.ink;
            if (k.kind != CurveKind::Circle) { k.a = a; k.b = b; }
            kept.push_back(c.id);
            continue;
        }
        const auto centre = [&] {
            if (known) return c.c;
            int& id = centres[c.id];
            if (!id) id = s.addPoint(t.at(c.c));
            return id;
        };
        if (isRound(q.p)) s.addCircle(centre(), c.r);
        else if (a == b) continue;
        else if (c.kind == CurveKind::Line) s.addLine(a, b);
        else s.addArc(centre(), a, b);
        s.curves.back().ink = q.ink;
    }
    std::vector<int> gone;
    for (int id : old) if (!has(kept, id)) gone.push_back(id);
    s.erase(gone);
}

bool cross(const Sketch& s, const InkShape& a, const InkShape& b) {
    if (!a.box.meets(b.box)) return false;
    const auto reaches = [&](const InkShape& u, const InkShape& v) { // with the start of an outline, inside or on its edge
        return std::any_of(u.loops.begin(), u.loops.end(), [&](const Loop& l) {
            return v.holds(l[0].a) || std::any_of(v.curves.begin(), v.curves.end(), [&](int id) { return distanceTo(s, *s.curve(id), l[0].a) < kSame; });
        });
    };
    if (reaches(a, b) || reaches(b, a)) return true;
    Sketch t = s;
    t.curves.clear();
    std::vector<Box> boxes;
    const auto near = [&](const InkShape& u, const InkShape& v) { // only what comes close to the other one
        std::vector<int> ids;
        for (int id : u.curves) if (const auto& c = *s.curve(id); boxOf(s, c).meets(v.box)) { t.curves.push_back(c); boxes.push_back(boxOf(s, c)); ids.push_back(id); }
        return ids;
    };
    const auto mine = near(a, b), others = near(b, a);
    for (int id : mine) for (const auto& x : crossings(t, id, &boxes)) if (has(others, x.with)) return true;
    return false;
}
} // namespace

bool InkShape::holds(Dot p) const {
    if (!box.holds(p)) return false;
    bool in = false;
    for (const auto& l : edges) if (winding(l, p)) in = !in;
    return in;
}

std::vector<InkShape> inkShapes(const Sketch& s) {
    std::map<int, std::vector<const SketchCurve*>> groups;
    for (const auto& c : s.curves) if (c.ink) groups[c.ink].push_back(&c);
    std::vector<InkShape> out;
    for (const auto& [ink, curves] : groups) {
        std::map<int, std::vector<size_t>> ends;
        bool closed = true;
        for (size_t i = 0; i < curves.size(); ++i) {
            closed = closed && !curves[i]->construction;
            if (curves[i]->kind != CurveKind::Circle) { ends[curves[i]->a].push_back(i); ends[curves[i]->b].push_back(i); }
        }
        for (const auto& [id, e] : ends) closed = closed && e.size() == 2;
        if (!closed) continue;
        InkShape k;
        k.ink = ink;
        std::vector<char> used(curves.size());
        for (size_t start = 0; start < curves.size(); ++start) {
            k.curves.push_back(curves[start]->id);
            if (used[start]) continue;
            Loop l;
            int from = curves[start]->a;
            for (size_t i = start; !used[i];) {
                used[i] = 1;
                const auto& c = *curves[i];
                const double end = whole(s, c);
                const bool forward = c.a == from;
                const Dot a = along(s, c, 0), b = along(s, c, end);
                l.push_back(forward ? Piece{c.id, 0, end, a, b} : Piece{c.id, end, 0, b, a});
                if (c.kind == CurveKind::Circle) break;
                from = forward ? c.b : c.a;
                const auto& e = ends[from];
                i = used[e[0]] ? e[1] : e[0];
            }
            k.edges.push_back(edgesOf(s, l));
            k.loops.push_back(std::move(l));
        }
        k.box = around(s, k.curves);
        out.push_back(std::move(k));
    }
    return out;
}

int addInk(Sketch& s, const std::vector<FreePath>& outline) {
    const int ink = nextInk(s);
    for (const auto& path : outline) for (int id : addPath(s, path)) for (auto& c : s.curves) if (c.id == id) c.ink = ink;
    return ink;
}

bool joinInk(Sketch& s, int ink, double width) {
    for (int attempt = 0; attempt < kTries; ++attempt) {
        Sketch next = s;
        if (attempt) {
            std::vector<int> mine;
            for (const auto& c : next.curves) if (c.ink == ink) for (int id : {c.a, c.b, c.c}) mine.push_back(id);
            for (auto& p : next.points) if (has(mine, p.id)) p.at = p.at + kNudge[attempt];
        }
        const auto shapes = inkShapes(next);
        const auto own = std::find_if(shapes.begin(), shapes.end(), [&](const InkShape& k) { return k.ink == ink; });
        if (own == shapes.end()) return false;
        std::vector<const InkShape*> with{&*own};
        std::vector<int> old = own->curves;
        for (const auto& k : shapes) if (k.ink != ink && cross(next, *own, k)) { with.push_back(&k); old.insert(old.end(), k.curves.begin(), k.curves.end()); }
        if (with.size() < 2) return false;
        Sketch t = next;
        t.curves.erase(std::remove_if(t.curves.begin(), t.curves.end(), [&](const SketchCurve& c) { return !has(old, c.id); }), t.curves.end());
        t.rules.clear();
        std::vector<Region> joined;
        if (!outlineOf(t, [&](Dot p) { return std::any_of(with.begin(), with.end(), [&](const InkShape* k) { return k->holds(p); }); }, own->box, joined) || joined.empty()) continue;
        for (auto& r : joined) // slits between strokes that nobody meant
            r.holes.erase(std::remove_if(r.holes.begin(), r.holes.end(), [&](const Loop& h) { return areaOf(t, h) < 0.03 * width * width; }), r.holes.end());
        replace(next, t, old, joined, ink, nullptr);
        s = std::move(next);
        return true;
    }
    return false;
}

bool eraseUnder(Sketch& s, const std::vector<FreePath>& outline, double width, std::vector<std::pair<int, int>>* made) {
    bool changed = false;
    std::vector<int> done;
    for (int attempt = 0; attempt < kTries; ++attempt) {
        std::vector<FreePath> moved = outline;
        const Dot by = kNudge[attempt];
        for (auto& f : moved) for (auto& q : f.pieces) { q.a = q.a + by; q.b = q.b + by; q.c = q.c + by; }
        Sketch t = s; // the rubber alone, with the points of everything
        t.curves.clear();
        t.rules.clear();
        addInk(t, moved);
        const auto rubbers = inkShapes(t);
        if (rubbers.empty()) return changed;
        const InkShape& rubber = rubbers[0];
        const std::vector<SketchCurve> alone = t.curves;
        bool again = false;
        const auto shapes = inkShapes(s);
        const Sketch before = s;
        for (const auto& k : shapes) {
            if (has(done, k.ink) || !k.box.meets(rubber.box)) continue;
            t.curves = alone;
            for (int id : k.curves) t.curves.push_back(*before.curve(id));
            for (auto& c : t.curves) if (has(rubber.curves, c.id)) c.ink = 0;
            if (!cross(t, k, rubber)) { done.push_back(k.ink); continue; }
            std::vector<Region> left;
            if (!outlineOf(t, [&](Dot p) { return k.holds(p) && !rubber.holds(p); }, rubber.box, left)) { again = true; continue; }
            left.erase(std::remove_if(left.begin(), left.end(), [&](const Region& r) { return r.area < 0.02 * width * width; }), left.end()); // crumbs
            replace(s, t, k.curves, left, k.ink, made);
            done.push_back(k.ink);
            if (made) for (const auto& m : *made) done.push_back(m.first);
            changed = true;
        }
        if (attempt) { if (!again) return changed; continue; }
        // Thin lines, and shapes that are open
        std::vector<int> closed;
        for (const auto& k : shapes) closed.insert(closed.end(), k.curves.begin(), k.curves.end());
        for (const auto& c : before.curves) {
            if ((!c.ink && !c.hand) || c.fixed || has(closed, c.id) || !boxOf(before, c).meets(rubber.box)) continue;
            t.curves = alone;
            t.curves.push_back(c);
            const double end = whole(before, c), tiny = kSame / perUnit(before, c);
            const bool round = c.kind == CurveKind::Circle;
            std::vector<double> cuts;
            for (const auto& x : crossings(t, c.id)) cuts.push_back(x.t);
            if (!round || cuts.empty()) { cuts.push_back(0); cuts.push_back(end); }
            std::sort(cuts.begin(), cuts.end());
            if (round && cuts.back() - cuts.front() < 360 - 1e-9) cuts.push_back(cuts.front() + 360);
            std::vector<std::pair<double, double>> keep;
            bool cut = false;
            for (size_t i = 0; i + 1 < cuts.size(); ++i) {
                if (cuts[i + 1] - cuts[i] < tiny) continue;
                if (rubber.holds(along(t, c, (cuts[i] + cuts[i + 1]) / 2))) { cut = true; continue; }
                if (!keep.empty() && std::abs(keep.back().second - cuts[i]) < 2 * tiny) keep.back().second = cuts[i + 1]; else keep.push_back({cuts[i], cuts[i + 1]});
            }
            if (!cut) continue;
            if (round && keep.size() > 1 && std::abs(keep.back().second - keep.front().first - 360) < 2 * tiny) { keep.front().first = keep.back().first - 360; keep.pop_back(); }
            s.cut(c.id, keep);
            changed = true;
        }
        if (!again) return changed;
    }
    return changed;
}

} // namespace tabcad
