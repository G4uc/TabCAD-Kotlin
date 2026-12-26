#include "Bent.h"
#include <algorithm>
#include <cmath>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kStep = 7.5; // of `t` between two samples
double turned(double degrees) { degrees = std::fmod(degrees, 360); return degrees < 0 ? degrees + 360 : degrees; }
Dot least(Dot a, Dot b) { return {std::min(a.x, b.x), std::min(a.y, b.y)}; }
Dot most(Dot a, Dot b) { return {std::max(a.x, b.x), std::max(a.y, b.y)}; }
// a[i] x[i-1] + b[i] x[i] + c[i] x[i+1] = y[i]
void tridiagonal(const std::vector<double>& a, std::vector<double> b, const std::vector<double>& c, std::vector<Dot>& y) {
    const size_t n = b.size();
    for (size_t i = 1; i < n; ++i) { const double k = a[i] / b[i - 1]; b[i] -= k * c[i - 1]; y[i] = y[i] - y[i - 1] * k; }
    for (size_t i = n; i-- > 0;) y[i] = (i + 1 < n ? y[i] - y[i + 1] * c[i] : y[i]) * (1 / b[i]);
}
// Does the straight way from a to b cross the ray from q to the right?
int crosses(Dot a, Dot b, Dot q) {
    if ((a.y > q.y) == (b.y > q.y)) return 0;
    const bool up = b.y > a.y;
    double side = cross(b - a, q - a);
    if (side == 0) side = up ? -1 : 1;
    return (side > 0) == up ? (up ? 1 : -1) : 0;
}
}

Bent::Bent(Dot centre, Dot major, Dot minor, const Dot* from, const Dot* to) : m_c(centre), m_u(major - centre) {
    const double a = std::max(size(m_u), 1e-9), b = std::max(size(minor - centre), 1e-9);
    if (size(m_u) < 1e-9) m_u = {1e-9, 0};
    m_v = Dot{-m_u.y, m_u.x} * (b / a);
    m_closed = !from || !to;
    if (!m_closed) {
        m_start = angleOf(*from);
        m_end = turned(angleOf(*to) - m_start);
        if (m_end < 1e-9) m_end = 360;
    }
    m_box = around();
}

Bent::Bent(const std::vector<Dot>& p, bool closed) : m_closed(closed) {
    const size_t n = p.size() - 1; // spans
    std::vector<double> h(n);
    for (size_t i = 0; i < n; ++i) h[i] = std::sqrt(std::max(size(p[i + 1] - p[i]), 1e-9)); // the root keeps uneven points from making loops
    std::vector<Dot> m(n + 1); // second derivatives at the points
    const auto slope = [&](size_t i) { return (p[i + 1] - p[i]) * (1 / h[i]); };
    if (!closed && n > 1) { // its first and last piece are bent evenly
        std::vector<double> a(n - 1), b(n - 1), c(n - 1);
        std::vector<Dot> y(n - 1);
        for (size_t i = 1; i < n; ++i) { a[i - 1] = h[i - 1]; b[i - 1] = 2 * (h[i - 1] + h[i]); c[i - 1] = h[i]; y[i - 1] = (slope(i) - slope(i - 1)) * 6; }
        b.front() += h[0];
        b.back() += h[n - 1];
        tridiagonal(a, b, c, y);
        for (size_t i = 1; i < n; ++i) m[i] = y[i - 1];
        m[0] = m[1];
        m[n] = m[n - 1];
    } else if (closed && n > 2) { // goes round: two corners of the matrix are not zero (Sherman and Morrison)
        std::vector<double> a(n), b(n), c(n);
        std::vector<Dot> y(n), z(n);
        for (size_t i = 0; i < n; ++i) { const size_t j = (i + n - 1) % n; a[i] = h[j]; b[i] = 2 * (h[j] + h[i]); c[i] = h[i]; y[i] = (slope(i) - slope(j)) * 6; }
        const double corner = h[n - 1], g = -b[0];
        b[0] -= g;
        b[n - 1] -= corner * corner / g;
        z[0] = {g, g};
        z[n - 1] = {corner, corner};
        tridiagonal(a, b, c, y);
        tridiagonal(a, b, c, z);
        const double k = corner / g, d = 1 + z[0].x + k * z[n - 1].x;
        const Dot f = (y[0] + y[n - 1] * k) * (1 / d);
        for (size_t i = 0; i < n; ++i) m[i] = y[i] - f * z[i].x;
        m[n] = m[0];
    }
    double knot = 0;
    for (size_t i = 0; i < n; ++i) {
        Span s{h[i], knot, {}, {}};
        s.a[0] = p[i];
        s.a[1] = slope(i) - (m[i] * 2 + m[i + 1]) * (h[i] / 6);
        s.a[2] = m[i] * 0.5;
        s.a[3] = (m[i + 1] - m[i]) * (1 / (6 * h[i]));
        const Dot u = p[i] + s.a[1] * (h[i] / 3), v = p[i + 1] - (s.a[1] + (s.a[2] * 2 + s.a[3] * (3 * h[i])) * h[i]) * (h[i] / 3);
        s.box = {least(least(p[i], p[i + 1]), least(u, v)), most(most(p[i], p[i + 1]), most(u, v))}; // it stays between the poles
        m_spans.push_back(s);
        knot += h[i];
    }
    m_end = kSpan * double(n);
    m_box = m_spans[0].box;
    for (const auto& s : m_spans) m_box = {least(m_box.low, s.box.low), most(m_box.high, s.box.high)};
}

