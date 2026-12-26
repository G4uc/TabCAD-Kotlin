#include "Freehand.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
Dot unit(Dot d) { const double l = size(d); return l > 1e-12 ? d * (1 / l) : Dot{1, 0}; }
Dot normal(Dot d) { return {-d.y, d.x}; }
double turn(Dot u, Dot v) { return std::abs(std::atan2(cross(u, v), dot(u, v))) * 180 / kPi; }
double offLine(Dot p, Dot a, Dot b) {
    const Dot w = b - a;
    const double l = dot(w, w), t = l > 0 ? std::clamp(dot(p - a, w) / l, 0., 1.) : 0;
    return size(a + w * t - p);
}
double signedTurn(const std::vector<Dot>& p) { double a = 0; for (size_t i = 0; i < p.size(); ++i) a += cross(p[i] - p[0], p[(i + 1) % p.size()] - p[0]); return a; } // more than 0: counter-clockwise
double lengthOf(const std::vector<Dot>& p) { double l = 0; for (size_t i = 1; i < p.size(); ++i) l += size(p[i] - p[i - 1]); return l; }

// `n` equal steps along the points
std::vector<Dot> even(const std::vector<Dot>& p, size_t n) {
    const double step = lengthOf(p) / double(n);
    std::vector<Dot> out{p[0]};
    double gone = 0;
    for (size_t i = 1; i < p.size(); ++i) {
        const double l = size(p[i] - p[i - 1]);
        while (out.size() < n && double(out.size()) * step <= gone + l) out.push_back(p[i - 1] + (p[i] - p[i - 1]) * ((double(out.size()) * step - gone) / l));
        gone += l;
    }
    out.push_back(p.back());
    return out;
}

// Points of one stretch without corners. In a loop they go round, otherwise they go on beyond the ends as in a mirror.
struct Stretch {
    std::vector<Dot> p;
    bool loop = false; // the last point is the first one again
    Dot first, last;   // the directions at the ends, when they are known
    Dot at(int i) const {
        const int n = int(p.size()) - 1;
        if (loop) return p[size_t(((i % n) + n) % n)];
        if (i < 0) return p[0] * 2 - p[size_t(std::min(-i, n))];
        if (i > n) return p[size_t(n)] * 2 - p[size_t(std::max(2 * n - i, 0))];
        return p[size_t(i)];
    }
    void blur(double sigma) {
        const int reach = int(std::ceil(3 * sigma)), n = int(p.size()) - 1;
        std::vector<Dot> next(p.size());
        for (int i = 0; i <= n; ++i) {
            Dot sum;
            double weight = 0;
            for (int k = -reach; k <= reach; ++k) { const double w = std::exp(-0.5 * k * k / (sigma * sigma)); sum = sum + at(i + k) * w; weight += w; }
            next[size_t(i)] = sum * (1 / weight);
        }
        if (!loop) { next.front() = p.front(); next.back() = p.back(); }
        p = std::move(next);
    }
    void smooth(double sigma) { // blurring makes curves flatter; doing it again shows by how much
        blur(sigma);
        const auto once = p;
        blur(sigma);
        for (size_t i = 0; i < p.size(); ++i) p[i] = once[i] * 2 - p[i];
    }
    Dot way(int i, int k) const {
        const bool known = first.x != 0 || first.y != 0 || last.x != 0 || last.y != 0;
        return known && i == 0 ? first : known && i == int(p.size()) - 1 ? last : unit(at(i + k) - at(i - k));
    }
};

