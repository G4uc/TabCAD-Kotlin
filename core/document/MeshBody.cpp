#include "MeshFiles.h"
#include "core/model/Body.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRep_Builder.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <unordered_map>

// Triangles become a body. Neighbours in one plane are one face, and strips of narrow flat faces around an
// axis, which is what a program makes of a round hole, become a cylinder or a cone again. Faces share their
// edges from the start, which is many times faster than sewing thousands of triangles.
namespace tabcad {
namespace {
using V = gp_XYZ;
using Tri = std::array<std::uint32_t, 3>;
constexpr int kMostFaces = 4000;
constexpr size_t kMostFlats = 40000; // before round faces are found
constexpr double kPi = 3.14159265358979323846;
constexpr double kStep = 36.5 * kPi / 180; // a circle has at least ten sides; an octagon stays one

V unit(const V& v) { const double l = v.Modulus(); return l > 1e-300 ? v / l : V(0, 0, 0); }
V across(const V& n) { return unit(std::abs(n.X()) < 0.7 ? n ^ V(1, 0, 0) : n ^ V(0, 1, 0)); }

struct Side { std::uint32_t from, to; int beyond; };         // of a flat face, between two corners
struct Flat { V n; double d = 0; std::vector<Side> sides; }; // sides only when there are four and no hole
struct Round {                                               // a cylinder or a cone
    std::vector<int> flats;
    bool closed = false, hole = false, good = true;
    V z, o;              // axis
    V x;                 // where it starts
    double h[2]{}, r[2]{}; // height and radius of both ends
    int tip = -1;          // the end that is only a point
    std::vector<std::uint32_t> ends[2]; // corners of the mesh
    double radius(double at) const { return h[1] == h[0] ? r[0] : r[0] + (r[1] - r[0]) * (at - h[0]) / (h[1] - h[0]); }
    double off(const V& p) const { const V d = p - o; const double at = d * z; return std::abs((d - z * at).Modulus() - radius(at)) * (h[1] - h[0]) / std::hypot(h[1] - h[0], r[1] - r[0]); }
};
struct Chain { TopoDS_Edge edge; bool ring = false; double tolerance = 1e-7; std::uint32_t from = 0, to = 0; V ends[2]; int sides[2]{}; std::vector<std::uint32_t> points; double top = 0; };

class Builder {
public:
    explicit Builder(const Triangles& m) : T(m.corners) {
        P.reserve(m.points.size());
        for (const auto& p : m.points) P.emplace_back(p[0], p[1], p[2]);
        V lo = P[0], hi = P[0];
        for (const V& p : P) for (int c = 1; c <= 3; ++c) { lo.SetCoord(c, std::min(lo.Coord(c), p.Coord(c))); hi.SetCoord(c, std::max(hi.Coord(c), p.Coord(c))); }
        least = std::max(1e-4, 4e-6 * (hi - lo).Modulus());
    }
    TopoDS_Shape run(std::string& why) {
        if (!pair(why)) return {};
        for (const double rough : {1., 5., 20., 1.}) { // some files have few digits, which makes a slanted plane uneven
            eps = least * rough;
            close = std::max(1e-3, 2 * eps);
            if (!flatten()) { why = "It has more than " + std::to_string(kMostFlats) + " faces, a body that can be edited has at most " + std::to_string(kMostFaces) + "."; return {}; }
            if (T.size() > 100000 || even()) break;
        }
        findRounds();
        if (faces() > kMostFaces) { why = "It has " + std::to_string(faces()) + " faces, a body that can be edited has at most " + std::to_string(kMostFaces) + "."; return {}; }
        TopoDS_Shape s = build();
        if (s.IsNull() && !rounds.empty()) { // without round faces, just as it is in the file
            rounds.clear();
            if (faces() <= kMostFaces) s = build();
        }
        if (s.IsNull()) why = "Its triangles do not make a proper body (" + fault + ").";
        return s;
    }

private:
    std::vector<Tri> T;
    std::vector<V> P;
    std::vector<std::uint32_t> twin; // side k of triangle t is t * 3 + k, from corner k to the next one
    std::vector<int> region;         // the flat face of a triangle
    std::vector<Flat> flats;
    std::vector<V> centres;          // some point of each flat face
    std::vector<Round> rounds;
    std::vector<int> part;           // of a triangle: a flat face, or flats.size() + a round one
    std::vector<std::array<int, 3>> around; // up to three parts that meet in a point
    double least = 0, eps = 0, close = 0;
    mutable std::string fault; // where build() gave up, for reports of problems

    static std::uint32_t after(std::uint32_t h) { return h % 3 == 2 ? h - 2 : h + 1; }
    std::uint32_t from(std::uint32_t h) const { return T[h / 3][h % 3]; }
    std::uint32_t to(std::uint32_t h) const { return from(after(h)); }
    V area(const Tri& t) const { return (P[t[1]] - P[t[0]]) ^ (P[t[2]] - P[t[0]]); }
    double volume(const Tri& t) const { return P[t[0]] * (P[t[1]] ^ P[t[2]]) / 6; }

    // Every side needs one neighbour that runs the other way
    bool pair(std::string& why) {
        for (int turned = 0;; ++turned) {
            std::vector<std::pair<std::uint64_t, std::uint32_t>> all;
            all.reserve(T.size() * 3);
            for (std::uint32_t h = 0; h < T.size() * 3; ++h) { const std::uint64_t a = from(h), b = to(h); all.emplace_back(std::min(a, b) << 32 | std::max(a, b), h); }
            std::sort(all.begin(), all.end());
            twin.assign(T.size() * 3, 0);
            size_t open = 0, many = 0, wrong = 0;
            for (size_t i = 0, j; i < all.size(); i = j) {
                for (j = i; j < all.size() && all[j].first == all[i].first; ++j) {}
                if (j - i == 1) ++open;
                else if (j - i > 2) ++many;
                else { const auto a = all[i].second, b = all[i + 1].second; twin[a] = b; twin[b] = a; wrong += from(a) == from(b); }
            }
            if (open) { why = "It is not closed: " + std::to_string(open) + (open == 1 ? " edge has" : " edges have") + " nothing on one side."; return false; }
            if (many) { why = "Some of its edges belong to more than two triangles."; return false; }
            if (!wrong) break;
            if (turned) { why = "Its triangles do not agree on what is inside."; return false; }
            std::vector<char> seen(T.size()), flip(T.size());
            std::vector<std::uint32_t> todo;
            for (std::uint32_t s = 0; s < T.size(); ++s) {
                if (seen[s]) continue;
                seen[s] = 1;
                todo.push_back(s);
                while (!todo.empty()) {
                    const auto t = todo.back();
                    todo.pop_back();
                    for (std::uint32_t k = 0; k < 3; ++k) {
                        const auto h = t * 3 + k, g = twin[h], u = g / 3;
                        if (seen[u]) continue;
                        seen[u] = 1;
                        flip[u] = char(flip[t] ^ (from(h) == from(g)));
                        todo.push_back(u);
                    }
                }
            }
            for (size_t t = 0; t < T.size(); ++t) if (flip[t]) std::swap(T[t][1], T[t][2]);
        }
        double v = 0;
        for (const Tri& t : T) v += volume(t);
        if (v < 0) { for (Tri& t : T) std::swap(t[1], t[2]); for (auto& h : twin) h = swapped(h); std::vector<std::uint32_t> n(twin.size()); for (std::uint32_t h = 0; h < n.size(); ++h) n[swapped(h)] = twin[h]; twin = std::move(n); v = -v; }
        if (v < 1e-9) { why = "It encloses nothing."; return false; }
        return true;
    }
    // Where a side goes when corners 1 and 2 of its triangle change places: 0-1 becomes 2-0, 1-2 stays, 2-0 becomes 0-1
    static std::uint32_t swapped(std::uint32_t h) { return h % 3 == 0 ? h + 2 : h % 3 == 2 ? h - 2 : h; }