void Bent::sample() const {
    const int n = std::max(4, int(std::ceil(m_end / kStep - 1e-9)));
    for (int i = 0; i <= n; ++i) m_dots.push_back(at(m_end * i / n));
}
const Bent::Span& Bent::span(double t, double& u, double& turns) const {
    turns = 0;
    if (m_closed && (t < 0 || t > m_end)) { turns = std::floor(t / m_end); t -= turns * m_end; }
    const size_t i = size_t(std::clamp(t / kSpan, 0., double(m_spans.size()) - 1e-12));
    const Span& s = m_spans[std::min(i, m_spans.size() - 1)];
    u = (t / kSpan - double(std::min(i, m_spans.size() - 1))) * s.h;
    return s;
}
Dot Bent::at(double t) const {
    if (round()) { const double w = (m_start + t) * kPi / 180; return m_c + m_u * std::cos(w) + m_v * std::sin(w); }
    double u, k;
    const Span& s = span(t, u, k);
    return s.a[0] + (s.a[1] + (s.a[2] + s.a[3] * u) * u) * u;
}
Dot Bent::way(double t) const {
    if (round()) { const double w = (m_start + t) * kPi / 180; return (m_v * std::cos(w) - m_u * std::sin(w)) * (kPi / 180); }
    double u, k;
    const Span& s = span(t, u, k);
    return (s.a[1] + (s.a[2] * 2 + s.a[3] * (3 * u)) * u) * (s.h / kSpan);
}
Dot Bent::bend(double t) const {
    if (round()) return (m_c - at(t)) * (kPi / 180 * kPi / 180);
    double u, k;
    const Span& s = span(t, u, k);
    return (s.a[2] * 2 + s.a[3] * (6 * u)) * (s.h / kSpan * s.h / kSpan);
}
void Bent::places(double from, double to, double tolerance, std::vector<double>& t) const { // a way is off by h^2 / 8 of the second derivative
    if (round()) {
        const int n = std::clamp(int(std::ceil((to - from) * kPi / 180 * std::sqrt(size(m_u) / (8 * tolerance)))), 2 + int((to - from) / 30), 2 + int((to - from) / 2));
        for (int i = 1; i <= n; ++i) t.push_back(from + (to - from) * i / n);
        return;
    }
    for (double a = from; a < to - 1e-9;) { // over no point of the spline
        const double b = std::min(to, (std::floor(a / kSpan + 1e-9) + 1) * kSpan);
        double u, k;
        const Span& s = span((a + b) / 2, u, k);
        const double most = std::max(size(s.a[2] * 2), size(s.a[2] * 2 + s.a[3] * (6 * s.h)));
        const int n = std::clamp(int(std::ceil((b - a) / kSpan * s.h * std::sqrt(most / (8 * tolerance)))), 1, 40);
        for (int i = 1; i <= n; ++i) t.push_back(a + (b - a) * i / n);
        a = b;
    }
}
double Bent::angleOf(Dot p) const {
    const double k = cross(m_u, m_v);
    return std::atan2(cross(m_u, p - m_c) / k, cross(p - m_c, m_v) / k) * 180 / kPi;
}