FreePiece line(Dot a, Dot b) { return {CurveKind::Line, a, b, {}, 0, false}; }
// From a in the direction t to b
FreePiece arc(Dot a, Dot t, Dot b) {
    const Dot n = normal(t), v = b - a;
    const double side = dot(n, v), s = side != 0 ? dot(v, v) / (2 * side) : 0;
    if (side == 0 || std::abs(s) > 1e5 || std::abs(side) < 1e-9) return line(a, b);
    return {CurveKind::Arc, a, b, a + n * s, std::abs(s), s > 0};
}
double sweepOf(const FreePiece& q) { // radians
    const Dot u = q.a - q.c, v = q.b - q.c;
    double w = std::atan2(cross(u, v), dot(u, v));
    if (!q.left) w = -w;
    return w <= 0 ? w + 2 * kPi : w;
}
Dot leaving(const FreePiece& q) { // the direction at b
    if (q.kind == CurveKind::Line) return unit(q.b - q.a);
    const Dot n = normal(unit(q.b - q.c));
    return q.left ? n : n * -1;
}

// Two arcs that leave a along u and arrive in b along v
bool biarc(Dot a, Dot u, Dot b, Dot v, FreePiece out[2]) {
    const Dot w = b - a;
    const double both = dot(w, u + v), k = 2 * (1 - dot(u, v)), d2 = dot(w, w);
    double d;
    if (k < 1e-9) { if (both < 1e-9) return false; d = d2 / (2 * both); }
    else d = (-both + std::sqrt(both * both + k * d2)) / k;
    if (!(d > 0) || !std::isfinite(d)) return false;
    const Dot m = (a + b + (u - v) * d) * 0.5;
    if (size(m - a) < 1e-9 || size(m - b) < 1e-9) return false;
    out[0] = arc(a, u, m);
    const FreePiece back = arc(b, v * -1, m); // the same arc the other way round
    out[1] = {back.kind, m, b, back.c, back.r, !back.left};
    for (int i = 0; i < 2; ++i) if (out[i].kind == CurveKind::Arc && sweepOf(out[i]) > 1.2 * kPi) return false;
    return true;
}

bool fits(const Stretch& s, int i, int j, double tolerance, FreePiece two[2]) {
    constexpr int kSlope = 4; // points on either side that tell the direction
    const Dot a = s.at(i), b = s.at(j);
    if (size(b - a) < 1e-9 || !biarc(a, s.way(i, kSlope), b, s.way(j, kSlope), two)) return false;
    const Dot m = two[0].b, along = leaving(two[0]);
    for (int q = i + 1; q < j; ++q) {
        const Dot p = s.at(q);
        const FreePiece& on = dot(p - m, along) < 0 ? two[0] : two[1];
        if ((on.kind == CurveKind::Line ? offLine(p, on.a, on.b) : std::abs(size(p - on.c) - on.r)) > tolerance) return false;
    }
    return true;
}
// Pairs of arcs, each as long as it can be
void fit(const Stretch& s, double tolerance, std::vector<FreePiece>& out) {
    const int n = int(s.p.size()) - 1;
    for (int i = 0; i < n;) {
        FreePiece best[2], now[2];
        int good = 0;
        for (int step = 4; ; step *= 2) { // farther and farther, then between the last two
            const int j = std::min(n, i + step);
            if (fits(s, i, j, tolerance, now)) { good = j; best[0] = now[0]; best[1] = now[1]; if (j == n) break; continue; }
            int low = std::max(good, i), high = j;
            while (high - low > 1) { const int m = (low + high) / 2; if (fits(s, i, m, tolerance, now)) { low = good = m; best[0] = now[0]; best[1] = now[1]; } else high = m; }
            break;
        }
        if (good) { out.push_back(best[0]); out.push_back(best[1]); i = good; }
        else { if (size(s.at(i + 1) - s.at(i)) > 1e-9) out.push_back(line(s.at(i), s.at(i + 1))); ++i; }
    }
}