    // No faces that meet at a quarter of a degree? Nobody makes such a model on purpose.
    bool even() const {
        for (std::uint32_t h = 0; h < twin.size(); ++h) if (region[h / 3] != region[twin[h] / 3] && flats[size_t(region[h / 3])].n * flats[size_t(region[twin[h] / 3])].n > 1 - 1e-5) return false;
        return true;
    }
    // Neighbours in one plane, from the largest triangle on
    bool flatten() {
        flats.clear();
        std::vector<double> size(T.size());
        std::vector<std::uint32_t> order(T.size());
        for (size_t t = 0; t < T.size(); ++t) size[t] = area(T[t]).Modulus();
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](auto a, auto b) { return size[a] != size[b] ? size[a] > size[b] : a < b; });
        region.assign(T.size(), -1);
        std::vector<std::uint32_t> all, edge, next;
        for (const auto seed : order) {
            if (region[seed] >= 0) continue;
            const int id = int(flats.size());
            V n = unit(area(T[seed])), sum(0, 0, 0);
            double d = n * P[T[seed][0]];
            all.assign(1, seed);
            edge = all;
            region[seed] = id;
            const auto fits = [&](std::uint32_t t) {
                for (const auto c : T[t]) if (std::abs(n * P[c] - d) > eps) return false;
                const V a = area(T[t]);
                double longest = 0;
                for (int k = 0; k < 3; ++k) longest = std::max(longest, (P[T[t][size_t(k)]] - P[T[t][size_t((k + 1) % 3)]]).Modulus());
                return size[t] < 20 * eps * longest || a * n > 0.999 * size[t]; // the direction of a sliver says nothing
            };
            for (int round = 0; round < 6; ++round) {
                const size_t before = all.size();
                while (!edge.empty()) {
                    next.clear();
                    for (const auto t : edge) for (std::uint32_t k = 0; k < 3; ++k) { const auto u = twin[t * 3 + k] / 3; if (region[u] < 0 && fits(u)) { region[u] = id; all.push_back(u); next.push_back(u); } }
                    edge.swap(next);
                }
                if (round && all.size() == before) break;
                // The plane through all of them is more exact, so perhaps more of them fit.
                sum = V(0, 0, 0);
                for (const auto t : all) sum += area(T[t]);
                const V m = unit(sum);
                double lo = 1e300, hi = -1e300;
                for (const auto t : all) for (const auto c : T[t]) { const double h = m * P[c]; lo = std::min(lo, h); hi = std::max(hi, h); }
                if (hi - lo > 2 * eps) break;
                n = m;
                d = (lo + hi) / 2;
                edge = all;
            }
            for (int c = 1; c <= 3; ++c) if (std::abs(std::abs(n.Coord(c)) - 1) < 1e-9) { V e(0, 0, 0); e.SetCoord(c, n.Coord(c) > 0 ? 1 : -1); double lo = 1e300, hi = -1e300; for (const auto t : all) for (const auto k : T[t]) { const double h = e * P[k]; lo = std::min(lo, h); hi = std::max(hi, h); } if (hi - lo <= 2 * eps) { n = e; d = (lo + hi) / 2; } }
            flats.push_back({n, d, {}});
            if (flats.size() > kMostFlats) return false;
        }
        part = region;
        centres.assign(flats.size(), V(0, 0, 0));
        for (size_t t = 0; t < T.size(); ++t) centres[size_t(region[t])] = (P[T[t][0]] + P[T[t][1]] + P[T[t][2]]) / 3;
        meet();
        return true;
    }
    void meet() {
        around.assign(P.size(), {-1, -1, -1});
        for (size_t t = 0; t < T.size(); ++t) for (const auto c : T[t]) for (int& a : around[c]) { if (a == part[t]) break; if (a < 0) { a = part[t]; break; } }
    }
    bool corner(std::uint32_t p) const { return around[p][2] >= 0; }
    std::uint32_t along(std::uint32_t h) const { // the next side of the border of a part
        const int id = part[h / 3];
        for (h = after(h); part[twin[h] / 3] == id; h = after(twin[h])) {}
        return h;
    }
    std::vector<std::vector<std::uint32_t>> borders(const std::vector<std::vector<std::uint32_t>>& sides, int id) const {
        std::vector<std::vector<std::uint32_t>> loops;
        std::unordered_map<std::uint32_t, char> seen;
        for (const auto s : sides[size_t(id)]) {
            if (seen.count(s)) continue;
            loops.emplace_back();
            for (auto h = s; !seen.count(h); h = along(h)) { seen[h] = 1; loops.back().push_back(h); }
        }
        return loops;
    }
    std::vector<std::vector<std::uint32_t>> borderSides(size_t parts) const {
        std::vector<std::vector<std::uint32_t>> sides(parts);
        for (std::uint32_t h = 0; h < twin.size(); ++h) if (part[h / 3] != part[twin[h] / 3]) sides[size_t(part[h / 3])].push_back(h);
        return sides;
    }
    size_t faces() const { size_t n = flats.size(); for (const auto& r : rounds) n -= r.flats.size() - 1; return n; }

    // ---- round faces -------------------------------------------------------------------------