double Bent::nearest(Dot p) const {
    if (m_dots.empty()) sample();
    const int n = int(m_dots.size()) - 1;
    const double step = m_end / n;
    double best = 1e300, where = 0;
    const auto look = [&](double t) { const double d = size(at(t) - p); if (d < best) { best = d; where = t; } };
    if (!m_closed) { look(0); look(m_end); }
    const auto away = [&](int i) { const Dot d = m_dots[size_t(m_closed ? (i % n + n) % n : std::clamp(i, 0, n))] - p; return std::sqrt(dot(d, d)); };
    double before = away(-1), now = away(0);
    for (int i = 0; i < n + (m_closed ? 0 : 1); ++i) {
        const double next = away(i + 1);
        if (now > before || now > next) { before = now; now = next; continue; }
        const double reach = std::max(size(m_dots[size_t(std::min(i + 1, n))] - m_dots[size_t(std::min(i, n))]), size(m_dots[size_t(std::max(i, 1))] - m_dots[size_t(std::max(i, 1) - 1)]));
        if (now - 1.5 * reach < best) { // the way to p stands upright on the curve somewhere here
            double lo = (i - 1) * step, hi = (i + 1) * step;
            if (!m_closed) { lo = std::max(lo, 0.); hi = std::min(hi, m_end); }
            double t = i * step;
            for (int k = 0; k < 60 && hi - lo > 1e-13 * m_end; ++k) {
                const Dot off = at(t) - p, w = way(t);
                const double g = dot(off, w), slope = dot(w, w) + dot(off, bend(t));
                if (g > 0) hi = t; else lo = t;
                double to = slope > 0 ? t - g / slope : lo - 1;
                if (!(to > lo && to < hi)) to = (lo + hi) / 2;
                if (std::abs(to - t) < 1e-13 * m_end) break;
                t = to;
            }
            look(t);
        }
        before = now;
        now = next;
    }
    if (!m_closed) return where;
    where = std::fmod(where, m_end);
    return where < 0 ? where + m_end : where;
}

double Bent::length(double from, double to) const {
    if (from > to) std::swap(from, to);
    static const double x[] = {0.1488743389816312, 0.4333953941292472, 0.6794095682990244, 0.8650633666889845, 0.9739065285171717};
    static const double w[] = {0.2955242247147529, 0.2692667193099963, 0.2190863625159820, 0.1494513491505806, 0.0666713443086881};
    double sum = 0;
    const double step = kSpan / 2;
    for (double t = from; t < to - 1e-12;) { // never over a point of a spline
        const double next = std::min(to, (std::floor(t / step + 1e-9) + 1) * step), m = (t + next) / 2, h = (next - t) / 2;
        for (int i = 0; i < 5; ++i) sum += w[i] * h * (size(way(m + h * x[i])) + size(way(m - h * x[i])));
        t = next;
    }
    return sum;
}
double Bent::bulge(double from, double to) const {
    if (round()) { const double w = (to - from) * kPi / 180; return cross(m_u, m_v) / 2 * (w - std::sin(w)); }
    if (from > to) return -bulge(to, from);
    const Dot a = at(from);
    double sum = 0;
    for (double t = from; t < to - 1e-12;) { // three places are exact for the fifth degree
        const double next = std::min(to, (std::floor(t / kSpan + 1e-9) + 1) * kSpan), m = (t + next) / 2, h = (next - t) / 2, x = std::sqrt(0.6) * h;
        const auto f = [&](double s) { return cross(at(s) - a, way(s)) / 2; };
        sum += h * (5. / 9 * (f(m - x) + f(m + x)) + 8. / 9 * f(m));
        t = next;
    }
    return sum;
}
Box Bent::around() const { // an ellipse
    const Dot r{std::hypot(m_u.x, m_v.x), std::hypot(m_u.y, m_v.y)};
    if (m_closed) return {m_c - r, m_c + r};
    Box b{least(at(0), at(m_end)), most(at(0), at(m_end))};
    const auto far = [&](double angle) { const double t = turned(angle * 180 / kPi - m_start); if (t < m_end) { b.low = least(b.low, at(t)); b.high = most(b.high, at(t)); } };
    for (double half : {0., kPi}) { far(std::atan2(m_v.x, m_u.x) + half); far(std::atan2(m_v.y, m_u.y) + half); }
    return b;
}