bool roundLoop(const std::vector<Dot>& p, double most, FreePiece& out) {
    Dot c;
    for (size_t i = 1; i < p.size(); ++i) c = c + p[i] * (1. / double(p.size() - 1));
    // The centre that fits best, by least squares around the average
    double xx = 0, xy = 0, yy = 0, xr = 0, yr = 0;
    for (size_t i = 1; i < p.size(); ++i) { const Dot d = p[i] - c; const double r = dot(d, d); xx += d.x * d.x; xy += d.x * d.y; yy += d.y * d.y; xr += d.x * r / 2; yr += d.y * r / 2; }
    const double det = xx * yy - xy * xy;
    if (!(std::abs(det) > 1e-18)) return false;
    c = c + Dot{(xr * yy - yr * xy) / det, (yr * xx - xr * xy) / det};
    double r = 0;
    for (size_t i = 1; i < p.size(); ++i) r += size(p[i] - c) / double(p.size() - 1);
    for (const Dot& q : p) if (std::abs(size(q - c) - r) > most * r) return false;
    out = {CurveKind::Circle, c, c, c, r, true};
    return true;
}

// `round` and `flat`: how far a loop may be from a circle, and a stretch from a line, for its size
FreePath pieces(const std::vector<Dot>& p, bool closed, double tolerance, double step, double round = 0.07, double flat = 0.02) {
    FreePath path;
    path.closed = closed;
    const size_t n = size_t(std::clamp(std::lround(lengthOf(p) / step), closed ? 8l : 2l, 6000l));
    Stretch all{even(p, n), closed, {}, {}};
    const Stretch raw = all;
    all.smooth(0.7);
    const int count = int(n), wide = 6, narrow = 3;
    std::vector<int> corners;
    std::vector<double> bend(n + 1);
    for (int i = 0; i <= count; ++i) {
        if (!closed && (i < wide || i > count - wide)) continue;
        const Dot q = all.at(i);
        const double far = turn(q - all.at(i - wide), all.at(i + wide) - q), near = turn(q - all.at(i - narrow), all.at(i + narrow) - q);
        if (far > 50 && near > 0.7 * far) bend[size_t(i)] = near + far;
    }
    for (int i = 0; i < count; ++i) {
        const double b = bend[size_t(i)];
        bool top = b > 0;
        for (int k = 1; k <= wide && top; ++k) {
            const int before = closed ? (i - k + count) % count : std::max(0, i - k), after = closed ? (i + k) % count : std::min(count, i + k);
            top = b > bend[size_t(before)] && b >= bend[size_t(after)];
        }
        if (top) corners.push_back(i);
    }
    if (FreePiece circle; closed && corners.size() <= 1 && roundLoop(raw.p, round, circle)) { path.pieces = {circle}; return path; }
    const auto stretch = [&](std::vector<Dot> q) {
        Stretch s{std::move(q), false, {}, {}};
        const Dot a = s.p.front(), b = s.p.back();
        const double straight = std::max(1.5 * tolerance, flat * size(b - a));
        if (size(b - a) > 1e-9 && std::all_of(s.p.begin(), s.p.end(), [&](Dot d) { return offLine(d, a, b) <= straight; })) { path.pieces.push_back(line(a, b)); return; }
        s.smooth(3);
        fit(s, tolerance, path.pieces);
    };
    if (closed && corners.empty()) {
        Stretch s = raw;
        s.smooth(3);
        s.p.back() = s.p.front();
        fit(s, tolerance, path.pieces);
        return path;
    }
    if (closed) {
        for (size_t c = 0; c < corners.size(); ++c) {
            const int from = corners[c], to = c + 1 < corners.size() ? corners[c + 1] : corners[0] + count;
            std::vector<Dot> q;
            for (int i = from; i <= to; ++i) q.push_back(raw.p[size_t(i % count)]);
            stretch(std::move(q));
        }
        return path;
    }
    corners.insert(corners.begin(), 0);
    corners.push_back(count);
    for (size_t c = 0; c + 1 < corners.size(); ++c) stretch({raw.p.begin() + corners[c], raw.p.begin() + corners[c + 1] + 1});
    return path;
}
} // namespace