    struct Ruling { std::uint32_t low, high; };
    // The circle around `z` through points that lie at any height; false when they do not
    bool circle(const std::vector<std::uint32_t>& points, const V& z, V& centre, double& r) const {
        const V x = across(z), y = z ^ x, o = P[points[0]];
        double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0, sxz = 0, syz = 0, sz = 0;
        const double n = double(points.size());
        for (const auto p : points) { const double a = (P[p] - o) * x, b = (P[p] - o) * y, c = a * a + b * b; sx += a; sy += b; sxx += a * a; syy += b * b; sxy += a * b; sxz += a * c; syz += b * c; sz += c; }
        const double a11 = sxx - sx * sx / n, a12 = sxy - sx * sy / n, a22 = syy - sy * sy / n, b1 = (sxz - sx * sz / n) / 2, b2 = (syz - sy * sz / n) / 2, det = a11 * a22 - a12 * a12;
        if (std::abs(det) < 1e-12 * std::max(a11 * a11, a22 * a22)) return false;
        const double cx = (b1 * a22 - b2 * a12) / det, cy = (b2 * a11 - b1 * a12) / det;
        r = std::sqrt(std::max(0., (sz - 2 * cx * sx - 2 * cy * sy) / n + cx * cx + cy * cy));
        centre = o + x * cx + y * cy;
        for (const auto p : points) if (std::abs(std::hypot((P[p] - o) * x - cx, (P[p] - o) * y - cy) - r) > close) return false;
        return r > 0.01 && r < 1e5;
    }
    void findRounds() {
        const auto sides = borderSides(flats.size());
        for (size_t f = 0; f < flats.size(); ++f) { // with four corners?
            if (sides[f].size() > 4000) continue;
            const auto loops = borders(sides, int(f));
            if (loops.size() != 1) continue;
            const auto& l = loops[0];
            std::vector<size_t> at;
            for (size_t i = 0; i < l.size() && at.size() < 5; ++i) if (corner(from(l[i]))) at.push_back(i);
            if (at.size() != 4) continue;
            for (size_t k = 0; k < 4; ++k) flats[f].sides.push_back({from(l[at[k]]), from(l[at[(k + 1) % 4]]), region[twin[l[at[k]]] / 3]});
        }
        std::vector<char> used(flats.size());
        atCircles(sides, used);
        for (const bool rings : {true, false}) for (size_t f = 0; f < flats.size(); ++f) for (int way = 0; way < 2 && !used[f] && !flats[f].sides.empty(); ++way) {
            std::vector<int> row{int(f)};
            std::vector<Ruling> lines{{flats[f].sides[size_t(way)].from, flats[f].sides[size_t(way)].to}, {flats[f].sides[size_t(way) + 2].to, flats[f].sides[size_t(way) + 2].from}};
            const bool closed = walk(row, lines, used);
            if (closed && ring(row, lines)) { for (const int i : row) used[size_t(i)] = 1; continue; }
            if (rings) continue;
            if (closed) { // begins after the widest one, which is probably not round
                lines.pop_back();
                size_t widest = 0;
                double most = 0;
                for (size_t i = 0; i < row.size(); ++i) { const double w = (P[lines[(i + 1) % row.size()].low] - P[lines[i].low]).Modulus(); if (w > most) { most = w; widest = i; } }
                std::rotate(row.begin(), row.begin() + long(widest + 1) % long(row.size()), row.end());
                std::rotate(lines.begin(), lines.begin() + long(widest + 1) % long(lines.size()), lines.end());
                lines.push_back(lines[0]);
            } else { // the other way too
                std::vector<int> back{int(f)};
                std::vector<Ruling> others{lines[1], lines[0]};
                walk(back, others, used);
                std::reverse(back.begin(), back.end());
                std::reverse(others.begin(), others.end());
                back.insert(back.end(), row.begin() + 1, row.end());
                others.insert(others.end(), lines.begin() + 2, lines.end());
                row = std::move(back);
                lines = std::move(others);
            }
            arcs(row, lines, used);
        }
        settle();
    }
    // Around every circle that is the border of a flat face, whatever its triangles are like. The other end of
    // what is found there is the next circle.
    void atCircles(const std::vector<std::vector<std::uint32_t>>& sides, std::vector<char>& used) {
        std::vector<std::vector<std::uint32_t>> todo;
        std::vector<V> axes;
        std::vector<int> count(flats.size()), inside(flats.size());
        for (const int f : region) ++count[size_t(f)];
        for (size_t f = 0; f < flats.size(); ++f) if (sides[f].size() >= 10) for (auto& l : borders(sides, int(f))) if (l.size() >= 10) { todo.push_back(std::move(l)); axes.push_back(flats[f].n); }
        std::vector<std::uint32_t> mark(T.size(), 0), all;
        std::uint32_t stamp = 0;
        const auto points = [&](const std::vector<std::uint32_t>& l) { std::vector<std::uint32_t> p; for (const auto h : l) p.push_back(from(h)); return p; };
        const auto dense = [&](const std::vector<std::uint32_t>& p, const V& o, const V& z) { // no polygon with few sides
            for (size_t i = 0; i < p.size(); ++i) { V a = P[p[i]] - o, b = P[p[(i + 1) % p.size()]] - o; a -= z * (a * z); b -= z * (b * z); if (a * b < std::cos(kStep) * a.Modulus() * b.Modulus()) return false; }
            return true;
        };
        for (size_t i = 0; i < todo.size() && i < 20000; ++i) {
            const auto border = todo[i]; // seen from the known side
            if (used[size_t(region[twin[border[0]] / 3])]) continue;
            Round r;
            r.closed = true;
            r.z = canonical(axes[i]);
            const auto rim = points(border);
            V o;
            double radius = 0;
            if (!circle(rim, r.z, o, radius) || !dense(rim, o, r.z)) continue;
            r.o = o - r.z * (o * r.z);
            const auto at = [&](std::uint32_t p, double& h, double& q) { const V d = P[p] - r.o; h = d * r.z; q = (d - r.z * h).Modulus(); };
            double h0 = 0, h1 = 0, r1 = 0;
            for (const auto p : rim) { double h, q; at(p, h, q); h0 += h / double(rim.size()); }
            at(from(after(after(twin[border[0]]))), h1, r1);
            std::vector<std::uint32_t> next, far;
            bool good = false;
            for (int round = 0; round < 3; ++round) {
                if (std::abs(h1 - h0) < 10 * eps) break;
                const double slope = (r1 - radius) / (h1 - h0), across = std::hypot(1, slope);
                const auto fits = [&](std::uint32_t t) {
                    double lo = 1e300, hi = -1e300;
                    for (const auto p : T[t]) { double h, q; at(p, h, q); if (std::abs(q - radius - slope * (h - h0)) > close * across) return false; lo = std::min(lo, h); hi = std::max(hi, h); }
                    return hi - lo > 2 * eps; // not what closes the end
                };
                ++stamp;
                all.clear();
                for (const auto h : border) { const auto t = twin[h] / 3; if (mark[t] != stamp && fits(t)) { mark[t] = stamp; all.push_back(t); } }
                for (size_t k = 0; k < all.size(); ++k) for (std::uint32_t e = 0; e < 3; ++e) { const auto u = twin[all[k] * 3 + e] / 3; if (mark[u] != stamp && !used[size_t(region[u])] && region[u] != region[border[0] / 3] && fits(u)) { mark[u] = stamp; all.push_back(u); } }
                double most = h1, sum = 0;
                int n = 0;
                for (const auto t : all) for (const auto p : T[t]) { double h, q; at(p, h, q); if (std::abs(h - h0) > std::abs(most - h0) + eps) { most = h; } }
                for (const auto t : all) for (const auto p : T[t]) { double h, q; at(p, h, q); if (std::abs(h - most) < eps) { sum += q; ++n; } }
                good = n > 0;
                if (!n || (std::abs(most - h1) < eps && round)) break;
                h1 = most;
                r1 = sum / n;
            }
            if (!good || all.empty()) continue;
            // Whole flat faces only, and one other end
            r.flats.clear();
            for (const auto t : all) if (!inside[size_t(region[t])]++) r.flats.push_back(region[t]);
            for (const int f : r.flats) { good &= inside[size_t(f)] == count[size_t(f)] && !used[size_t(f)]; inside[size_t(f)] = 0; }
            if (!good) continue;
            size_t open = 0;
            for (const auto t : all) for (std::uint32_t e = 0; e < 3; ++e) { const auto h = t * 3 + e; if (mark[twin[h] / 3] == stamp) continue; ++open; double a, q; at(from(h), a, q); if (std::abs(a - h0) > 5 * eps) far.push_back(h); }
            if (open != border.size() + far.size()) continue;
            const double top = h1;
            r.ends[0] = rim;
            if (far.empty()) {
                std::uint32_t tip = 0;
                double least = 1e300;
                for (const auto t : all) for (const auto p : T[t]) { double h, q; at(p, h, q); if (q < least) { least = q; tip = p; } }
                if (least > close) continue;
                r.ends[1] = {tip};
                r.tip = 1;
            } else {
                next.clear();
                auto h = far[0];
                do { next.push_back(h); for (h = after(h); mark[twin[h] / 3] == stamp; h = after(twin[h])) {} } while (h != far[0] && next.size() <= far.size());
                if (next.size() != far.size() || next.size() < 10) continue;
                r.ends[1] = points(next);
                for (const auto p : r.ends[1]) { double a, q; at(p, a, q); good &= std::abs(a - top) < close; }
                if (!good || !dense(r.ends[1], r.o, r.z)) continue;
            }
            if (!measure(r)) continue;
            for (const int f : r.flats) used[size_t(f)] = 1;
            rounds.push_back(r);
            if (!far.empty()) { todo.push_back(next); axes.push_back(r.z); }
        }
    }
    // From one flat face to the next one over opposite sides; true when it comes back to the first one
    bool walk(std::vector<int>& row, std::vector<Ruling>& lines, const std::vector<char>& used) const {
        for (;;) {
            const Flat& now = flats[size_t(row.back())];
            const Ruling r = lines.back();
            int next = -1;
            for (const Side& s : now.sides) if ((s.from == r.low && s.to == r.high) || (s.from == r.high && s.to == r.low)) next = s.beyond;
            if (next < 0 || (next != row[0] && used[size_t(next)]) || now.n * flats[size_t(next)].n < std::cos(kStep)) return false;
            if (next == row[0]) return row.size() > 3 && ((lines[0].low == r.low && lines[0].high == r.high));
            const auto& s = flats[size_t(next)].sides;
            if (s.empty() || row.size() > 5000) return false;
            bool found = false;
            for (size_t k = 0; k < 4 && !found; ++k) {
                const Side &a = s[k], &b = s[(k + 2) % 4];
                if (a.from == r.low && a.to == r.high) { lines.push_back({b.to, b.from}); found = true; }
                else if (a.from == r.high && a.to == r.low) { lines.push_back({b.from, b.to}); found = true; }
            }
            if (!found) return false;
            row.push_back(next);
        }
    }
    bool ring(const std::vector<int>& row, const std::vector<Ruling>& lines) {
        if (row.size() < 10) return false;
        Round r;
        r.closed = true;
        r.flats = row;
        for (size_t i = 0; i < row.size(); ++i) { r.ends[0].push_back(lines[i].low); r.ends[1].push_back(lines[i].high); }
        V up(0, 0, 0); // of the plane of the lower ring, and of the upper one when that is larger
        for (const auto& e : r.ends) { V a(0, 0, 0); for (size_t i = 0; i < e.size(); ++i) a += (P[e[i]] - P[e[0]]) ^ (P[e[(i + 1) % e.size()]] - P[e[0]]); if (a.Modulus() > up.Modulus()) up = a; }
        r.z = canonical(unit(up));
        return add(r);
    }
    void arcs(const std::vector<int>& row, const std::vector<Ruling>& lines, std::vector<char>& used) {
        const auto direction = [&](size_t i) { return unit(P[lines[i].high] - P[lines[i].low]); };
        for (size_t i = 0; i + 3 < lines.size();) {
            const V z = direction(i);
            std::vector<std::uint32_t> points;
            V o;
            double radius = 0;
            size_t j = i;
            for (; j < lines.size(); ++j) {
                if ((direction(j) ^ z).Modulus() * (P[lines[j].high] - P[lines[j].low]).Modulus() > close) break;
                points.push_back(lines[j].low);
                if (points.size() > 2 && !circle(points, z, o, radius)) break;
            }
            if (j >= i + 4) { // four lines on one circle are no accident
                Round r;
                r.flats.assign(row.begin() + long(i), row.begin() + long(j) - 1);
                V sum(0, 0, 0);
                for (size_t k = i; k < j; ++k) { r.ends[0].push_back(lines[k].low); r.ends[1].push_back(lines[k].high); sum += P[lines[k].high] - P[lines[k].low]; }
                r.z = canonical(unit(sum));
                if (add(r)) { for (const int f : r.flats) used[size_t(f)] = 1; i = j - 1; continue; }
            }
            ++i;
        }
    }
    static V canonical(const V& z) { // both ends of an axis are the same axis
        V r = z;
        for (int c = 1; c <= 3; ++c) if (std::abs(z.Coord(c)) > 1e-6) { if (z.Coord(c) < 0) r = z * -1; break; }
        for (int c = 1; c <= 3; ++c) if (std::abs(r.Coord(c)) > 1 - 1e-8) { r = V(0, 0, 0); r.SetCoord(c, 1); }
        return r;
    }
    bool add(Round& r) {
        double radius;
        V o;
        const auto& wide = r.ends[0];
        if (!circle(wide, r.z, o, radius)) return false;
        r.o = o - r.z * (o * r.z);
        if (!measure(r)) return false;
        rounds.push_back(r);
        return true;
    }
    // Heights and radii of the ends around the axis
    bool measure(Round& r) const {
        const auto whole = [](double v) { const double n = std::round(v * 1e3) / 1e3; return std::abs(n - v) < 1e-4 ? n : v; }; // 4.99998 is 5
        if (r.z * V(1, 1, 1) == 1) for (int c = 1; c <= 3; ++c) if (r.z.Coord(c) == 0) r.o.SetCoord(c, whole(r.o.Coord(c)));
        for (int e = 0; e < 2; ++e) {
            double h = 0, q = 0;
            for (const auto p : r.ends[e]) { const V d = P[p] - r.o; h += d * r.z; q += (d - r.z * (d * r.z)).Modulus(); }
            r.h[e] = h / double(r.ends[e].size());
            r.r[e] = e == r.tip ? 0 : whole(q / double(r.ends[e].size()));
            for (const auto p : r.ends[e]) { const V d = P[p] - r.o; if (std::abs(d * r.z - r.h[e]) > close || std::abs((d - r.z * (d * r.z)).Modulus() - r.r[e]) > close * 1.2) return false; }
        }
        if (r.h[0] > r.h[1]) { std::swap(r.h[0], r.h[1]); std::swap(r.r[0], r.r[1]); std::swap(r.ends[0], r.ends[1]); if (r.tip >= 0) r.tip = 1 - r.tip; }
        if (r.h[1] - r.h[0] < 10 * eps || (r.tip != 0 && r.r[0] < 0.01) || (r.tip != 1 && r.r[1] < 0.01)) return false;
        if (std::abs(r.r[1] - r.r[0]) < close) r.r[0] = r.r[1] = whole((r.r[0] + r.r[1]) / 2);
        else if (!r.closed) return false;
        double out = 0; // the side of a mesh of any kind
        for (const int f : r.flats) { const V a = middle(size_t(f)) - r.o; out += flats[size_t(f)].n * (a - r.z * (a * r.z)); }
        r.hole = out < 0;
        return true;
    }
    V middle(size_t f) const { return centres[f]; }
    void assign() { // the parts with the round faces
        part = region;
        std::vector<int> owner(flats.size(), -1);
        for (size_t i = 0; i < rounds.size(); ++i) for (const int f : rounds[i].flats) owner[size_t(f)] = int(flats.size() + i);
        for (int& p : part) if (owner[size_t(p)] >= 0) p = owner[size_t(p)];
        meet();
    }
    // A round face stays only when what is at its ends is flat or round around the same axis.
    void settle() {
        const int base = int(flats.size());
        for (bool changed = true; changed;) {
            changed = false;
            assign();
            std::vector<std::array<int, 2>> beyond(rounds.size(), {-1, -1});
            for (std::uint32_t h = 0; h < twin.size(); ++h) {
                const int id = part[h / 3] - base, other = part[twin[h] / 3];
                if (id < 0 || other == id + base) continue;
                Round& r = rounds[size_t(id)];
                const V a = P[from(h)], b = P[to(h)];
                if (!r.closed && (unit(b - a) ^ r.z).Modulus() < 0.1) continue; // along the axis anything may follow
                const double at = ((a + b) / 2 - r.o) * r.z;
                int& o = beyond[size_t(id)][std::abs(at - r.h[0]) < std::abs(at - r.h[1]) ? 0 : 1];
                if (o < 0) o = other; else if (o != other) r.good = false;
            }
            for (size_t i = 0; i < rounds.size(); ++i) {
                Round& r = rounds[i];
                for (int e = 0; e < 2 && r.good; ++e) {
                    const int o = beyond[i][size_t(e)];
                    if (e == r.tip) r.good = o < 0;
                    else if (o < 0) r.good = false;
                    else if (o < base) r.good = std::abs(flats[size_t(o)].n * r.z) > 1 - 1e-6;
                    else {
                        const Round& q = rounds[size_t(o - base)];
                        const V d = q.o - r.o;
                        r.good = q.closed == r.closed && q.z * r.z > 1 - 1e-7 && (d - r.z * (d * r.z)).Modulus() < close;
                    }
                }
                changed |= !r.good;
            }
            rounds.erase(std::remove_if(rounds.begin(), rounds.end(), [](const Round& r) { return !r.good; }), rounds.end());
        }
        // Neighbours around one axis get exactly the same one.
        std::unordered_map<std::uint32_t, size_t> first;
        for (size_t i = 0; i < rounds.size(); ++i) for (const auto& e : rounds[i].ends) for (const auto p : e) {
            const auto [at, fresh] = first.try_emplace(p, i);
            if (fresh) continue;
            const Round& q = rounds[at->second];
            const V d = q.o - rounds[i].o;
            if (q.z * rounds[i].z < 1 - 1e-7 || (d - q.z * (d * q.z)).Modulus() > close) continue;
            Round moved = rounds[i];
            moved.o = q.o;
            moved.z = q.z;
            if (measure(moved)) rounds[i] = moved;
        }
        for (Round& r : rounds) if (r.closed) r.x = across(r.z);
    }

