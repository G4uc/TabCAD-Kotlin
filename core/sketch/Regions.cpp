#include "Regions.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kJoin = 1e-6; // mm; ends closer than this are one point

bool isLine(const Sketch& s, const Piece& p) { return s.curve(p.curve)->kind == CurveKind::Line; }
Dot at(const Sketch& s, const Piece& p, double f) { return along(s, *s.curve(p.curve), p.from + (p.to - p.from) * f); }
double pieceLength(const Sketch& s, const Piece& p) { return isLine(s, p) ? size(p.b - p.a) : std::abs(p.to - p.from) * kPi / 180 * s.curve(p.curve)->r; }
Piece reversed(const Piece& p) { return {p.curve, p.to, p.from, p.b, p.a}; }
// Area between a piece and the straight line that connects its ends
double bulge(const Sketch& s, const Piece& p) {
    if (isLine(s, p)) return 0;
    const double r = s.curve(p.curve)->r, w = (p.to - p.from) * kPi / 180;
    return r * r / 2 * (w - std::sin(w));
}
double signedArea(const Sketch& s, const Loop& l) {
    double a = 0;
    for (const auto& p : l) a += cross(p.a - l[0].a, p.b - l[0].a) / 2 + bulge(s, p);
    return a;
}
} // namespace

int winding(const Sketch& s, const Loop& l, Dot q) {
    double sum = 0;
    for (const auto& p : l) {
        const Dot u = p.a - q, v = p.b - q;
        sum += std::atan2(cross(u, v), dot(u, v));
        if (isLine(s, p)) continue;
        const auto& c = *s.curve(p.curve);
        if (size(q - s.at(c.c)) >= c.r) continue;
        // Inside the circle: is it between the arc and its chord? Closed circles have no chord.
        const double w = p.to - p.from;
        const double side = cross(p.b - p.a, q - p.a);
        const bool between = std::abs(w) > 360 - 1e-9 || (w > 0 ? side < 0 : side > 0);
        if (between) sum += w > 0 ? 2 * kPi : -2 * kPi;
    }
    return int(std::lround(sum / (2 * kPi)));
}