int Bent::turns(double from, double to, Dot a, Dot b, Dot q) const {
    struct Walk {
        const Bent& c;
        Dot q;
        int go(double s, double t, Dot p, Dot r, int depth) const { // straight ways, finer where the point is close
            const Dot k = p + c.way(s) * ((t - s) / 3), l = r - c.way(t) * ((t - s) / 3), low = least(least(p, r), least(k, l)), high = most(most(p, r), most(k, l));
            if (depth > 40 || q.x < low.x || q.x > high.x || q.y < low.y || q.y > high.y) return crosses(p, r, q);
            const double m = (s + t) / 2;
            const Dot e = c.at(m);
            return go(s, m, p, e, depth + 1) + go(m, t, e, r, depth + 1);
        }
    };
    const auto apart = [&](const Box& k) { return q.x < k.low.x - 1e-6 || q.x > k.high.x + 1e-6 || q.y < k.low.y - 1e-6 || q.y > k.high.y + 1e-6; };
    if (apart(m_box)) return crosses(a, b, q); // as if it were straight
    const Walk walk{*this, q};
    const bool back = from > to;
    const double low = std::min(from, to), high = std::max(from, to);
    std::vector<double> cuts{low}; // never over a point, where another cubic begins
    for (double k = std::floor(low / kSpan + 1e-9) + 1; k * kSpan < high - 1e-9; ++k) cuts.push_back(k * kSpan);
    cuts.push_back(high);
    int n = 0;
    Dot p = back ? b : a;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        const Dot r = i + 2 == cuts.size() ? (back ? a : b) : at(cuts[i + 1]);
        // way() at a point belongs to the piece after it; a tiny step back is close enough for the box
        double u, k;
        n += apart(span((cuts[i] + cuts[i + 1]) / 2, u, k).box) ? crosses(p, r, q) : walk.go(cuts[i], cuts[i + 1] - 1e-9 * kSpan, p, r, 0);
        p = r;
    }
    return back ? -n : n;
}

void Bent::poles(double from, double to, std::vector<Dot>& poles, std::vector<double>& knots) const {
    poles.clear();
    const double all = m_spans.back().knot + m_spans.back().h;
    const auto knotAt = [&](double t) { double u, k; const Span& s = span(t, u, k); return k * all + s.knot + u; };
    const double first = knotAt(from), last = m_closed && to >= m_end && std::abs(std::remainder(to, m_end)) < 1e-12 ? std::round(to / m_end) * all : knotAt(to);
    knots = {first};
    std::vector<std::pair<const Span*, double>> pieces; // with what has to be added to its knots
    const double tiny = 1e-7 * (last - first);
    const int turns = m_closed ? int(std::ceil(to / m_end)) + 1 : 1;
    for (int k = m_closed ? int(std::floor(from / m_end)) : 0; k < turns; ++k) for (const auto& s : m_spans) {
        const double a = k * all + s.knot, b = a + s.h;
        if (b <= first + tiny || a >= last - tiny) continue;
        pieces.push_back({&s, k * all});
        if (b < last - tiny) knots.push_back(b);
    }
    knots.push_back(last);
    std::vector<double> flat(3, first);
    flat.insert(flat.end(), knots.begin(), knots.end());
    flat.insert(flat.end(), 3, last);
    for (size_t j = 0; j + 4 < flat.size(); ++j) { // the polar form of the cubic that lives there
        const auto& [s, more] = pieces[std::min(j, pieces.size() - 1)];
        const double x = flat[j + 1] - more - s->knot, y = flat[j + 2] - more - s->knot, z = flat[j + 3] - more - s->knot;
        poles.push_back(s->a[0] + s->a[1] * ((x + y + z) / 3) + s->a[2] * ((x * y + y * z + z * x) / 3) + s->a[3] * (x * y * z));
    }
}