    // ---- the body -----------------------------------------------------------------------------

    double distance(int id, const V& p) const { return id < int(flats.size()) ? std::abs(flats[size_t(id)].n * p - flats[size_t(id)].d) : rounds[size_t(id) - flats.size()].off(p); }
    const Round* round(int id) const { return id < int(flats.size()) ? nullptr : &rounds[size_t(id) - flats.size()]; }

    TopoDS_Shape build() {
        try {
            const size_t base = flats.size(), parts = base + rounds.size();
            assign();
            const auto sides = borderSides(parts);
            BRep_Builder B;
            std::vector<Chain> chains;
            std::vector<int> chainOf(twin.size(), -1);
            std::vector<TopoDS_Vertex> vertex(P.size());
            std::vector<double> loose(P.size(), 1e-7);
            const auto vertexAt = [&](std::uint32_t p) { if (vertex[p].IsNull()) B.MakeVertex(vertex[p], gp_Pnt(P[p]), 1e-7); return vertex[p]; };
            std::vector<TopoDS_Face> made(parts);
            std::vector<std::vector<std::pair<int, bool>>> loops; // chains and whether they run along
            for (size_t id = 0; id < parts; ++id) {
                if (sides[id].empty()) continue; // a flat face that became part of a round one
                const Round* const r = round(int(id));
                loops.clear();
                std::vector<double> sizes;
                for (const auto& l : borders(sides, int(id))) {
                    const size_t n = l.size();
                    const auto stops = [&](size_t i) { // does a new edge begin here?
                        const auto p = from(l[i]);
                        const int here = part[twin[l[i]] / 3], before = part[twin[l[(i + n - 1) % n]] / 3];
                        if (corner(p) || here != before) return true;
                        if (r || here >= int(base)) return false;
                        const V a = P[from(l[(i + n - 1) % n])], b = P[to(l[i])], d = unit(b - a), q = P[p] - a;
                        return (q - d * (q * d)).Modulus() > eps;
                    };
                    size_t start = 0;
                    while (start < n && !stops(start)) ++start;
                    const bool ringed = start == n;
                    if (ringed) start = 0;
                    std::vector<std::pair<int, bool>> loop;
                    for (size_t i = 0; i < n;) {
                        const auto h = l[(start + i) % n];
                        size_t e = i + 1;
                        while (e < n && !stops((start + e) % n)) ++e;
                        if (chainOf[h] < 0) {
                            Chain c;
                            c.sides[0] = int(id);
                            c.sides[1] = part[twin[h] / 3];
                            for (size_t k = i; k < e; ++k) { const auto g = l[(start + k) % n]; c.points.push_back(from(g)); chainOf[g] = chainOf[twin[g]] = int(chains.size()); }
                            c.points.push_back(to(l[(start + e - 1) % n]));
                            c.ring = ringed;
                            if (!curve(B, c, vertexAt)) { fault = "edge"; return {}; }
                            chains.push_back(std::move(c));
                            loop.emplace_back(int(chains.size()) - 1, along(chains.back(), h));
                        } else loop.emplace_back(chainOf[h], along(chains[size_t(chainOf[h])], h));
                        i = e;
                    }
                    V a(0, 0, 0);
                    for (const auto h : l) a += (P[from(h)] - P[from(l[0])]) ^ (P[to(h)] - P[from(l[0])]);
                    loops.push_back(std::move(loop));
                    sizes.push_back(a.Modulus());
                }
                TopoDS_Face& face = made[id];
                if (r) { if (!roundFace(B, *r, loops, chains, face)) { fault = "round face"; return {}; } continue; }
                const Flat& f = flats[id];
                B.MakeFace(face, new Geom_Plane(gp_Pln(gp_Pnt(f.n * f.d), gp_Dir(f.n))), 1e-7);
                std::vector<size_t> order(loops.size()); // the border around it comes first
                std::iota(order.begin(), order.end(), size_t(0));
                std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return sizes[a] > sizes[b]; });
                for (const size_t k : order) B.Add(face, wire(B, loops[k], chains));
            }
            for (const Chain& c : chains) {
                B.UpdateEdge(c.edge, c.tolerance);
                if (c.ring) continue;
                for (const int k : {0, 1}) { const auto p = k ? c.to : c.from; loose[p] = std::max({loose[p], c.tolerance, (P[p] - c.ends[k]).Modulus() * 1.01 + 1e-7}); }
            }
            for (size_t p = 0; p < P.size(); ++p) if (!vertex[p].IsNull()) B.UpdateVertex(vertex[p], loose[p]);
            return solids(B, made);
        } catch (const Standard_Failure& e) { fault = e.DynamicType()->Name(); return {}; }
    }
    // The first thing that OpenCASCADE does not like: type of the shape and number of the problem
    static std::string firstFault(const BRepCheck_Analyzer& check, const TopoDS_Shape& all) {
        for (const auto type : {TopAbs_VERTEX, TopAbs_EDGE, TopAbs_WIRE, TopAbs_FACE, TopAbs_SHELL, TopAbs_SOLID}) for (TopExp_Explorer i(all, type); i.More(); i.Next()) {
            const auto result = check.Result(i.Current());
            if (result.IsNull()) continue;
            for (const auto s : result->Status()) if (s != BRepCheck_NoError) return "check " + std::to_string(int(type)) + "." + std::to_string(int(s));
            for (result->InitContextIterator(); result->MoreShapeInContext(); result->NextShapeInContext()) for (const auto s : result->StatusOnShape()) if (s != BRepCheck_NoError) return "check " + std::to_string(int(type)) + "." + std::to_string(int(s)) + " in " + std::to_string(int(result->ContextualShape().ShapeType()));
        }
        return "check";
    }
    // Does the side of the mesh run in the direction of the curve?
    bool along(const Chain& c, std::uint32_t h) const {
        if (c.ring) { const Round& r = *(round(c.sides[0]) ? round(c.sides[0]) : round(c.sides[1])); return ((P[from(h)] - r.o) ^ (P[to(h)] - P[from(h)])) * r.z > 0; }
        if (c.points.size() == 2) return from(h) == c.from;
        const size_t i = size_t(std::find(c.points.begin(), c.points.end(), from(h)) - c.points.begin());
        const bool list = i + 1 < c.points.size() && c.points[i + 1] == to(h);
        return list == (c.points.front() == c.from);
    }
    template <class F> bool curve(BRep_Builder& B, Chain& c, const F& vertexAt) const {
        const Round* r = round(c.sides[0]) ? round(c.sides[0]) : round(c.sides[1]);
        const V a = P[c.points.front()], b = P[c.points.back()];
        const bool straight = !c.ring && (!r || (unit(b - a) ^ r->z).Modulus() < 0.1);
        if (c.ring && !r) { std::printf("ring of %d points between flat %d and %d\n", int(c.points.size()), c.sides[0], c.sides[1]); return false; }
        if (straight) {
            c.from = c.points.front();
            c.to = c.points.back();
            c.ends[0] = a;
            c.ends[1] = b;
            c.top = (b - a).Modulus();
            if (c.top < 1e-7) { std::printf("no length: %d points from %u to %u\n", int(c.points.size()), c.from, c.to); return false; }
            B.MakeEdge(c.edge, new Geom_Line(gp_Pnt(a), gp_Dir(b - a)), 1e-7);
        } else {
            double h = 0;
            for (size_t i = 0; i + 1 < c.points.size(); ++i) h += (P[c.points[i]] - r->o) * r->z / double(c.points.size() - 1);
            const int end = std::abs(h - r->h[0]) < std::abs(h - r->h[1]) ? 0 : 1;
            const V centre = r->o + r->z * r->h[end];
            double turn = 0;
            const auto flat = [&](const V& p) { const V d = p - centre; return d - r->z * (d * r->z); };
            for (size_t i = 0; i + 1 < c.points.size(); ++i) { const V p = flat(P[c.points[i]]), q = flat(P[c.points[i + 1]]); turn += std::atan2((p ^ q) * r->z, p * q); }
            c.from = turn > 0 ? c.points.front() : c.points.back();
            c.to = turn > 0 ? c.points.back() : c.points.front();
            c.top = c.ring ? 2 * kPi : std::abs(turn);
            if (c.top < 1e-6 || c.top > 2 * kPi + 1e-9) { std::printf("turn %.9g with %d points\n", c.top, int(c.points.size())); return false; }
            const V x = c.ring ? r->x : unit(flat(P[c.from]));
            const Handle(Geom_Circle) circle = new Geom_Circle(gp_Ax2(gp_Pnt(centre), gp_Dir(r->z), gp_Dir(x)), r->r[end]);
            c.ends[0] = circle->Value(0).XYZ();
            c.ends[1] = circle->Value(c.top).XYZ();
            B.MakeEdge(c.edge, circle, 1e-7);
        }
        B.Range(c.edge, 0, c.top);
        if (c.ring) { TopoDS_Vertex v; B.MakeVertex(v, gp_Pnt(c.ends[0]), 1e-7); B.Add(c.edge, v.Oriented(TopAbs_FORWARD)); B.Add(c.edge, v.Oriented(TopAbs_REVERSED)); }
        else { B.Add(c.edge, vertexAt(c.from).Oriented(TopAbs_FORWARD)); B.Add(c.edge, vertexAt(c.to).Oriented(TopAbs_REVERSED)); }
        Standard_Real f, l;
        const Handle(Geom_Curve) curve = BRep_Tool::Curve(c.edge, f, l);
        for (const int s : c.sides) for (int k = 0; k <= (straight ? 4 : 16); ++k) c.tolerance = std::max(c.tolerance, distance(s, curve->Value(c.top * k / (straight ? 4 : 16)).XYZ()) * 1.05 + 1e-7);
        if (!(c.tolerance < 4 * close)) {
            std::printf("edge %d points, straight %d ring %d top %.9g tolerance %.9g close %.9g eps %.9g flats %zu rounds %zu sides %d %d f %.9g l %.9g\n", int(c.points.size()), int(straight), int(c.ring), c.top, c.tolerance, close, eps, flats.size(), rounds.size(), c.sides[0], c.sides[1], f, l);
            std::printf("  a %.17g %.17g %.17g b %.17g %.17g %.17g\n", a.X(), a.Y(), a.Z(), b.X(), b.Y(), b.Z());
            for (int k = 0; k <= 4; ++k) { const gp_Pnt q = curve->Value(c.top * k / 4); std::printf("  at %d: %.17g %.17g %.17g, off %.9g and %.9g\n", k, q.X(), q.Y(), q.Z(), distance(c.sides[0], q.XYZ()), distance(c.sides[1], q.XYZ())); }
            for (const int s : c.sides) if (s < int(flats.size())) std::printf("  flat %d: n %.17g %.17g %.17g d %.17g\n", s, flats[size_t(s)].n.X(), flats[size_t(s)].n.Y(), flats[size_t(s)].n.Z(), flats[size_t(s)].d); else { const Round& q = rounds[size_t(s) - flats.size()]; std::printf("  round %d: z %.17g %.17g %.17g o %.17g %.17g %.17g h %.17g %.17g r %.17g %.17g closed %d\n", s, q.z.X(), q.z.Y(), q.z.Z(), q.o.X(), q.o.Y(), q.o.Z(), q.h[0], q.h[1], q.r[0], q.r[1], int(q.closed)); }
        }
        return c.tolerance < 4 * close;
    }
    static TopoDS_Wire wire(BRep_Builder& B, const std::vector<std::pair<int, bool>>& loop, const std::vector<Chain>& chains, bool turned = false) {
        TopoDS_Wire w;
        B.MakeWire(w);
        for (const auto& [c, forward] : loop) B.Add(w, chains[size_t(c)].edge.Oriented(forward != turned ? TopAbs_FORWARD : TopAbs_REVERSED));
        w.Closed(Standard_True);
        return w;
    }
    bool roundFace(BRep_Builder& B, const Round& r, const std::vector<std::vector<std::pair<int, bool>>>& loops, std::vector<Chain>& chains, TopoDS_Face& face) const {
        const bool cone = r.r[0] != r.r[1];
        V x = r.x;
        if (!r.closed) { // starts with the arc
            if (loops.size() != 1 || loops[0].size() != 4) return false;
            x = V(0, 0, 0);
            for (const auto& [c, forward] : loops[0]) if (chains[size_t(c)].points.size() > 2 && chains[size_t(c)].top <= 2 * kPi && !isLine(chains[size_t(c)])) { const V d = P[chains[size_t(c)].from] - r.o; x = unit(d - r.z * (d * r.z)); break; }
            if (x.Modulus() < 0.5) return false;
        } else if (loops.size() != (r.tip >= 0 ? 1u : 2u) || loops[0].size() != 1 || loops.back().size() != 1) return false;
        const int start = r.tip == 0 ? 1 : 0; // a surface does not begin with a tip
        const gp_Ax3 frame(gp_Pnt(r.o + r.z * r.h[start]), gp_Dir(r.z), gp_Dir(x));
        const double slope = std::atan2(r.r[1] - r.r[0], r.h[1] - r.h[0]), length = std::hypot(r.r[1] - r.r[0], r.h[1] - r.h[0]);
        const Handle(Geom_Surface) surface = cone ? Handle(Geom_Surface)(new Geom_ConicalSurface(frame, slope, r.r[start])) : Handle(Geom_Surface)(new Geom_CylindricalSurface(frame, r.r[0]));
        B.MakeFace(face, surface, 1e-7);
        const auto line = [](double u, double v, double du, double dv) { return Handle(Geom2d_Curve)(new Geom2d_Line(gp_Pnt2d(u, v), gp_Dir2d(du, dv))); };
        if (r.closed) {
            const double below = start ? -length : 0;
            TopoDS_Edge ring[2];
            TopoDS_Vertex v[2];
            V at[2];
            for (int e = 0; e < 2; ++e) {
                at[e] = r.o + r.z * r.h[e] + x * r.r[e];
                const auto curve = line(0, below + e * length, 1, 0);
                if (e == r.tip) {
                    const double loose = (P[r.ends[e][0]] - at[e]).Modulus() + 1e-6;
                    B.MakeVertex(v[e], gp_Pnt(at[e]), loose);
                    B.MakeEdge(ring[e]);
                    B.UpdateEdge(ring[e], curve, face, loose);
                    B.Degenerated(ring[e], Standard_True);
                    B.Range(ring[e], 0, 2 * kPi);
                    B.Add(ring[e], v[e].Oriented(TopAbs_FORWARD));
                    B.Add(ring[e], v[e].Oriented(TopAbs_REVERSED));
                    continue;
                }
                const Chain* c = &chains[size_t(loops[0][0].first)];
                if (r.tip < 0 && std::abs((c->ends[0] - r.o) * r.z - r.h[e]) > (r.h[1] - r.h[0]) / 2) c = &chains[size_t(loops[1][0].first)];
                ring[e] = c->edge;
                B.UpdateEdge(ring[e], curve, face, c->tolerance);
                for (TopoDS_Iterator i(ring[e]); i.More(); i.Next()) v[e] = TopoDS::Vertex(i.Value());
                B.UpdateVertex(v[e], std::max(c->tolerance, 2e-6) + (c->ends[0] - at[e]).Modulus());
            }
            TopoDS_Edge seam;
            B.MakeEdge(seam, new Geom_Line(gp_Pnt(at[0]), gp_Dir(at[1] - at[0])), 1e-6);
            B.Range(seam, 0, length);
            B.Add(seam, v[0].Oriented(TopAbs_FORWARD));
            B.Add(seam, v[1].Oriented(TopAbs_REVERSED));
            B.UpdateEdge(seam, line(2 * kPi, below, 0, 1), line(0, below, 0, 1), face, 1e-6);
            B.Continuity(seam, face, face, GeomAbs_CN);
            TopoDS_Wire w;
            B.MakeWire(w);
            B.Add(w, ring[0].Oriented(TopAbs_FORWARD));
            B.Add(w, seam.Oriented(TopAbs_FORWARD));
            B.Add(w, ring[1].Oriented(TopAbs_REVERSED));
            B.Add(w, seam.Oriented(TopAbs_REVERSED));
            w.Closed(Standard_True);
            B.Add(face, w);
        } else {
            for (const auto& [i, forward] : loops[0]) {
                Chain& c = chains[size_t(i)];
                const V d = c.ends[0] - r.o;
                const double v = d * r.z - r.h[0];
                double u = std::atan2(d * (r.z ^ x), d * x);
                if (u < -1e-3) u += 2 * kPi;
                const Handle(Geom2d_Curve) flat = isLine(c) ? line(u, v, 0, (c.ends[1] - c.ends[0]) * r.z > 0 ? 1 : -1) : line(u, v, 1, 0);
                Standard_Real first, last;
                const Handle(Geom_Curve) curve = BRep_Tool::Curve(c.edge, first, last);
                for (int k = 0; k <= 8; ++k) { const gp_Pnt2d q = flat->Value(last * k / 8); c.tolerance = std::max(c.tolerance, surface->Value(q.X(), q.Y()).Distance(curve->Value(last * k / 8)) * 1.1 + 1e-7); }
                if (c.tolerance > 4 * close) return false;
                B.UpdateEdge(c.edge, flat, face, c.tolerance);
            }
            B.Add(face, wire(B, loops[0], chains, r.hole));
        }
        if (r.hole) face.Reverse();
        return true;
    }
    static bool isLine(const Chain& c) { Standard_Real f, l; return BRep_Tool::Curve(c.edge, f, l)->IsKind(STANDARD_TYPE(Geom_Line)); }

    TopoDS_Shape solids(BRep_Builder& B, const std::vector<TopoDS_Face>& made) const {
        // Pieces that hang together
        std::vector<int> piece(made.size());
        std::iota(piece.begin(), piece.end(), 0);
        const auto root = [&](int i) { while (piece[size_t(i)] != i) i = piece[size_t(i)] = piece[size_t(piece[size_t(i)])]; return i; };
        for (std::uint32_t h = 0; h < twin.size(); ++h) piece[size_t(root(part[h / 3]))] = root(part[twin[h] / 3]);
        std::vector<double> size(made.size());
        for (size_t t = 0; t < T.size(); ++t) size[size_t(root(part[t]))] += volume(T[t]);
        std::vector<TopoDS_Shell> shell(made.size());
        std::vector<int> outer, inner;
        for (size_t i = 0; i < made.size(); ++i) {
            if (made[i].IsNull()) continue;
            const int r = root(int(i));
            if (shell[size_t(r)].IsNull()) { B.MakeShell(shell[size_t(r)]); if (std::abs(size[size_t(r)]) > 1e-9) (size[size_t(r)] > 0 ? outer : inner).push_back(r); }
            B.Add(shell[size_t(r)], made[i]);
        }
        fault = "pieces";
        if (outer.empty() || outer.size() > 200 || inner.size() > 200) return {};
        std::vector<TopoDS_Solid> all(outer.size());
        for (size_t i = 0; i < outer.size(); ++i) { shell[size_t(outer[i])].Closed(Standard_True); B.MakeSolid(all[i]); B.Add(all[i], shell[size_t(outer[i])]); }
        for (const int c : inner) { // a hollow belongs to the smallest body around it
            V p(0, 0, 0);
            for (size_t t = 0; t < T.size(); ++t) if (root(part[t]) == c) { p = (P[T[t][0]] + P[T[t][1]] + P[T[t][2]]) / 3; break; }
            size_t best = outer.size();
            for (size_t i = 0; i < outer.size(); ++i) if (outer.size() == 1 || (inside(p, outer[i], root) && (best == outer.size() || size[size_t(outer[i])] < size[size_t(outer[best])]))) best = i;
            if (best == outer.size()) return {};
            shell[size_t(c)].Closed(Standard_True);
            B.Add(all[best], shell[size_t(c)]);
        }
        TopoDS_Shape result = all[0];
        if (all.size() > 1) { TopoDS_Compound k; B.MakeCompound(k); for (const auto& s : all) B.Add(k, s); result = k; }
        if (const BRepCheck_Analyzer check(result); !check.IsValid()) { fault = firstFault(check, result); return {}; }
        double want = 0;
        for (const double v : size) want += v;
        const double got = volumeOf(result);
        fault = "volume";
        return got > 0.9 * want && got < 1.12 * want ? result : TopoDS_Shape();
    }
    template <class R> bool inside(const V& p, int id, const R& root) const {
        const V d = unit(V(0.5377, 0.8339, 0.1231)); // a direction that hits no edge by accident
        int hits = 0;
        for (size_t t = 0; t < T.size(); ++t) {
            if (root(part[t]) != id) continue;
            const V a = P[T[t][0]], e = P[T[t][1]] - a, f = P[T[t][2]] - a, q = d ^ f, s = p - a;
            const double det = e * q;
            if (std::abs(det) < 1e-15) continue;
            const double u = s * q / det, v = d * (s ^ e) / det, w = f * (s ^ e) / det;
            hits += u >= 0 && v >= 0 && u + v <= 1 && w > 0;
        }
        return hits % 2;
    }
};

