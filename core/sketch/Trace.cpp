#include "Trace.h"
#include "Freehand.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr size_t kMostCurves = 2900; // an SVG with more is not drawn, see Svg.cpp

struct Field { // the ink of every pixel, with an empty border
    int w, h;
    std::vector<float> v;
    float& at(int x, int y) { return v[size_t(y) * size_t(w) + size_t(x)]; }
};
Field inkOf(const std::uint8_t* rgba, int width, int height, TraceOptions::Shape shape) {
    Field f{width + 2, height + 2, std::vector<float>(size_t(width + 2) * size_t(height + 2))};
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        const std::uint8_t* p = rgba + (size_t(y) * size_t(width) + size_t(x)) * 4;
        const float grey = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2], a = p[3] / 255.f;
        f.at(x + 1, y + 1) = shape == TraceOptions::Solid ? p[3] : shape == TraceOptions::Dark ? (255 - grey) * a : grey * a; // what is transparent has none
    }
    return f;
}
void draw(Field& f, const TraceOptions::Stroke& s) {
    const float ink = s.erase ? 0.f : 255.f;
    const double r = std::clamp(s.radius, 0.5, 1000.);
    for (size_t i = 0; i < s.at.size(); ++i) {
        const Dot a = s.at[i ? i - 1 : 0], b = s.at[i], d = b - a;
        const double l = dot(d, d);
        const int x0 = int(std::clamp(std::min(a.x, b.x) - r, 0., double(f.w))), x1 = int(std::clamp(std::max(a.x, b.x) + r + 1, 0., double(f.w - 2)));
        const int y0 = int(std::clamp(std::min(a.y, b.y) - r, 0., double(f.h))), y1 = int(std::clamp(std::max(a.y, b.y) + r + 1, 0., double(f.h - 2)));
        for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
            const Dot p{x + 0.5, y + 0.5};
            const double t = l > 0 ? std::clamp(dot(p - a, d) / l, 0., 1.) : 0;
            const float cover = float(std::clamp(r + 0.5 - size(p - (a + d * t)), 0., 1.)); // a soft edge
            float& v = f.at(x + 1, y + 1);
            v += (ink - v) * cover;
        }
    }
}
void blur(Field& f, double sigma) {
    const int n = int(std::ceil(sigma * 2.5));
    std::vector<float> k(size_t(n) + 1);
    float all = 0;
    for (int i = 0; i <= n; ++i) { k[size_t(i)] = float(std::exp(-0.5 * i * i / (sigma * sigma))); all += k[size_t(i)] * (i ? 2 : 1); }
    for (float& v : k) v /= all;
    std::vector<float> row(size_t(std::max(f.w, f.h)));
    const auto pass = [&](int count, const auto& at) {
        for (int i = 0; i < count; ++i) row[size_t(i)] = at(i);
        for (int i = 0; i < count; ++i) {
            float v = row[size_t(i)] * k[0];
            for (int j = 1; j <= n; ++j) v += k[size_t(j)] * ((i >= j ? row[size_t(i - j)] : 0) + (i + j < count ? row[size_t(i + j)] : 0));
            at(i) = v;
        }
    };
    for (int y = 0; y < f.h; ++y) pass(f.w, [&](int i) -> float& { return f.at(i, y); });
    // Many columns at once: one after the other would wait for the memory all the time
    std::vector<float> out(f.v.size());
    for (int y = 0; y < f.h; ++y) {
        float* to = &out[size_t(y) * size_t(f.w)];
        for (int j = -n; j <= n; ++j) {
            if (y + j < 0 || y + j >= f.h) continue;
            const float* from = &f.v[size_t(y + j) * size_t(f.w)];
            const float by = k[size_t(std::abs(j))];
            for (int x = 0; x < f.w; ++x) to[x] += from[x] * by;
        }
    }
    f.v.swap(out);
}
// The level that parts the pixels best into two kinds (Otsu)
double bestLevel(const Field& f, int x0, int y0, int x1, int y1) {
    std::vector<double> count(256);
    for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) count[size_t(std::clamp(int(f.v[size_t(y) * size_t(f.w) + size_t(x)]), 0, 255))] += 1;
    double all = 0, sum = 0, below = 0, sumBelow = 0, best = -1;
    int from = 127, to = 127;
    for (int i = 0; i < 256; ++i) { all += count[size_t(i)]; sum += i * count[size_t(i)]; }
    for (int i = 0; i < 255; ++i) {
        below += count[size_t(i)];
        sumBelow += i * count[size_t(i)];
        if (below <= 0 || below >= all) continue;
        const double m = sumBelow / below - (sum - sumBelow) / (all - below), score = below * (all - below) * m * m;
        if (score > best * (1 + 1e-9)) { best = score; from = to = i; } else if (score >= best * (1 - 1e-9)) to = i; // between two colours every level is as good
    }
    return std::clamp((from + to) / 2. + 0.5, 1., 254.);
}
// Closed lines around what has more ink than `level`
std::vector<std::vector<Dot>> ringsOf(const Field& f, float level) {
    const size_t w = size_t(f.w);
    std::vector<int> next(f.v.size() * 2, -1); // for each side between two pixels: the one where the line goes on
    const auto value = [&](size_t i) { return f.v[i]; };
    for (int y = 0; y + 1 < f.h; ++y) for (int x = 0; x + 1 < f.w; ++x) {
        const size_t i = size_t(y) * w + size_t(x), c[4] = {i, i + 1, i + w + 1, i + w};
        const bool in[4] = {value(c[0]) > level, value(c[1]) > level, value(c[2]) > level, value(c[3]) > level};
        const int many = in[0] + in[1] + in[2] + in[3];
        if (many == 0 || many == 4) continue;
        const size_t side[4] = {i * 2, (i + 1) * 2 + 1, (i + w) * 2, i * 2 + 1};
        const bool leaves[4] = {in[0] && !in[1], in[1] && !in[2], in[2] && !in[3], in[3] && !in[0]};
        const bool enters[4] = {!in[0] && in[1], !in[1] && in[2], !in[2] && in[3], !in[3] && in[0]};
        const bool cross = many == 2 && in[0] == in[2];
        const bool middle = cross && value(c[0]) + value(c[1]) + value(c[2]) + value(c[3]) > 4 * level;
        for (int a = 0; a < 4; ++a) if (leaves[a]) {
            int b = (a + 1) % 4;
            if (cross) { if (!middle) b = (a + 3) % 4; }
            else while (!enters[b]) b = (b + 1) % 4;
            next[side[a]] = int(side[b]);
        }
    }
    std::vector<std::vector<Dot>> rings;
    for (size_t start = 0; start < next.size(); ++start) {
        if (next[start] < 0) continue;
        std::vector<Dot> ring;
        for (int s = int(start); s >= 0 && next[size_t(s)] >= 0;) {
            const size_t i = size_t(s) / 2, j = s % 2 ? i + w : i + 1;
            const double a = value(i), b = value(j), t = std::clamp((double(level) - a) / (b - a), 0.001, 0.999);
            ring.push_back(Dot{double(i % w) - 0.5, double(i / w) - 0.5} + (s % 2 ? Dot{0, t} : Dot{t, 0}));
            const int to = next[size_t(s)];
            next[size_t(s)] = -1;
            s = to;
        }
        if (ring.size() > 3) rings.push_back(std::move(ring));
    }
    return rings;
}
double areaOf(const std::vector<Dot>& p) { double a = 0; for (size_t i = 0; i < p.size(); ++i) a += cross(p[i] - p[0], p[(i + 1) % p.size()] - p[0]) / 2; return a; }