std::shared_ptr<const Bent> bentOf(const Sketch& s, const SketchCurve& c) {
    struct Known { std::vector<Dot> from; CurveKind kind = CurveKind::Line; std::shared_ptr<const Bent> bent; };
    static thread_local std::vector<Known> known(512);
    Known& k = known[size_t(c.id) % known.size()];
    if (k.bent && k.kind == c.kind && k.bent->closed() == isClosed(c)) { // the same points as before?
        size_t i = 0;
        const auto is = [&](int id) { if (i >= k.from.size()) return false; const Dot p = s.at(id), &q = k.from[i++]; return p.x == q.x && p.y == q.y; };
        bool same = c.kind != CurveKind::Ellipse || is(c.c);
        for (size_t n = 0; same && n < c.through.size(); ++n) same = is(c.through[n]);
        if (same && c.kind == CurveKind::Ellipse && c.a) same = is(c.a) && is(c.b);
        if (same && i == k.from.size()) return k.bent;
    }
    std::vector<Dot> p;
    if (c.kind == CurveKind::Ellipse) { p = {s.at(c.c), s.at(c.through[0]), s.at(c.through[1])}; if (c.a) { p.push_back(s.at(c.a)); p.push_back(s.at(c.b)); } }
    else for (int id : c.through) p.push_back(s.at(id));
    k.bent = c.kind == CurveKind::Ellipse ? std::make_shared<const Bent>(p[0], p[1], p[2], c.a ? &p[3] : nullptr, c.a ? &p[4] : nullptr) : std::make_shared<const Bent>(p, isClosed(c));
    k.kind = c.kind;
    k.from = std::move(p);
    return k.bent;
}

// ---- where curves meet ------------------------------------------------------------------

Track::Track(const Sketch& s, const SketchCurve& c) : kind(c.kind), closed(isClosed(c)) {
    if (isBent(c)) { bent = bentOf(s, c); end = bent->end(); return; }
    if (kind == CurveKind::Line) { a = s.at(c.a); d = s.at(c.b) - a; return; }
    a = s.at(c.c);
    r = c.r;
    if (kind == CurveKind::Arc) { const Dot w = s.at(c.a) - a; start = std::atan2(w.y, w.x) * 180 / kPi; }
    end = sweep(s, c);
}
Dot Track::at(double t) const {
    if (bent) return bent->at(t);
    if (kind == CurveKind::Line) return a + d * t;
    const double w = (start + t) * kPi / 180;
    return {a.x + r * std::cos(w), a.y + r * std::sin(w)};
}
std::vector<Dot> polyline(const Track& c, double from, double to, double tolerance) {
    if (c.kind == CurveKind::Line) return {c.at(from), c.at(to)};
    const bool back = from > to;
    const double low = std::min(from, to), high = std::max(from, to);
    std::vector<double> t{low};
    if (c.bent) c.bent->places(low, high, tolerance, t);
    else {
        const int n = std::clamp(int(std::ceil((high - low) * kPi / 180 * std::sqrt(c.r / (8 * tolerance)))), 2 + int((high - low) / 30), 2 + int((high - low) / 2));
        for (int i = 1; i <= n; ++i) t.push_back(low + (high - low) * i / n);
    }
    if (back) std::reverse(t.begin(), t.end());
    std::vector<Dot> p{c.at(t[0])};
    for (size_t i = 1; i < t.size(); ++i) if (const Dot q = c.at(t[i]); i + 1 == t.size() || size(q - p.back()) >= tolerance / 2) p.push_back(q); // what cannot be seen is left out
    if (t.size() < 2) p.push_back(p[0]);
    return p;
}
Dot Track::way(double t) const {
    if (bent) return bent->way(t);
    if (kind == CurveKind::Line) return d;
    const double w = (start + t) * kPi / 180, k = r * kPi / 180;
    return {-k * std::sin(w), k * std::cos(w)};
}