std::vector<Dot> sampled(const FreePath& path, double sag, std::vector<int>* owners) {
    std::vector<Dot> out;
    for (const auto& q : path.pieces) {
        const size_t before = std::max<size_t>(out.size(), 1);
        if (out.empty()) out.push_back(q.kind == CurveKind::Circle ? q.c + Dot{q.r, 0} : q.a);
        if (q.kind == CurveKind::Line) { out.push_back(q.b); if (owners) owners->push_back(int(&q - path.pieces.data())); continue; }
        const bool whole = q.kind == CurveKind::Circle;
        const double angle = whole ? 2 * kPi : sweepOf(q), most = 2 * std::acos(std::clamp(1 - sag / q.r, -1., 1.));
        const int parts = std::max(whole ? 8 : 1, int(std::ceil(angle / std::max(most, 0.01))));
        const Dot u = whole ? Dot{q.r, 0} : q.a - q.c;
        const double way = q.left ? 1 : -1;
        for (int i = 1; i < parts; ++i) { const double t = way * angle * i / parts; out.push_back(q.c + u * std::cos(t) + normal(u) * std::sin(t)); }
        out.push_back(whole ? out[0] : q.b);
        if (owners) owners->insert(owners->end(), out.size() - before, int(&q - path.pieces.data()));
    }
    return out;
}

FreePath smoothStroke(const std::vector<Dot>& points, double tolerance, double close) {
    std::vector<Dot> p;
    for (const Dot& q : points) if (p.empty() || size(q - p.back()) > 1e-6) p.push_back(q);
    const double length = lengthOf(p);
    if (p.size() < 2 || length < 4 * tolerance) return {};
    const Dot gap = p.front() - p.back();
    const bool closed = close >= 0 && size(gap) < std::max(close, 0.05 * length) && length > 4 * size(gap) && length > 12 * tolerance;
    if (closed) { // the gap is spread over the whole stroke
        double gone = 0;
        Dot last = p[0];
        for (auto& q : p) { gone += size(q - last); last = q; q = q + gap * (gone / length); }
        p.back() = p.front();
    }
    return pieces(p, closed, tolerance, 2 * tolerance);
}

FreePath outlined(const std::vector<Dot>& ring, double tolerance) {
    std::vector<Dot> p = ring;
    if (p.size() < 3) return {};
    p.push_back(p[0]);
    double all = 0;
    for (size_t i = 1; i < p.size(); ++i) all += cross(p[i - 1] - p[0], p[i] - p[0]) / 2;
    const double r = std::sqrt(std::abs(all) / kPi);
    return pieces(p, true, tolerance, std::max(0.75, tolerance), r > 0 ? std::min(0.07, tolerance / r) : 0, 0);
}

