#include "Bent.h"
#include "Regions.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <unordered_map>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kJoin = 1e-6; // mm; ends closer than this are one point

bool isLine(const Sketch& s, const Piece& p) { return s.curve(p.curve)->kind == CurveKind::Line; }
Dot at(const Sketch& s, const Piece& p, double f) { return along(s, *s.curve(p.curve), p.from + (p.to - p.from) * f); }
double pieceLength(const Sketch& s, const Piece& p) { return isLine(s, p) ? size(p.b - p.a) : lengthOf(s, *s.curve(p.curve), p.from, p.to); }
Piece reversed(const Piece& p) { return {p.curve, p.to, p.from, p.b, p.a}; }
// Area between a piece and the straight line that connects its ends
double bulge(const Sketch& s, const Piece& p) {
    if (isLine(s, p)) return 0;
    if (const auto& c = *s.curve(p.curve); isBent(c)) return bentOf(s, c)->bulge(p.from, p.to);
    const double r = s.curve(p.curve)->r, w = (p.to - p.from) * kPi / 180;
    return r * r / 2 * (w - std::sin(w));
}
double signedArea(const Sketch& s, const Loop& l) {
    double a = 0;
    for (const auto& p : l) a += cross(p.a - l[0].a, p.b - l[0].a) / 2 + bulge(s, p);
    return a;
}
} // namespace

// Counts how often a ray from the point to the right crosses the straight ways between the ends, and adds or takes
// away what lies between an arc and its chord. Both ask on which side of the chord the point is, so they always agree.
static int turns(const Edge& e, Dot a, Dot q) { // `a` is where the piece before it ends
    if (e.bent && !e.bent->round()) return e.bent->turns(e.from, e.to, a, e.b, q);
    const Dot b = e.b, d = b - a;
    const bool up = b.y > a.y, meets = (a.y > q.y) != (b.y > q.y);
    if (!meets && !e.way) return 0;
    double side = cross(d, q - a);
    if (side == 0) side = b.y > a.y ? -1 : b.y < a.y ? 1 : b.x > a.x ? 1 : -1; // as the ray counts it
    int n = meets && (side > 0) == up ? (up ? 1 : -1) : 0;
    if (!e.way) return n;
    if (e.bent) { // seen from its two axes, an ellipse is a circle
        const Dot u = e.bent->u(), v = e.bent->v(), w = q - e.c;
        const double k = cross(u, v), x = cross(w, v) / k, y = cross(u, w) / k;
        if (x * x + y * y >= 1) return n;
    } else if (dot(q - e.c, q - e.c) >= e.rr) return n;
    if (e.round || (e.way > 0 ? side < 0 : side > 0)) n += e.way; // closed circles have no chord
    return n;
}
static Edge edgeOf(const Sketch& s, const Piece& p) {
    const auto& c = *s.curve(p.curve);
    if (c.kind == CurveKind::Line) return {p.a, p.b, {}, 0, 0, false, nullptr, 0, 0};
    if (isBent(c)) { const auto b = bentOf(s, c); return {p.a, p.b, s.at(c.c), 0, p.to > p.from ? 1 : -1, std::abs(p.to - p.from) > b->end() - 1e-9 && b->closed(), b, p.from, p.to}; }
    return {p.a, p.b, s.at(c.c), c.r * c.r, p.to > p.from ? 1 : -1, std::abs(p.to - p.from) > 360 - 1e-9, nullptr, 0, 0};
}
std::vector<Edge> edgesOf(const Sketch& s, const Loop& l) {
    std::vector<Edge> v;
    for (const auto& p : l) v.push_back(edgeOf(s, p));
    return v;
}
int winding(const std::vector<Edge>& l, Dot q) {
    int n = 0;
    Dot a = l.back().b;
    for (const auto& e : l) { n += turns(e, a, q); a = e.b; }
    return n;
}
int winding(const Sketch& s, const Loop& l, Dot q) {
    int n = 0;
    Dot a = l.back().b;
    for (const auto& p : l) { n += turns(edgeOf(s, p), a, q); a = p.b; }
    return n;
}

