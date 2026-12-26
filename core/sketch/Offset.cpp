#include "Bent.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

// Copies of curves at a distance
namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTouch = 1e-6; // mm
const char* const kTooFar = "The distance is too large here.";
Dot unit(Dot d) { const double l = size(d); return l > 1e-12 ? d * (1 / l) : Dot{1, 0}; }
Dot left(Dot d) { return {-d.y, d.x}; }

struct Leg { // a curve on the way along the chain
    const SketchCurve* c;
    Track track;
    bool forward;
    Leg(const Sketch& s, const SketchCurve& curve, bool along) : c(&curve), track(s, curve), forward(along) {}
    double t(bool start) const { return start == forward ? 0 : track.end; }
    int point(bool start) const { return start == forward ? c->a : c->b; }
    Dot at(bool start) const { return track.at(t(start)); }
    Dot way(double t) const { return unit(track.way(std::min(t, track.end - (track.bent ? 1e-9 : 0)))) * (forward ? 1 : -1); }
};
bool has(const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); }
bool meet(const Sketch& s, int p, int q) { return p == q || size(s.at(p) - s.at(q)) < kTouch; }

// In the order in which they follow each other; empty when they are not one way
std::vector<Leg> legsOf(const Sketch& s, const std::vector<int>& ids) {
    std::vector<const SketchCurve*> all;
    for (int id : ids) if (const auto* c = s.curve(id)) all.push_back(c);
    std::vector<Leg> out;
    if (all.empty()) return out;
    if (all.size() == 1) { out.emplace_back(s, *all[0], true); return out; }
    const auto others = [&](const SketchCurve& c, int p) { int n = 0; for (const auto* o : all) if (o != &c) n += meet(s, o->a, p) + meet(s, o->b, p); return n; };
    const SketchCurve* first = all[0];
    bool forward = true;
    for (const auto* c : all) {
        if (isClosed(*c)) return out;
        const int a = others(*c, c->a), b = others(*c, c->b);
        if (a > 1 || b > 1) return out;
    }
    for (const auto* c : all) { // an open one begins at an end
        if (!others(*c, c->a)) { first = c; forward = true; break; }
        if (!others(*c, c->b)) { first = c; forward = false; break; }
    }
    std::vector<char> used(all.size());
    for (const SketchCurve* c = first; c;) {
        used[size_t(std::find(all.begin(), all.end(), c) - all.begin())] = 1;
        out.emplace_back(s, *c, forward);
        const int end = out.back().point(false);
        c = nullptr;
        for (size_t i = 0; i < all.size() && !c; ++i) if (!used[i] && (meet(s, all[i]->a, end) || meet(s, all[i]->b, end))) { c = all[i]; forward = meet(s, c->a, end); }
    }
    if (out.size() != all.size()) out.clear();
    return out;
}
// Do these curves cross each other somewhere else than at their ends?
bool crossing(const Sketch& s, const std::vector<int>& ids) {
    Sketch t = s;
    t.curves.erase(std::remove_if(t.curves.begin(), t.curves.end(), [&](const SketchCurve& c) { return std::find(ids.begin(), ids.end(), c.id) == ids.end(); }), t.curves.end());
    for (const auto& c : t.curves) {
        if (!meetings(Track(t, c)).empty()) return true;
        for (const auto& x : crossings(t, c.id)) {
            const auto& o = *t.curve(x.with);
            const auto end = [&](const SketchCurve& k) { return !isClosed(k) && (size(t.at(k.a) - x.at) < 1e-4 || size(t.at(k.b) - x.at) < 1e-4); };
            if (!end(c) || !end(o)) return true;
        }
    }
    return false;
}
} // namespace

