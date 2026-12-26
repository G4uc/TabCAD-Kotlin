#pragma once
#include "Sketch.h"
#include <cmath>
#include <memory>

namespace tabcad {

// Ellipses and splines, worked out from their points. `t` counts as in along(): degrees from the start on an
// ellipse, and kSpan for each piece between two points of a spline.
class Bent {
public:
    static constexpr double kSpan = 60;
    // An ellipse: centre, the ends of its two half axes, and the ends of a part that runs counter-clockwise
    Bent(Dot centre, Dot major, Dot minor, const Dot* from, const Dot* to);
    // A smooth curve through the points. When it is closed, the last point is the first one again.
    Bent(const std::vector<Dot>& through, bool closed);

    bool round() const { return m_spans.empty(); } // an ellipse
    bool closed() const { return m_closed; }
    double end() const { return m_end; }
    Dot at(double t) const;
    Dot way(double t) const;  // how it moves on for one of `t`
    Dot bend(double t) const; // and how that changes
    double nearest(Dot p) const;
    void places(double from, double to, double tolerance, std::vector<double>& t) const; // for polyline(), without `from`
    double length(double from, double to) const;
    double bulge(double from, double to) const; // the area between this part and the straight way
    const Box& box() const { return m_box; }
    int turns(double from, double to, Dot a, Dot b, Dot q) const; // see Regions.cpp; `a` and `b` are its ends there

    Dot centre() const { return m_c; }
    Dot u() const { return m_u; } // the half axes; the second one is on the left of the first
    Dot v() const { return m_v; }
    double start() const { return m_start; } // degrees from the first axis
    double angleOf(Dot p) const;             // and those of a point

    // A part of a spline for the kernel: poles of the third degree, and knots that count once, but four times at the ends
    void poles(double from, double to, std::vector<Dot>& poles, std::vector<double>& knots) const;

private:
    struct Span { double h, knot; Dot a[4]; Box box; }; // a[0] + a[1] u + a[2] u^2 + a[3] u^3 for u = 0 .. h
    const Span& span(double t, double& u, double& turns) const;
    void sample() const;
    Box around() const;
    Dot m_c, m_u, m_v;
    double m_start = 0, m_end = 360;
    bool m_closed = true;
    std::vector<Span> m_spans;
    Box m_box;
    mutable std::vector<Dot> m_dots; // evenly spread over `t`, when nearest() needs them; a curve belongs to one thread
};
std::shared_ptr<const Bent> bentOf(const Sketch& s, const SketchCurve& c); // remembers the last ones

// Any curve of a sketch, looked up once
struct Track {
    CurveKind kind = CurveKind::Line;
    Dot a, d;         // a line: start and way; otherwise the centre
    double r = 0, start = 0, end = 1;
    bool closed = false;
    std::shared_ptr<const Bent> bent;
    Track() = default;
    Track(const Sketch& s, const SketchCurve& c);
    Dot at(double t) const;
    Dot way(double t) const;
};
// Points to draw a part of it with straight ways, which are no farther than `tolerance` away
std::vector<Dot> polyline(const Track& c, double from, double to, double tolerance);
// Where two curves meet, as `t` on each of them; and where a curve meets itself
std::vector<std::pair<double, double>> meetings(const Track& x, const Track& y);
std::vector<std::pair<double, double>> meetings(const Track& x);

// Points for a new spline that follows `at` from 0 to 1 no farther than `tolerance` away. `first` are places
// where it must have one, without the ends. Empty when that takes too many.
template <class F> std::vector<double> splineThrough(const F& at, std::vector<double> first, bool closed, double tolerance, size_t most = 400) {
    first.push_back(0);
    first.push_back(1);
    std::sort(first.begin(), first.end());
    first.erase(std::unique(first.begin(), first.end(), [](double a, double b) { return b - a < 1e-9; }), first.end());
    if (closed && first.size() < 4) first = {0, 1. / 3, 2. / 3, 1};
    const auto missed = [&](const std::vector<double>& places) { // the middles of the pieces that are too far away
        std::vector<Dot> p;
        for (double f : places) p.push_back(at(f));
        if (closed) p.back() = p.front();
        const Bent b(p, closed);
        std::vector<double> more;
        for (size_t i = 0; i + 1 < places.size(); ++i) for (double k : {.5, .25, .75, .125, .375, .625, .875}) { // the pieces do not run equally fast, so ask how far it is to the curve
            const Dot q = at(places[i] + (places[i + 1] - places[i]) * k);
            if (size(b.at(b.nearest(q)) - q) > tolerance) { more.push_back((places[i] + places[i + 1]) / 2); break; }
        }
        return more;
    };
    // Evenly spread points follow a curve best, so far fewer of them do
    std::vector<double> length;
    double all = 0;
    for (size_t i = 0; i + 1 < first.size(); ++i) {
        double l = 0;
        for (int k = 0; k < 16; ++k) l += size(at(first[i] + (first[i + 1] - first[i]) * (k + 1) / 16) - at(first[i] + (first[i + 1] - first[i]) * k / 16));
        length.push_back(l);
        all += l;
    }
    for (int n = 1; n <= 64 && all > 0; n += std::max(1, n / 4)) {
        std::vector<double> places{first[0]};
        for (size_t i = 0; i < length.size(); ++i) {
            const int parts = std::max(1, int(std::ceil(length[i] * n / all - 1e-9)));
            for (int k = 1; k <= parts; ++k) places.push_back(k == parts ? first[i + 1] : first[i] + (first[i + 1] - first[i]) * k / parts);
        }
        if (places.size() <= most && missed(places).empty()) return places;
    }
    for (int round = 0; round < 20; ++round) { // more of them only where they are needed
        const auto more = missed(first);
        if (more.empty()) return first;
        first.insert(first.end(), more.begin(), more.end());
        std::sort(first.begin(), first.end());
        if (first.size() > most) return {};
    }
    return {};
}

} // namespace tabcad