namespace {
struct Graph {
    const Sketch& s;
    std::vector<Piece> pieces;
    std::vector<Dot> spots;
    std::vector<int> from, to; // spot of each piece end
    int spot(Dot p) {
        for (size_t i = 0; i < spots.size(); ++i) if (size(spots[i] - p) < kJoin) return int(i);
        spots.push_back(p);
        return int(spots.size()) - 1;
    }
    void add(Piece p) {
        const int a = spot(p.a), b = spot(p.b);
        if (pieceLength(s, p) < 2 * kJoin) return;
        for (size_t i = 0; i < pieces.size(); ++i) { // two curves on top of each other count once
            if (!((from[i] == a && to[i] == b) || (from[i] == b && to[i] == a))) continue;
            if (size(at(s, pieces[i], .5) - at(s, p, .5)) < 1e-5 && size(at(s, pieces[i], .25) - at(s, p, from[i] == a ? .25 : .75)) < 1e-5) return;
        }
        p.a = spots[size_t(a)];
        p.b = spots[size_t(b)];
        pieces.push_back(p);
        from.push_back(a);
        to.push_back(b);
    }
    // Loops with the area on their left. Half 2i runs along piece i, half 2i + 1 against it.
    std::vector<Loop> trace() {
        for (;;) {
            const size_t n = pieces.size();
            std::vector<std::vector<int>> out(spots.size());
            for (size_t i = 0; i < n; ++i) { out[size_t(from[i])].push_back(int(2 * i)); out[size_t(to[i])].push_back(int(2 * i + 1)); }
            const auto half = [&](int h) { const Piece& p = pieces[size_t(h / 2)]; return h % 2 ? reversed(p) : p; };
            std::vector<int> place(2 * n);
            for (auto& o : out) {
                double reach = 1e300; // compare directions a little away from the spot, so that curvature counts too
                for (int h : o) reach = std::min({reach, 0.3 * pieceLength(s, pieces[size_t(h / 2)]), isLine(s, pieces[size_t(h / 2)]) ? 1e300 : 0.5 * s.curve(pieces[size_t(h / 2)].curve)->r});
                std::vector<std::pair<double, int>> order;
                for (int h : o) { const Piece p = half(h); const Dot d = at(s, p, reach / pieceLength(s, p)) - p.a; order.push_back({std::atan2(d.y, d.x), h}); }
                std::sort(order.begin(), order.end());
                for (size_t i = 0; i < order.size(); ++i) { o[i] = order[i].second; place[size_t(o[i])] = int(i); }
            }
            std::vector<int> loopOf(2 * n, -1);
            std::vector<Loop> loops;
            for (size_t h0 = 0; h0 < 2 * n; ++h0) {
                if (loopOf[h0] >= 0) continue;
                Loop l;
                for (int h = int(h0); loopOf[size_t(h)] < 0;) {
                    loopOf[size_t(h)] = int(loops.size());
                    l.push_back(half(h));
                    const int back = h ^ 1;
                    const auto& o = out[size_t(back % 2 ? to[size_t(back / 2)] : from[size_t(back / 2)])];
                    h = o[(size_t(place[size_t(back)]) + o.size() - 1) % o.size()];
                }
                loops.push_back(std::move(l));
            }
            // A piece with the same area on both sides closes nothing.
            bool loose = false;
            for (size_t i = n; i-- > 0;) if (loopOf[2 * i] == loopOf[2 * i + 1]) {
                loose = true;
                pieces.erase(pieces.begin() + long(i)); from.erase(from.begin() + long(i)); to.erase(to.begin() + long(i));
            }
            if (!loose) return loops;
        }
    }
};

// The side of the outline tells whether it is a part of a letter: "t5" for all parts of text 5.
std::string textOf(const Sketch& s, const Region& r) {
    const auto look = [&](const Loop& l) { for (const auto& p : l) if (const auto& c = *s.curve(p.curve); c.text && (p.to > p.from) != c.back) return c.text; return 0; };
    int id = look(r.outer);
    for (const auto& h : r.holes) if (!id) id = look(h);
    return id ? "t" + std::to_string(id) : "";
}
std::string keyOf(const Sketch& s, const Region& r) {
    if (const auto t = textOf(s, r); !t.empty()) return t;
    std::set<int> ids;
    for (const auto& p : r.outer) ids.insert(p.to > p.from ? p.curve : -p.curve);
    std::string k;
    for (int i : ids) k += (k.empty() ? "" : ",") + std::to_string(i);
    return k;
}
bool pointInside(const Sketch& s, Region& r, size_t every) {
    double best = -1;
    for (size_t i = 0; i < r.outer.size(); i += every) for (double f : {.5, .27, .81}) {
        const Piece& p = r.outer[i];
        const Dot m = at(s, p, f), d = at(s, p, f + 1e-4) - at(s, p, f - 1e-4);
        const Dot n = Dot{-d.y, d.x} * (1 / size(d));
        for (double step = std::sqrt(r.area); step > 1e-5 && step > best; step /= 2) {
            const Dot q = m + n * step;
            if (!contains(s, r, q)) continue;
            double room = step; // far from every edge is best
            for (const auto* l : [&] { std::vector<const Loop*> v{&r.outer}; for (const auto& h : r.holes) v.push_back(&h); return v; }())
                for (const auto& e : *l) room = std::min(room, distanceTo(s, *s.curve(e.curve), q));
            if (room > best) { best = room; r.inside = q; }
        }
    }
    return best > 0;
}

std::vector<Region> build(Graph& g) {
    const Sketch& s = g.s;
    std::vector<Region> regions;
    std::vector<Loop> outsides;
    for (auto& l : g.trace()) {
        const double a = signedArea(s, l);
        if (a > 1e-9) { Region r; r.outer = std::move(l); r.area = a; regions.push_back(std::move(r)); }
        else if (a < -1e-9) outsides.push_back(std::move(l));
    }
    for (auto& o : outsides) { // the outline of a group of curves is a hole in the smallest area around it
        const Dot p = at(s, o[0], 0.5);
        int best = -1;
        double bestArea = 0;
        for (size_t i = 0; i < regions.size(); ++i) {
            const bool own = std::any_of(regions[i].outer.begin(), regions[i].outer.end(), [&](const Piece& q) { // its own inner side
                return std::any_of(o.begin(), o.end(), [&](const Piece& w) { return w.curve == q.curve && std::abs(w.from - q.to) < 1e-12 && std::abs(w.to - q.from) < 1e-12; });
            });
            const double area = signedArea(s, regions[i].outer);
            if (own || (best >= 0 && area >= bestArea) || winding(s, regions[i].outer, p) == 0) continue;
            best = int(i);
            bestArea = area;
        }
        if (best >= 0) { regions[size_t(best)].area += signedArea(s, o); regions[size_t(best)].holes.push_back(std::move(o)); }
    }
    for (auto& r : regions) { r.key = keyOf(s, r); if (!pointInside(s, r, r.outer.size() / 24 + 1) && !pointInside(s, r, 1)) r.area = 0; }
    regions.erase(std::remove_if(regions.begin(), regions.end(), [](const Region& r) { return r.area <= 0; }), regions.end());
    return regions;
}
} // namespace