FreePath traced(const std::vector<Dot>& ring, double tolerance, double straight, double corner) {
    FreePath path;
    path.closed = true;
    const int n = int(ring.size());
    if (n < 3) return path;
    const auto at = [&](int i) { return ring[size_t((i % n + n) % n)]; };
    std::vector<Dot> closed = ring;
    closed.push_back(ring[0]);
    if (FreePiece circle; roundLoop(even(closed, 64), 0.006, circle)) { circle.left = signedTurn(ring) > 0; path.pieces = {circle}; return path; }
    // Where something ends: at corners and at both ends of long lines
    std::vector<char> stop(static_cast<size_t>(n)), hard(static_cast<size_t>(n));
    const auto isLong = [&](int i) { return size(at(i + 1) - at(i)) > straight; }; // from i to the next one
    for (int i = 0; i < n; ++i) {
        hard[size_t(i)] = turn(at(i) - at(i - 1), at(i + 1) - at(i)) > corner;
        stop[size_t(i)] = hard[size_t(i)] || isLong(i) || isLong((i + n - 1) % n);
    }
    const auto begin = std::find(stop.begin(), stop.end(), 1);
    const double length = lengthOf(closed);
    const auto steps = [&](const std::vector<Dot>& p) { return size_t(std::clamp(std::lround(lengthOf(p) / std::max(tolerance * 2, length / 4000)), 8l, 4000l)); };
    if (begin == stop.end()) {
        Stretch s{even(closed, steps(closed)), true, {}, {}};
        s.p.back() = s.p.front();
        fit(s, tolerance, path.pieces);
        return path;
    }
    const int from = int(begin - stop.begin());
    for (int i = from; i < from + n;) {
        int j = i + 1;
        while (!stop[size_t(j % n)]) ++j;
        if (j == i + 1) { path.pieces.push_back(line(at(i), at(j))); i = j; continue; }
        std::vector<Dot> p;
        for (int k = i; k <= j; ++k) p.push_back(at(k));
        Stretch s{even(p, steps(p)), false, {}, {}};
        s.p.back() = p.back();
        // Next to a long line without a corner the curve goes on in its direction, otherwise as its first points tell.
        const auto bent = [&](Dot a, Dot b, Dot c) { const Dot u = unit(b - a), v = unit(c - b); return unit(u * 2 - unit(u + v)); };
        s.first = !hard[size_t(i % n)] && isLong(((i - 1) % n + n) % n) ? unit(at(i) - at(i - 1)) : bent(p[0], p[1], p[2]);
        s.last = !hard[size_t(j % n)] && isLong(j % n) ? unit(at(j + 1) - at(j)) : bent(p[p.size() - 1], p[p.size() - 2], p[p.size() - 3]) * -1;
        fit(s, tolerance, path.pieces);
        i = j;
    }
    return path;
}

FreePath roundDot(Dot at, double width) { return {{{CurveKind::Circle, at, at, at, width / 2, true}}, true}; }