std::vector<int> Sketch::chain(int id) const {
    const auto* start = curve(id);
    if (!start) return {};
    std::vector<int> ids{id};
    if (!isClosed(*start)) for (const bool ahead : {true, false}) {
        const SketchCurve* now = start;
        int end = ahead ? start->b : start->a;
        for (;;) {
            const SketchCurve* next = nullptr;
            int ways = 0;
            for (const auto& c : curves) if (&c != now && c.construction == start->construction && !isClosed(c) && !framedBy(c.id)) for (int p : {c.a, c.b}) if (meet(*this, p, end)) { next = &c; ++ways; }
            if (ways != 1 || has(ids, next->id)) break;
            ids.push_back(next->id);
            now = next;
            end = meet(*this, next->a, end) ? next->b : next->a;
        }
    }
    const auto legs = legsOf(*this, ids);
    if (legs.empty()) return {id};
    ids.clear();
    for (const auto& l : legs) ids.push_back(l.c->id);
    return ids;
}

double besideChain(const Sketch& s, const std::vector<int>& ids, Dot p) {
    double best = 1e300, side = 0;
    for (const auto& l : legsOf(s, ids)) {
        double t = 0;
        const double d = distanceTo(s, *l.c, p, &t);
        if (d >= best - 1e-9) continue;
        best = d;
        side = cross(l.way(t), p - l.track.at(t)) < 0 ? -d : d;
    }
    return side;
}