namespace {
// The same curves with ids that are their places in the lists, so that finding one takes no time.
struct Dense {
    Sketch s;
    std::vector<int> ids; // what the curves are called in the other one
    explicit Dense(const Sketch& from) : s(from) {
        std::unordered_map<int, int> points;
        for (size_t i = 0; i < s.points.size(); ++i) { points[s.points[i].id] = int(i) + 1; s.points[i].id = int(i) + 1; }
        for (size_t i = 0; i < s.curves.size(); ++i) {
            auto& c = s.curves[i];
            ids.push_back(c.id);
            c.id = int(i) + 1;
            for (int* p : {&c.a, &c.b, &c.c}) if (*p) *p = points[*p];
            for (int& p : c.through) p = points[p];
        }
        s.rules.clear();
        s.texts.clear();
    }
    void rename(std::vector<Region>& regions) const {
        const auto all = [&](Loop& l) { for (auto& p : l) p.curve = ids[size_t(p.curve) - 1]; };
        for (auto& r : regions) { all(r.outer); for (auto& h : r.holes) all(h); }
    }
};

struct Graph {
    const Sketch& s;
    std::vector<Piece> pieces;
    std::vector<Dot> spots;
    std::vector<int> from, to; // spot of each piece end
    std::unordered_map<std::uint64_t, std::vector<int>> cells; // spots by their place, in squares larger than kJoin
    std::vector<std::vector<int>> ends;                          // the pieces that end there
    explicit Graph(const Sketch& sketch) : s(sketch) {}
    static std::uint64_t cell(std::int64_t x, std::int64_t y) { return std::uint64_t(x) * 0x9E3779B97F4A7C15u + std::uint64_t(y) * 0xC2B2AE3D27D4EB4Fu; }
    int spot(Dot p) {
        const auto x = std::int64_t(std::floor(p.x / (4 * kJoin))), y = std::int64_t(std::floor(p.y / (4 * kJoin)));
        int found = -1;
        for (std::int64_t i = -1; i <= 1; ++i) for (std::int64_t j = -1; j <= 1; ++j)
            if (const auto c = cells.find(cell(x + i, y + j)); c != cells.end())
                for (int k : c->second) if ((found < 0 || k < found) && size(spots[size_t(k)] - p) < kJoin) found = k;
        if (found >= 0) return found;
        spots.push_back(p);
        ends.emplace_back();
        cells[cell(x, y)].push_back(int(spots.size()) - 1);
        return int(spots.size()) - 1;
    }
    void add(Piece p) {
        const int a = spot(p.a), b = spot(p.b);
        if (pieceLength(s, p) < 2 * kJoin) return;
        for (const int k : ends[size_t(a)]) { // two curves on top of each other count once
            const auto i = size_t(k);
            if (!((from[i] == a && to[i] == b) || (from[i] == b && to[i] == a))) continue;
            if (size(at(s, pieces[i], .5) - at(s, p, .5)) < 1e-5 && size(at(s, pieces[i], .25) - at(s, p, from[i] == a ? .25 : .75)) < 1e-5) return;
        }
        p.a = spots[size_t(a)];
        p.b = spots[size_t(b)];
        pieces.push_back(p);
        from.push_back(a);
        to.push_back(b);
        ends[size_t(a)].push_back(int(pieces.size()) - 1);
        if (b != a) ends[size_t(b)].push_back(int(pieces.size()) - 1);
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
                for (int h : o) reach = std::min({reach, 0.3 * pieceLength(s, pieces[size_t(h / 2)]), isLine(s, pieces[size_t(h / 2)]) || isBent(*s.curve(pieces[size_t(h / 2)].curve)) ? 1e300 : 0.5 * s.curve(pieces[size_t(h / 2)].curve)->r});
                std::vector<std::pair<double, int>> order;
                for (int h : o) {
                    const Piece p = half(h);
                    double f = reach / pieceLength(s, p);
                    if (isBent(*s.curve(p.curve))) for (int k = 0; k < 8; ++k) f = std::min(f * std::clamp(reach / std::max(size(at(s, p, f) - p.a), 1e-12), 0.3, 3.), 0.9); // it does not run evenly
                    const Dot d = at(s, p, f) - p.a; order.push_back({std::atan2(d.y, d.x), h}); }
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
// About how far it is to a curve; much quicker than distanceTo(), which also says where that is.
double roomTo(const Sketch& s, const SketchCurve& c, Dot q) {
    if (c.kind == CurveKind::Line || isBent(c)) return distanceTo(s, c, q);
    const Dot m = s.at(c.c), d = q - m;
    const double off = std::abs(size(d) - c.r);
    if (c.kind == CurveKind::Circle) return off;
    const Dot a = s.at(c.a), b = s.at(c.b), u = a - m, v = b - m;
    const bool past = cross(u, d) >= 0, before = cross(d, v) >= 0;
    if (cross(u, v) > 0 ? past && before : past || before) return off;
    return std::min(size(q - a), size(q - b));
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
                for (const auto& e : *l) room = std::min(room, roomTo(s, *s.curve(e.curve), q));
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
    for (auto& r : regions) { if (!pointInside(s, r, r.outer.size() / 24 + 1) && !pointInside(s, r, 1)) r.area = 0; }
    regions.erase(std::remove_if(regions.begin(), regions.end(), [](const Region& r) { return r.area <= 0; }), regions.end());
    return regions;
}
} // namespace

bool contains(const Sketch& s, const Region& r, Dot p) {
    if (winding(s, r.outer, p) == 0) return false;
    return std::none_of(r.holes.begin(), r.holes.end(), [&](const Loop& h) { return winding(s, h, p) != 0; });
}

std::vector<Region> findRegions(const Sketch& s) {
    Sketch closing = s; // only what can close an area
    closing.curves.erase(std::remove_if(closing.curves.begin(), closing.curves.end(), [](const SketchCurve& c) { return c.construction; }), closing.curves.end());
    const Dense dense(closing);
    const Sketch& real = dense.s;
    Graph g(real);
    std::vector<Box> boxes;
    for (const auto& c : real.curves) boxes.push_back(boxOf(real, c));
    for (size_t k = 0; k < real.curves.size(); ++k) {
        const auto& c = real.curves[k];
        const double end = c.kind == CurveKind::Line ? 1 : sweep(real, c);
        const bool closed = isClosed(c);
        const Box& box = boxes[k];
        std::vector<double> cuts;
        for (const auto& x : crossings(real, c.id, &boxes)) cuts.push_back(x.t);
        if (c.kind == CurveKind::Spline) for (const auto& [a, b] : meetings(Track(real, c))) { cuts.push_back(a); cuts.push_back(b); }
        for (size_t o = 0; o < real.curves.size(); ++o) if (o != k && box.meets(boxes[o])) for (int p : {real.curves[o].a, real.curves[o].b}) { // also ends that only touch it
            double t = 0;
            if (p && box.holds(real.at(p)) && (c.kind == CurveKind::Line || isBent(c) || std::abs(size(real.at(p) - real.at(c.c)) - c.r) < 2 * kJoin) && distanceTo(real, c, real.at(p), &t) < kJoin) cuts.push_back(t);
        }
        if (!closed) { cuts.push_back(0); cuts.push_back(end); }
        std::sort(cuts.begin(), cuts.end());
        const double tiny = kJoin * end / std::max(lengthOf(real, c, 0, end), 1e-9);
        cuts.erase(std::unique(cuts.begin(), cuts.end(), [&](double a, double b) { return b - a < tiny; }), cuts.end());
        if (!closed) { if (cuts.front() < tiny) cuts.front() = 0; if (cuts.back() > end - tiny) cuts.back() = end; }
        if (closed && cuts.size() > 1 && cuts.front() + end - cuts.back() < tiny) cuts.pop_back();
        if (closed && cuts.empty()) cuts.push_back(0);
        if (closed) cuts.push_back(cuts.front() + end);
        // Curves that share a point meet there, even when rounding puts the end of an arc a little beside it.
        const auto place = [&](double t) { return !closed && t == 0 ? real.at(c.a) : !closed && t == end ? real.at(c.b) : along(real, c, t); };
        for (size_t i = 0; i + 1 < cuts.size(); ++i) g.add({c.id, cuts[i], cuts[i + 1], place(cuts[i]), place(cuts[i + 1])});
    }
    auto regions = build(g);
    dense.rename(regions);
    for (auto& r : regions) r.key = keyOf(s, r);
    return regions;
}

std::vector<Region> joinRegions(const Sketch& s, const std::vector<Region>& all, const std::vector<int>& chosen) {
    const Dense dense(s);
    std::unordered_map<int, int> places;
    for (size_t i = 0; i < dense.ids.size(); ++i) places[dense.ids[i]] = int(i) + 1;
    Graph g(dense.s);
    std::vector<Piece> pieces;
    const auto take = [&](const Loop& l) {
        for (const auto& p : l) { // a piece between two chosen areas appears in both directions and goes away
            const auto twin = std::find_if(pieces.begin(), pieces.end(), [&](const Piece& q) { return q.curve == p.curve && std::abs(q.from - p.to) < 1e-12 && std::abs(q.to - p.from) < 1e-12; });
            if (twin != pieces.end()) pieces.erase(twin); else pieces.push_back(p);
        }
    };
    for (int i : chosen) { take(all[size_t(i)].outer); for (const auto& h : all[size_t(i)].holes) take(h); }
    for (auto& p : pieces) { p.curve = places[p.curve]; g.add(p.to > p.from ? p : reversed(p)); }
    auto joined = build(g);
    dense.rename(joined);
    for (auto& r : joined) r.key = keyOf(s, r);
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