// Lines between corners go through the middle of what they stand for, and meet there: a soft corner made them too short
void sharpen(FreePath& path, const std::vector<Dot>& ring, double tolerance) {
    auto& p = path.pieces;
    const size_t n = p.size();
    if (n < 2 || n * ring.size() > 20000000) return;
    std::vector<std::pair<Dot, Dot>> through(n); // a place and a direction; none for what is no line
    for (size_t i = 0; i < n; ++i) {
        const Dot d = p[i].b - p[i].a;
        const double l = size(d);
        if (p[i].kind != CurveKind::Line || l < 6 * tolerance) continue;
        const Dot u = d * (1 / l);
        double count = 0, x = 0, y = 0, xx = 0, xy = 0;
        for (const Dot& q : ring) {
            const double along = dot(q - p[i].a, u), off = cross(u, q - p[i].a);
            if (along < 0.15 * l || along > 0.85 * l || std::abs(off) > 2 * tolerance + 0.5) continue;
            count += 1; x += along; y += off; xx += along * along; xy += along * off;
        }
        const double det = count * xx - x * x;
        if (count < 4 || det < 1e-6) continue;
        const double slope = (count * xy - x * y) / det, at = (y - slope * x) / count;
        const Dot side{-u.y, u.x}, way = u + side * slope;
        through[i] = {p[i].a + side * at, way * (1 / size(way))};
    }
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const auto &[a, u] = through[i];
        const auto &[b, v] = through[j];
        const double turn = cross(u, v);
        if (std::abs(turn) < 0.3) continue;
        const Dot q = a + u * (cross(b - a, v) / turn);
        if (size(q - p[i].b) < 3 * tolerance + 2) p[i].b = p[j].a = q;
    }
}
// Lines that are nearly level or upright, and meet others at both ends, become so
void straighten(FreePath& path, double most) {
    auto& p = path.pieces;
    const size_t n = p.size();
    if (n < 3) return;
    for (size_t i = 0; i < n; ++i) {
        FreePiece &before = p[(i + n - 1) % n], &now = p[i], &after = p[(i + 1) % n];
        if (before.kind != CurveKind::Line || now.kind != CurveKind::Line || after.kind != CurveKind::Line) continue;
        const Dot d = now.b - now.a;
        for (double Dot::*k : {&Dot::x, &Dot::y}) if (std::abs(d.*k) < most && size(d) > 12 * std::abs(d.*k)) { now.a.*k = now.b.*k = (now.a.*k + now.b.*k) / 2; before.b = now.a; after.a = now.b; }
    }
}
std::string number(double v) {
    const long long n = std::llround(v * 1000); // the decimal point must not depend on the language
    char b[40];
    std::snprintf(b, sizeof b, "%s%lld.%03lld", n < 0 ? "-" : "", std::llabs(n) / 1000, std::llabs(n) % 1000);
    return b;
}
} // namespace