std::string Sketch::offset(const std::vector<int>& ids, double d, const std::string& text, Dot label, const Parameters* parameters, std::vector<int>& made, int& rule) {
    made.clear();
    rule = 0;
    const auto legs = legsOf(*this, ids);
    const size_t n = legs.size();
    if (!n) return "Select curves that go on from each other.";
    if (!text.empty()) {
        const Value v = parameters ? parameters->value(text) : evaluate(text);
        if (!v.ok()) return v.error;
        d = std::copysign(v.number, d);
        if (!(v.number > 0)) return "This size is not possible.";
    }
    if (!(std::abs(d) > 1e-3) || std::abs(d) > 1e6) return "This size is not possible.";
    const auto grown = [&](const Leg& l) { return l.forward ? l.c->r - d : l.c->r + d; }; // of a circle or arc
    const bool construction = legs[0].c->construction;
    Sketch next = *this;
    std::vector<std::pair<int, int>> twins; // a curve and its copy
    const auto put = [&](int id) { next.curves.back().construction = construction; made.push_back(id); return id; };

    // The part of a bent curve from t = `from` to `to`, moved to its side, between two points
    const auto bent = [&](const Leg& l, double from, double to, int first, int last) -> std::string {
        const Bent& b = *l.track.bent;
        const auto off = [&](double t) { return b.at(t) + left(l.way(t)) * d; };
        for (int i = 0; i <= 200; ++i) { // it must not be tighter than the distance anywhere
            const double t = std::min(from + (to - from) * i / 200, b.end() - 1e-9);
            const Dot w = b.way(t);
            if (1 - cross(w, b.bend(t)) / std::pow(size(w), 3) * (l.forward ? 1 : -1) * d < 0.01) return kTooFar;
        }
        std::vector<double> known;
        if (!b.round()) for (double t = Bent::kSpan; t < b.end() - 1; t += Bent::kSpan) if (t > from + 1 && t < to - 1) known.push_back((t - from) / (to - from));
        const bool closed = !first;
        const auto places = splineThrough([&](double f) { return off(from + (to - from) * f); }, known, closed, 3e-3); // mm
        if (places.empty()) return "This curve cannot be copied beside itself.";
        std::vector<int> p{closed ? next.addPoint(off(from)) : first};
        for (double f : places) if (f > 0 && f < 1) p.push_back(next.addPoint(off(from + (to - from) * f)));
        p.push_back(closed ? p.front() : last);
        put(next.addSpline(p));
        return {};
    };

    bool held = true; // one rule can hold all of it
    std::vector<std::pair<int, int>> smooth; // copies that go on into each other
    if (n == 1 && isClosed(*legs[0].c)) {
        const auto& c = *legs[0].c;
        if (isBent(c)) { held = false; if (const auto e = bent(legs[0], 0, legs[0].track.end, 0, 0); !e.empty()) return e; }
        else {
            if (grown(legs[0]) < 1e-3) return kTooFar;
            twins.push_back({c.id, put(next.addCircle(c.c, grown(legs[0])))});
        }
    } else {
        const bool closed = n > 1 && meet(*this, legs[0].point(true), legs[n - 1].point(false));
        // How far x is from the place beside a curve, and in which direction that grows
        const auto miss = [&](const Leg& l, Dot x, Dot& slope) {
            const Track& k = l.track;
            if (k.bent) { const double t = k.bent->nearest(x); slope = left(l.way(t)); return dot(x - k.at(t), slope) - d; }
            if (k.kind == CurveKind::Line) { slope = left(l.way(0)); return dot(x - k.a, slope) - d; }
            slope = unit(x - k.a) * (l.forward ? -1 : 1);
            return (size(x - k.a) - k.r) * (l.forward ? -1 : 1) - d;
        };
        // Where a place beside a bent curve belongs; at an open end that is its end, however far away the copy is
        const auto foot = [&](size_t i, bool start, Dot x) { return !closed && i == (start ? 0 : n - 1) ? legs[i].t(start) : legs[i].track.bent->nearest(x); };
        struct Place { Dot from, to; bool gone = false, round = false; }; // `round`: an arc leads to it from the one before
        std::vector<Place> at(n);
        for (size_t i = 0; i < n; ++i) at[i].gone = !isBent(*legs[i].c) && legs[i].c->kind != CurveKind::Line && grown(legs[i]) < 1e-3;
        std::vector<size_t> stay;
        for (size_t tries = 0;; ++tries) { // what is too small for it goes away, and its neighbours meet
            stay.clear();
            for (size_t i = 0; i < n; ++i) if (!at[i].gone) stay.push_back(i);
            if (stay.empty() || (stay.size() < 2 && n > 1) || (!closed && (at[0].gone || at[n - 1].gone)) || tries > n) return kTooFar;
            smooth.clear();
            if (!closed) { at[0].from = legs[0].at(true) + left(legs[0].way(legs[0].t(true))) * d; at[n - 1].to = legs[n - 1].at(false) + left(legs[n - 1].way(legs[n - 1].t(false))) * d; }
            for (size_t k = closed ? 0 : 1; k < stay.size(); ++k) {
                const size_t i = stay[k], before = stay[(k + stay.size() - 1) % stay.size()];
                const Leg &p = legs[before], &q = legs[i];
                const bool direct = (before + 1) % n == i;
                const Dot u = p.way(p.t(false)), v = q.way(q.t(true)), corner = direct ? q.at(true) : (p.at(false) + q.at(true)) * 0.5;
                const double both = 1 + dot(u, v), bend = cross(u, v);
                at[i].round = false;
                if (direct && std::abs(bend) < 1e-3 && both > 1) { at[before].to = at[i].from = corner + left(u) * d; smooth.push_back({int(before), int(i)}); continue; }
                bool fine = both > 1e-3;
                Dot x = fine ? corner + (left(u) + left(v)) * (d / both) : corner;
                const Dot first = x;
                for (int step = 0; fine && step < 60; ++step) {
                    Dot f, g;
                    const double a = miss(p, x, f), b = miss(q, x, g), det = cross(f, g);
                    if (!(std::abs(det) > 1e-9)) { fine = false; break; }
                    Dot by{(a * g.y - b * f.y) / det, (b * f.x - a * g.x) / det};
                    if (const double l = size(by); l > std::abs(d)) by = by * (std::abs(d) / l);
                    x = x - by;
                    if (size(by) < 1e-12) break;
                }
                if (fine) { Dot f, g; fine = std::abs(miss(p, x, f)) < 1e-7 && std::abs(miss(q, x, g)) < 1e-7 && size(x - first) < 4 * std::abs(d) + size(p.at(false) - q.at(true)); }
                if (fine) { at[before].to = at[i].from = x; continue; }
                if (!direct || bend * d > 0) return kTooFar;
                at[i].round = true; // they do not reach each other round the corner
                at[before].to = corner + left(u) * d;
                at[i].from = corner + left(v) * d;
            }
            bool fits = true;
            for (size_t i : stay) { // nothing may turn around
                const Leg& l = legs[i];
                bool runs;
                if (l.c->kind == CurveKind::Line) runs = dot(at[i].to - at[i].from, l.way(0)) > 1e-6;
                else if (isBent(*l.c)) { const double a = foot(i, true, at[i].from), b = foot(i, false, at[i].to); runs = l.forward ? b > a + 1e-3 : a > b + 1e-3; }
                else {
                    const Dot a = at[i].from - l.track.a, b = at[i].to - l.track.a;
                    double w = std::atan2(cross(a, b), dot(a, b)) * 180 / kPi * (l.forward ? 1 : -1);
                    if (w < 0) w += 360;
                    runs = std::abs(w - l.track.end) < 120 && w > 1e-6;
                }
                if (runs) continue;
                at[i].gone = true;
                fits = false;
            }
            if (fits) break;
        }
        held = stay.size() == n;
        std::vector<int> starts(n), ends(n), copies(n);
        for (size_t k = 0; k < stay.size(); ++k) starts[stay[k]] = next.addPoint(at[stay[k]].from);
        for (size_t k = 0; k < stay.size(); ++k) {
            const size_t i = stay[k], after = stay[(k + 1) % stay.size()];
            const bool last = !closed && k + 1 == stay.size();
            ends[i] = last || at[after].round ? next.addPoint(at[i].to) : starts[after];
        }
        for (size_t i : stay) {
            const Leg& l = legs[i];
            if (at[i].round) { // the way round the corner
                held = false;
                const size_t before = (i + n - 1) % n;
                const int corner = l.point(true);
                put(d < 0 ? next.addArc(corner, ends[before], starts[i]) : next.addArc(corner, starts[i], ends[before]));
            }
            const int from = l.forward ? starts[i] : ends[i], to = l.forward ? ends[i] : starts[i];
            if (l.c->kind == CurveKind::Line) copies[i] = put(next.addLine(from, to));
            else if (!isBent(*l.c)) { copies[i] = put(next.addArc(l.c->c, from, to)); next.curves.back().r = grown(l); }
            else {
                held = false;
                const Bent& b = *l.track.bent;
                const double t0 = foot(i, l.forward, next.at(from)), t1 = foot(i, !l.forward, next.at(to));
                const auto reach = [&](double t, int p) { // beyond its end a curve goes straight on
                    const Dot e = b.at(t) + left(l.way(t)) * d;
                    if (size(e - next.at(p)) < 1e-5) return p;
                    const int q = next.addPoint(e);
                    put(next.addLine(p, q));
                    return q;
                };
                const int first = reach(t0, from), end = reach(t1, to);
                if (const auto e = bent(l, t0, t1, first, end); !e.empty()) return e;
            }
            if (copies[i]) twins.push_back({l.c->id, copies[i]});
        }
        for (const auto& [i, j] : smooth) { // the copy stays smooth when a rule keeps the curves so
            const int a = legs[size_t(i)].c->id, b = legs[size_t(j)].c->id;
            const bool ruled = std::any_of(rules.begin(), rules.end(), [&](const SketchRule& r) { return r.kind == Rule::Tangent && has(r.items, a) && has(r.items, b); });
            held = held && ruled;
        }
        if (held) for (const auto& [i, j] : smooth) {
            std::vector<int> pair{copies[size_t(i)], copies[size_t(j)]};
            if (next.curve(pair[0])->kind != CurveKind::Line) std::swap(pair[0], pair[1]); // the line comes first
            next.rules.push_back({next.m_next++, Rule::Tangent, pair, {}, 0, false, {}});
        }
    }
    if (crossing(next, made) && !crossing(*this, ids)) { made.clear(); return kTooFar; }
    if (held) {
        Sketch ruled = next;
        SketchRule r{ruled.m_next++, Rule::Offset, {}, text, std::abs(d), false, label};
        for (const auto& [a, b] : twins) { r.items.push_back(a); r.items.push_back(b); }
        if (text.empty()) { char b[40]; std::snprintf(b, sizeof b, "%.6g", r.value); for (char& c : b) if (c == ',') c = '.'; r.text = b; }
        const int id = r.id;
        ruled.rules.push_back(std::move(r));
        if (ruled.solve()) { *this = std::move(ruled); rule = id; return {}; }
        next.rules.resize(next.rules.size() - smooth.size());
    }
    if (!next.solve()) { made.clear(); return "These curves cannot be copied beside themselves."; }
    *this = std::move(next);
    return {};
}

} // namespace tabcad