bool contains(const Sketch& s, const Region& r, Dot p) {
    if (winding(s, r.outer, p) == 0) return false;
    return std::none_of(r.holes.begin(), r.holes.end(), [&](const Loop& h) { return winding(s, h, p) != 0; });
}

std::vector<Region> findRegions(const Sketch& s) {
    Graph g{s, {}, {}, {}, {}};
    Sketch real = s; // only what can close an area
    real.curves.erase(std::remove_if(real.curves.begin(), real.curves.end(), [](const SketchCurve& c) { return c.construction; }), real.curves.end());
    std::vector<Box> boxes;
    for (const auto& c : real.curves) boxes.push_back(boxOf(real, c));
    for (size_t k = 0; k < real.curves.size(); ++k) {
        const auto& c = real.curves[k];
        const double end = c.kind == CurveKind::Line ? 1 : sweep(real, c);
        const bool closed = c.kind == CurveKind::Circle;
        const Box& box = boxes[k];
        std::vector<double> cuts;
        for (const auto& x : crossings(real, c.id, &boxes)) cuts.push_back(x.t);
        for (size_t o = 0; o < real.curves.size(); ++o) if (o != k && box.meets(boxes[o])) for (int p : {real.curves[o].a, real.curves[o].b}) { // also ends that only touch it
            double t = 0;
            if (p && box.holds(real.at(p)) && distanceTo(real, c, real.at(p), &t) < kJoin) cuts.push_back(t);
        }
        if (!closed) { cuts.push_back(0); cuts.push_back(end); }
        std::sort(cuts.begin(), cuts.end());
        const double tiny = kJoin / (c.kind == CurveKind::Line ? std::max(size(real.at(c.b) - real.at(c.a)), 1e-9) : c.r * kPi / 180);
        cuts.erase(std::unique(cuts.begin(), cuts.end(), [&](double a, double b) { return b - a < tiny; }), cuts.end());
        if (!closed) { if (cuts.front() < tiny) cuts.front() = 0; if (cuts.back() > end - tiny) cuts.back() = end; }
        if (closed && cuts.size() > 1 && cuts.front() + 360 - cuts.back() < tiny) cuts.pop_back();
        if (closed && cuts.empty()) cuts.push_back(0);
        if (closed) cuts.push_back(cuts.front() + 360);
        // Curves that share a point meet there, even when rounding puts the end of an arc a little beside it.
        const auto place = [&](double t) { return !closed && t == 0 ? real.at(c.a) : !closed && t == end ? real.at(c.b) : along(real, c, t); };
        for (size_t i = 0; i + 1 < cuts.size(); ++i) g.add({c.id, cuts[i], cuts[i + 1], place(cuts[i]), place(cuts[i + 1])});
    }
    return build(g);
}

std::vector<Region> joinRegions(const Sketch& s, const std::vector<Region>& all, const std::vector<int>& chosen) {
    Graph g{s, {}, {}, {}, {}};
    std::vector<Piece> pieces;
    const auto take = [&](const Loop& l) {
        for (const auto& p : l) { // a piece between two chosen areas appears in both directions and goes away
            const auto twin = std::find_if(pieces.begin(), pieces.end(), [&](const Piece& q) { return q.curve == p.curve && std::abs(q.from - p.to) < 1e-12 && std::abs(q.to - p.from) < 1e-12; });
            if (twin != pieces.end()) pieces.erase(twin); else pieces.push_back(p);
        }
    };
    for (int i : chosen) { take(all[size_t(i)].outer); for (const auto& h : all[size_t(i)].holes) take(h); }
    for (const auto& p : pieces) g.add(p.to > p.from ? p : reversed(p));
    auto joined = build(g);
    joined.erase(std::remove_if(joined.begin(), joined.end(), [&](const Region& r) { // holes that were not chosen
        return std::none_of(chosen.begin(), chosen.end(), [&](int i) { return contains(s, all[size_t(i)], r.inside); });
    }), joined.end());
    return joined;
}

int findRegion(const Sketch& s, const std::vector<Region>& all, const std::string& key, Dot inside) {
    int found = -1, count = 0;
    for (size_t i = 0; i < all.size(); ++i) if (all[i].key == key) {
        if (contains(s, all[i], inside)) return int(i);
        if (!count++ || size(all[i].inside - inside) < size(all[size_t(found)].inside - inside)) found = int(i);
    }
    if (count) return found;
    for (size_t i = 0; i < all.size(); ++i) if (contains(s, all[i], inside)) return int(i);
    return -1;
}

} // namespace tabcad