bool transparent(const std::uint8_t* rgba, int width, int height) {
    size_t clear = 0;
    const size_t all = size_t(width) * size_t(height);
    for (size_t i = 0; i < all; ++i) clear += rgba[i * 4 + 3] < 32;
    return clear * 50 > all;
}

Traced trace(const std::uint8_t* rgba, int width, int height, const TraceOptions& o) {
    Traced out;
    if (width < 2 || height < 2) return out;
    Field f = inkOf(rgba, width, height, o.shape);
    const auto inside = [](double v, int most) { return int(std::lround(std::clamp(v, 0., double(most)))); };
    const int x0 = inside(o.left, width) + 1, x1 = inside(o.right, width) + 1, y0 = inside(o.top, height) + 1, y1 = inside(o.bottom, height) + 1;
    out.level = o.level >= 0 ? std::clamp(o.level, 1., 254.) : bestLevel(f, x0, y0, x1, y1);
    for (const auto& s : o.strokes) draw(f, s);
    for (int y = 0; y < f.h; ++y) for (int x = 0; x < f.w; ++x) if (x < x0 || x >= x1 || y < y0 || y >= y1) f.at(x, y) = 0;
    const double smooth = std::clamp(o.smooth, 0.3, 20.);
    blur(f, std::clamp(smooth * 0.5, 0.4, 2.));
    auto rings = ringsOf(f, float(out.level));
    std::vector<std::pair<double, size_t>> order; // the largest first
    for (size_t i = 0; i < rings.size(); ++i) if (const double a = std::abs(areaOf(rings[i])); a >= std::max(o.speck, 2.)) order.push_back({-a, i});
    std::sort(order.begin(), order.end());
    for (const auto& [a, i] : order) {
        FreePath path = outlined(rings[i], smooth);
        if (path.pieces.empty()) continue;
        sharpen(path, rings[i], smooth);
        straighten(path, 1.5 * smooth);
        if (out.curves + path.pieces.size() > kMostCurves) { out.full = true; break; }
        out.curves += path.pieces.size();
        out.outlines.push_back(std::move(path));
    }
    return out;
}

std::string Traced::svg() const {
    std::string s;
    const auto dot = [](Dot p) { return number(p.x) + " " + number(p.y); };
    for (const auto& path : outlines) {
        if (path.pieces[0].kind == CurveKind::Circle) { const auto& c = path.pieces[0]; s += "<circle cx=\"" + number(c.c.x) + "\" cy=\"" + number(c.c.y) + "\" r=\"" + number(c.r) + "\"/>\n"; continue; }
        s += "<path d=\"M" + dot(path.pieces[0].a);
        for (const auto& q : path.pieces) {
            if (q.kind == CurveKind::Line) { s += "L" + dot(q.b); continue; }
            const Dot u = q.a - q.c, v = q.b - q.c;
            double turn = std::atan2(cross(u, v), tabcad::dot(u, v)) * (q.left ? 1 : -1);
            if (turn <= 0) turn += 2 * kPi;
            s += "A" + number(q.r) + " " + number(q.r) + " 0 " + (turn > kPi ? "1 " : "0 ") + (q.left ? "1 " : "0 ") + dot(q.b);
        }
        s += "Z\"/>\n";
    }
    return s;
}
} // namespace tabcad