// Corners that are almost the same become one. Some programs write them with too few digits.
Triangles welded(const Triangles& m, double near) {
    Triangles r;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> cells;
    std::vector<std::uint32_t> to(m.points.size());
    const auto key = [](std::int64_t a, std::int64_t b, std::int64_t c) { return std::uint64_t(a * 73856093) ^ std::uint64_t(b * 19349663) ^ std::uint64_t(c * 83492791); };
    for (size_t i = 0; i < m.points.size(); ++i) {
        const auto& p = m.points[i];
        std::int64_t k[3];
        for (size_t c = 0; c < 3; ++c) k[c] = std::int64_t(std::floor(p[c] / near));
        std::uint32_t found = ~0u;
        for (int a = -1; a <= 1 && found == ~0u; ++a) for (int b = -1; b <= 1 && found == ~0u; ++b) for (int c = -1; c <= 1 && found == ~0u; ++c) {
            const auto cell = cells.find(key(k[0] + a, k[1] + b, k[2] + c));
            if (cell == cells.end()) continue;
            for (const auto q : cell->second) if (std::hypot(r.points[q][0] - p[0], r.points[q][1] - p[1], r.points[q][2] - p[2]) < near) { found = q; break; }
        }
        if (found == ~0u) { found = std::uint32_t(r.points.size()); r.points.push_back(p); cells[key(k[0], k[1], k[2])].push_back(found); }
        to[i] = found;
    }
    for (const auto& t : m.corners) { const Tri u{to[t[0]], to[t[1]], to[t[2]]}; if (u[0] != u[1] && u[1] != u[2] && u[2] != u[0]) r.corners.push_back(u); }
    return r;
}
} // namespace

TopoDS_Shape solidOf(const Triangles& mesh, std::string& why) {
    if (mesh.corners.empty()) { why = "It is empty."; return {}; }
    TopoDS_Shape s = Builder(mesh).run(why);
    if (!s.IsNull() || why.find("faces") != std::string::npos) return s;
    const Triangles again = welded(mesh, 2e-3);
    std::string other;
    if (!again.corners.empty() && again.points.size() != mesh.points.size()) s = Builder(again).run(other);
    if (!s.IsNull()) why.clear();
    return s;
}

} // namespace tabcad