std::vector<FreePath> outlineStroke(const FreePath& path, double width) {
    if (path.pieces.empty() || !(width > 0)) return {};
    if (const auto& q = path.pieces[0]; q.kind == CurveKind::Circle) {
        std::vector<FreePath> rings{roundDot(q.c, 2 * q.r + width)};
        if (2 * q.r > width * 1.02) rings.push_back(roundDot(q.c, 2 * q.r - width));
        return rings;
    }
    // The distance to the stroke on a grid around it. The outline is where it is half of the width, whatever crosses.
    std::vector<int> owner; // the piece of every short line
    const auto p = sampled(path, width * 1e-3, &owner);
    const int count = int(path.pieces.size());
    // What the outline follows: one side of a piece (2 i + 1 and 2 i + 2), or the round of a corner or end (-1 - i)
    const auto smooth = [&](int i) { // from piece i to the next one
        if (i == count - 1 && !path.closed) return false;
        const auto &a = path.pieces[size_t(i)], &b = path.pieces[size_t((i + 1) % count)];
        const FreePiece back{b.kind, b.b, b.a, b.c, b.r, !b.left};
        return turn(leaving(a), leaving(back) * -1) < 1;
    };
    std::vector<char> joined;
    for (int i = 0; i < count; ++i) joined.push_back(smooth(i));
    const auto follow = [&](size_t part, double s, Dot at) {
        const int i = owner[part];
        const bool first = part == 0 || owner[part - 1] != i, last = part + 1 == owner.size() || owner[part + 1] != i;
        if (last && s > 1 - 1e-9 && !joined[size_t(i)]) return -1 - (i + 1 == count && path.closed ? 0 : i + 1);
        if (first && s < 1e-9 && !(i ? joined[size_t(i - 1)] : path.closed && joined.back())) return -1 - i;
        return 2 * i + (cross(p[part + 1] - p[part], at - p[part]) > 0 ? 1 : 2);
    };
    const auto onto = [&](int what, Dot q) { // the nearest point of that outline
        if (what < 0) { const Dot c = -1 - what < count ? path.pieces[size_t(-1 - what)].a : path.pieces.back().b; return c + unit(q - c) * (width / 2); }
        const auto& k = path.pieces[size_t((what - 1) / 2)];
        const bool left = what % 2;
        if (k.kind == CurveKind::Line) { const Dot u = unit(k.b - k.a); return k.a + u * dot(q - k.a, u) + normal(u) * (left ? width / 2 : -width / 2); }
        return k.c + unit(q - k.c) * std::abs(k.r + (left == k.left ? -width / 2 : width / 2));
    };
    const auto straight = [&](int what) { return what > 0 && path.pieces[size_t((what - 1) / 2)].kind == CurveKind::Line; };
    const double half = width / 2, cell = width / 8, reach = half + 1.5 * cell;
    struct Node { double d; size_t part; };
    std::unordered_map<std::uint64_t, Node> grid;
    const auto key = [](int x, int y) { return (std::uint64_t(std::uint32_t(x)) << 32) | std::uint32_t(y); };
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        const Dot a = p[i], b = p[i + 1];
        const int x0 = int(std::ceil((std::min(a.x, b.x) - reach) / cell)), x1 = int(std::floor((std::max(a.x, b.x) + reach) / cell));
        const int y0 = int(std::ceil((std::min(a.y, b.y) - reach) / cell)), y1 = int(std::floor((std::max(a.y, b.y) + reach) / cell));
        const Dot w = b - a;
        for (int x = x0; x <= x1; ++x) {
            int from = y0, to = y1;
            if (std::abs(w.x) > cell) { // a long slanting line: only the nodes beside it
                const double slope = w.y / w.x, y = a.y + (x * cell - a.x) * slope, more = reach * std::sqrt(1 + slope * slope);
                from = std::max(from, int(std::floor((y - more) / cell)));
                to = std::min(to, int(std::ceil((y + more) / cell)));
            }
            for (int y = from; y <= to; ++y) {
                const double d = offLine({x * cell, y * cell}, a, b);
                if (d > reach) continue;
                const auto [at, fresh] = grid.insert({key(x, y), {d, i}});
                if (!fresh && d < at->second.d) at->second = {d, i};
            }
        }
    }
    const auto node = [&](int x, int y) -> const Node* { const auto f = grid.find(key(x, y)); return f == grid.end() ? nullptr : &f->second; };
    // Where the outline crosses the lines of the grid: to the right (0) or upwards (1) of a node
    struct Cross { Dot at; int what; int next[2] = {-1, -1}; };
    std::vector<Cross> crossings;
    std::unordered_map<std::uint64_t, int> known[2];
    const auto crossing = [&](int x, int y, int up) {
        const auto [at, fresh] = known[up].insert({key(x, y), int(crossings.size())});
        if (!fresh) return at->second;
        const Node *u = node(x, y), *v = up ? node(x, y + 1) : node(x + 1, y);
        const double du = u ? u->d - half : cell, dv = v ? v->d - half : cell, t = std::clamp(du / (du - dv), 0., 1.);
        Dot q = Dot{x * cell, y * cell} + (up ? Dot{0, cell} : Dot{cell, 0}) * t;
        double nearest = 1e300;
        int what = 0;
        for (const Node* k : {u, v}) if (k) {
            const Dot a = p[k->part], w = p[k->part + 1] - a;
            const double l = dot(w, w), s = l > 0 ? std::clamp(dot(q - a, w) / l, 0., 1.) : 0;
            if (const Dot f = a + w * s; size(f - q) < nearest) { nearest = size(f - q); what = follow(k->part, s, q); }
        }
        crossings.push_back({onto(what, q), what, {-1, -1}});
        return at->second;
    };
    const auto connect = [&](int a, int b) { for (const auto& [i, j] : {std::pair{a, b}, std::pair{b, a}}) { auto& c = crossings[size_t(i)]; (c.next[0] < 0 ? c.next[0] : c.next[1]) = j; } };
    std::unordered_set<std::uint64_t> done;
    std::vector<std::pair<int, int>> inside;
    for (const auto& [k, n] : grid) if (n.d < half) inside.push_back({int(std::uint32_t(k >> 32)), int(std::uint32_t(k))});
    std::sort(inside.begin(), inside.end()); // the same stroke always gives the same curves
    for (const auto& [ix, iy] : inside) for (int cx = ix - 1; cx <= ix; ++cx) for (int cy = iy - 1; cy <= iy; ++cy) {
        if (!done.insert(key(cx, cy)).second) continue;
        const auto in = [&](int x, int y) { const Node* q = node(x, y); return q && q->d < half; };
        const bool c[4] = {in(cx, cy), in(cx + 1, cy), in(cx + 1, cy + 1), in(cx, cy + 1)};
        int cut[4], cuts = 0;
        if (c[0] != c[1]) cut[cuts++] = crossing(cx, cy, 0);
        if (c[1] != c[2]) cut[cuts++] = crossing(cx + 1, cy, 1);
        if (c[2] != c[3]) cut[cuts++] = crossing(cx, cy + 1, 0);
        if (c[3] != c[0]) cut[cuts++] = crossing(cx, cy, 1);
        if (cuts == 2) connect(cut[0], cut[1]);
        if (cuts == 4) { if (c[0]) { connect(cut[0], cut[3]); connect(cut[1], cut[2]); } else { connect(cut[0], cut[1]); connect(cut[2], cut[3]); } }
    }
    std::vector<FreePath> out;
    std::vector<char> used(crossings.size());
    for (size_t start = 0; start < crossings.size(); ++start) {
        if (used[start]) continue;
        std::vector<Dot> loop;
        struct Run { int what; std::vector<Dot> p; };
        std::vector<Run> runs;
        for (int at = int(start); at >= 0 && !used[size_t(at)];) {
            used[size_t(at)] = 1;
            const auto& c = crossings[size_t(at)];
            loop.push_back(c.at);
            if (runs.empty() || runs.back().what != c.what) runs.push_back({c.what, {}});
            runs.back().p.push_back(c.at);
            at = c.next[0] >= 0 && !used[size_t(c.next[0])] ? c.next[0] : c.next[1] >= 0 && !used[size_t(c.next[1])] ? c.next[1] : -1;
        }
        if (loop.size() < 4) continue;
        loop.push_back(loop[0]);
        double area = 0;
        for (size_t i = 1; i < loop.size(); ++i) area += cross(loop[i - 1] - loop[0], loop[i] - loop[0]) / 2;
        if (std::abs(area) < 0.03 * width * width) continue; // a hole that nobody meant
        if (runs.size() > 1 && runs.front().what == runs.back().what) { runs.front().p.insert(runs.front().p.begin(), runs.back().p.begin(), runs.back().p.end()); runs.pop_back(); }
        // Neighbours along the stroke, and a piece and the round at its end, touch exactly beside the joint.
        const auto beside = [&](int one, int two, Dot near, Dot& found) {
            double best = width / 2;
            const auto look = [&](Dot at, Dot way, bool left) {
                const Dot q = at + normal(way) * (left ? half : -half);
                if (const double d = size(q - near); d < best) { best = d; found = q; }
            };
            for (const auto& [a, b] : {std::pair{one, two}, std::pair{two, one}}) {
                if (a < 0) continue;
                const int i = (a - 1) / 2, next = i + 1 == count && path.closed ? 0 : i + 1;
                const auto& k = path.pieces[size_t(i)];
                if (b > 0) { if ((b - 1) / 2 == next && a % 2 == b % 2 && joined[size_t(i)]) look(k.b, leaving(k), a % 2); continue; }
                if (-1 - b == next) look(k.b, leaving(k), a % 2);
                if (-1 - b == i) look(k.a, leaving({k.kind, k.b, k.a, k.c, k.r, !k.left}) * -1, a % 2);
            }
            return best < width / 2;
        };
        // Where others meet is found by going to and fro between them.
        const auto meet = [&](const Run& a, const Run& b) {
            Dot q = (a.p.back() + b.p.front()) * 0.5;
            if (Dot exact; beside(a.what, b.what, q, exact)) return exact;
            for (int i = 0; i < 40; ++i) q = onto(b.what, onto(a.what, q));
            return size(q - a.p.back()) < width ? q : (a.p.back() + b.p.front()) * 0.5;
        };
        for (size_t i = 0; i < runs.size() && runs.size() > 2;) // a trace of something, which is no part of the outline
            if (runs[i].p.size() == 1 && size(meet(runs[(i + runs.size() - 1) % runs.size()], runs[i]) - meet(runs[i], runs[(i + 1) % runs.size()])) < 0.02 * width) runs.erase(runs.begin() + std::ptrdiff_t(i)); else ++i;
        FreePath round;
        round.closed = true;
        if (runs.size() == 1) {
            const Dot a = runs[0].p[0], b = runs[0].p[runs[0].p.size() / 3], c = runs[0].p[runs[0].p.size() * 2 / 3];
            const double d = 2 * cross(b - a, c - a);
            if (std::abs(d) < 1e-12) continue;
            const Dot u = b - a, v = c - a, m = a + Dot{v.y * dot(u, u) - u.y * dot(v, v), u.x * dot(v, v) - v.x * dot(u, u)} * (1 / d);
            round = roundDot(m, 2 * size(a - m));
        } else for (size_t i = 0; i < runs.size(); ++i) {
            const Run& now = runs[i];
            const Dot a = meet(runs[(i + runs.size() - 1) % runs.size()], now), b = meet(now, runs[(i + 1) % runs.size()]);
            if (size(b - a) < 1e-7) continue;
            const Dot through = onto(now.what, now.p[now.p.size() / 2]), u = through - a, v = b - a;
            const double d = 2 * cross(u, v);
            if (straight(now.what) || std::abs(d) < 1e-9 * dot(v, v)) { round.pieces.push_back(line(a, b)); continue; }
            Dot c = a + Dot{v.y * dot(u, u) - u.y * dot(v, v), u.x * dot(v, v) - v.x * dot(u, u)} * (1 / d);
            const Dot own = now.what > 0 ? path.pieces[size_t((now.what - 1) / 2)].c : -1 - now.what < count ? path.pieces[size_t(-1 - now.what)].a : path.pieces.back().b;
            if (std::abs(size(a - own) - size(b - own)) < 1e-7 && std::abs(size(a - own) - size(through - own)) < 1e-7) c = own;
            round.pieces.push_back({CurveKind::Arc, a, b, c, size(a - c), d > 0});
        }
        for (size_t i = 0; i < round.pieces.size() && round.pieces.size() > 1; ++i) round.pieces[i].b = round.pieces[(i + 1) % round.pieces.size()].a;
        if (!round.pieces.empty()) out.push_back(std::move(round));
    }
    return out;
}

std::vector<int> addPath(Sketch& s, const FreePath& path, int first, int last) {
    std::vector<int> ids;
    if (path.pieces.empty()) return ids;
    if (const auto& q = path.pieces[0]; q.kind == CurveKind::Circle) return {s.addCircle(s.addPoint(q.c), q.r)};
    const int start = first ? first : s.addPoint(path.pieces[0].a);
    int from = start;
    for (size_t i = 0; i < path.pieces.size(); ++i) {
        const auto& q = path.pieces[i];
        const bool end = i + 1 == path.pieces.size();
        const int to = end && path.closed ? start : end && last ? last : s.addPoint(q.b);
        if (q.kind == CurveKind::Line) ids.push_back(s.addLine(from, to));
        else { const int c = s.addPoint(q.c); ids.push_back(q.left ? s.addArc(c, from, to) : s.addArc(c, to, from)); }
        from = to;
    }
    return ids;
}

} // namespace tabcad