namespace {
struct Bit { double from, to; Box box; Dot way; double turn; }; // `turn`: how far the direction goes away from `way`, as an angle
std::vector<Bit> bitsOf(const Track& x, const Box* near) {
    std::vector<Bit> out;
    const int n = x.kind == CurveKind::Line ? 1 : std::max(4, int(std::ceil(x.end / (x.bent ? kStep : 15) - 1e-9)));
    for (int i = 0; i < n; ++i) {
        const double s = x.end * i / n, t = x.end * (i + 1) / n;
        const Dot a = x.at(s), b = x.at(t);
        double off = 1e-7;
        if (n > 1) for (double f : {.25, .5, .75}) off = std::max(off, 2 * size(x.at(s + (t - s) * f) - (a + (b - a) * f)));
        Bit bit{s, t, {least(a, b) - Dot{off, off}, most(a, b) + Dot{off, off}}, b - a, 0};
        if (near && !bit.box.meets(*near)) continue;
        if (n > 1) for (double f : {0., .25, .5, .75, 1 - 1e-9}) { const Dot w = x.way(s + (t - s) * f); bit.turn = std::max(bit.turn, 1.5 * std::abs(std::atan2(cross(bit.way, w), dot(bit.way, w)))); }
        out.push_back(bit);
    }
    return out;
}
Box around(const std::vector<Bit>& bits) {
    Box b = bits[0].box;
    for (const auto& k : bits) b = {least(b.low, k.box.low), most(b.high, k.box.high)};
    return b;
}
// Do two pieces go in directions that are so different that they can meet only once?
bool once(const Bit& p, const Bit& q) {
    const double a = std::abs(std::atan2(cross(p.way, q.way), dot(p.way, q.way)));
    return std::min(a, kPi - a) > p.turn + q.turn;
}
bool meet(const Track& x, const Track& y, const Bit& p, const Bit& q, double s, double t, std::pair<double, double>& out) {
    const double ws = p.to - p.from, wt = q.to - q.from;
    int outside = 0;
    for (int k = 0; k < 60; ++k) {
        const Dot f = x.at(p.from + s * ws) - y.at(q.from + t * wt), u = x.way(p.from + s * ws) * ws, v = y.way(q.from + t * wt) * wt;
        const double det = cross(u, v), scale = dot(u, u) + dot(v, v);
        double ds, dt;
        if (std::abs(det) > 1e-11 * scale) { ds = -cross(f, v) / det; dt = -cross(f, u) / det; }
        else { ds = -dot(f, u) / (2 * dot(u, u) + 1e-300); dt = dot(f, v) / (2 * dot(v, v) + 1e-300); } // side by side: come closer first
        ds = std::clamp(ds, -0.5, 0.5);
        dt = std::clamp(dt, -0.5, 0.5);
        s = std::clamp(s + ds, -0.1, 1.1);
        t = std::clamp(t + dt, -0.1, 1.1);
        if (std::abs(ds) + std::abs(dt) < 1e-13) break;
        outside = s <= -0.1 || s >= 1.1 || t <= -0.1 || t >= 1.1 ? outside + 1 : 0;
        if (outside > 4) return false;
    }
    if (s < -1e-6 || s > 1 + 1e-6 || t < -1e-6 || t > 1 + 1e-6) return false;
    out = {std::clamp(p.from + s * ws, 0., x.end), std::clamp(q.from + t * wt, 0., y.end)};
    return size(x.at(out.first) - y.at(out.second)) < 1e-7;
}
constexpr std::pair<double, double> kStarts[] = {{.5, .5}, {0, 0}, {1, 1}, {0, 1}, {1, 0}};
} // namespace

std::vector<std::pair<double, double>> meetings(const Track& x, const Track& y) {
    std::vector<std::pair<double, double>> out;
    auto p = bitsOf(x, nullptr);
    const Box all = around(p);
    const auto q = bitsOf(y, &all);
    if (q.empty()) return out;
    const Box other = around(q);
    p.erase(std::remove_if(p.begin(), p.end(), [&](const Bit& b) { return !b.box.meets(other); }), p.end());
    for (const auto& a : p) for (const auto& b : q) if (a.box.meets(b.box)) for (const auto& [s, t] : kStarts) {
        std::pair<double, double> m;
        const bool alone = once(a, b), found = meet(x, y, a, b, s, t, m);
        if (!found) { if (alone) break; continue; }
        const Dot at = x.at(m.first);
        if (std::none_of(out.begin(), out.end(), [&](const auto& k) { return size(x.at(k.first) - at) < 1e-6; })) out.push_back(m);
        if (alone) break;
    }
    return out;
}
std::vector<std::pair<double, double>> meetings(const Track& x) {
    std::vector<std::pair<double, double>> out;
    if (!x.bent || x.bent->round()) return out;
    const auto p = bitsOf(x, nullptr);
    const size_t n = p.size();
    for (size_t i = 0; i < n; ++i) for (size_t j = i + 2; j < n; ++j) if (p[i].box.meets(p[j].box) && !(x.closed && i == 0 && j + 1 == n)) for (const auto& [s, t] : kStarts) {
        std::pair<double, double> m;
        if (!meet(x, x, p[i], p[j], s, t, m) || m.second - m.first < 1e-3 * kStep || (x.closed && m.first + x.end - m.second < 1e-3 * kStep)) continue;
        const Dot at = x.at(m.first);
        if (std::none_of(out.begin(), out.end(), [&](const auto& k) { return size(x.at(k.first) - at) < 1e-6; })) out.push_back(m);
    }
    return out;
}

} // namespace tabcad
