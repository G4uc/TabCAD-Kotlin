#include "Solver.h"
#include <algorithm>
#include <cmath>

namespace tabcad {
namespace {
double worst(const std::vector<Equation>& e) {
    double w = 0;
    for (const auto& q : e) w = std::max(w, std::isfinite(q.value) ? std::abs(q.value) : 1e300);
    return w;
}
double squares(const std::vector<Equation>& e) {
    double s = 0;
    for (const auto& q : e) s += q.value * q.value;
    return std::isfinite(s) ? s : 1e300;
}
// a (n x n, symmetric, positive) * y = b
bool cholesky(std::vector<double> a, std::vector<double>& y, size_t n) {
    for (size_t j = 0; j < n; ++j) {
        double* rj = &a[j * n];
        double d = rj[j];
        for (size_t k = 0; k < j; ++k) d -= rj[k] * rj[k];
        if (!(d > 0)) return false;
        rj[j] = d = std::sqrt(d);
        for (size_t i = j + 1; i < n; ++i) {
            double* ri = &a[i * n];
            double s = ri[j];
            for (size_t k = 0; k < j; ++k) s -= ri[k] * rj[k];
            ri[j] = s / d;
        }
    }
    for (size_t i = 0; i < n; ++i) { double s = y[i]; for (size_t k = 0; k < i; ++k) s -= a[i * n + k] * y[k]; y[i] = s / a[i * n + i]; }
    for (size_t i = n; i-- > 0;) { double s = y[i]; for (size_t k = i + 1; k < n; ++k) s -= a[k * n + i] * y[k]; y[i] = s / a[i * n + i]; }
    return true;
}
}

SolveResult solveEquations(std::vector<double>& x, const std::vector<double>& ease, const Equations& equations) {
    constexpr double kExact = 1e-10; // mm
    SolveResult result;
    std::vector<Equation> now, next;
    std::vector<double> at = x, trial;
    equations(at, now);
    const size_t m = now.size();
    double damping = 1e-9;
    std::vector<double> row(x.size()), a(m * m), y(m);
    for (; result.steps < 120; ++result.steps) {
        if (worst(now) < kExact) { x = at; result.ok = true; return result; }
        // Least movement: dx = E J' (J E J' + damping)^-1 (-f), with E = ease squared
        double trace = 0;
        for (size_t i = 0; i < m; ++i) {
            for (const auto& [v, d] : now[i].slope) row[size_t(v)] += d * ease[size_t(v)] * ease[size_t(v)];
            for (size_t k = 0; k <= i; ++k) {
                double s = 0;
                for (const auto& [v, d] : now[k].slope) s += d * row[size_t(v)];
                a[i * m + k] = a[k * m + i] = s;
            }
            for (const auto& [v, d] : now[i].slope) { (void)d; row[size_t(v)] = 0; }
            trace += a[i * m + i];
        }
        const double base = squares(now), unit = trace / double(m) + 1e-12;
        bool better = false;
        for (int tries = 0; tries < 14 && !better; ++tries) {
            auto damped = a;
            for (size_t i = 0; i < m; ++i) { damped[i * m + i] += damping * unit; y[i] = -now[i].value; }
            if (cholesky(std::move(damped), y, m)) {
                trial = at;
                for (size_t i = 0; i < m; ++i)
                    for (const auto& [v, d] : now[i].slope) trial[size_t(v)] += ease[size_t(v)] * ease[size_t(v)] * d * y[i];
                equations(trial, next);
                better = squares(next) < base;
            }
            if (better) damping = std::max(damping * 0.1, 1e-12); else damping *= 10;
        }
        if (!better) break;
        at.swap(trial);
        now.swap(next);
    }
    if (worst(now) < 1e-7) { x = at; result.ok = true; }
    return result;
}

Freedom freedom(int variables, const std::vector<double>& ease, const std::vector<Equation>& equations) {
    const size_t n = size_t(variables), m = equations.size();
    std::vector<double> a(m * n);
    for (size_t i = 0; i < m; ++i) {
        double size = 0;
        for (const auto& [v, d] : equations[i].slope) if (ease[size_t(v)] > 0) size += d * d;
        if (size > 0) for (const auto& [v, d] : equations[i].slope) if (ease[size_t(v)] > 0) a[i * n + size_t(v)] += d / std::sqrt(size);
    }
    Freedom f;
    std::vector<int> pivotRow(n, -1);
    std::vector<char> used(m);
    for (;;) { // eliminate with the largest element that is left
        size_t pi = 0, pj = 0;
        double best = 1e-7;
        for (size_t i = 0; i < m; ++i) if (!used[i]) for (size_t j = 0; j < n; ++j) if (std::abs(a[i * n + j]) > best) { best = std::abs(a[i * n + j]); pi = i; pj = j; }
        if (best <= 1e-7) break;
        used[pi] = 1;
        pivotRow[pj] = int(pi);
        ++f.rank;
        const double p = a[pi * n + pj];
        for (size_t j = 0; j < n; ++j) a[pi * n + j] /= p;
        for (size_t i = 0; i < m; ++i) if (i != pi) {
            const double q = a[i * n + pj];
            if (q != 0) for (size_t j = 0; j < n; ++j) a[i * n + j] -= q * a[pi * n + j];
        }
    }
    f.free.assign(n, 0);
    for (size_t j = 0; j < n; ++j) {
        if (ease[j] <= 0) continue;
        if (pivotRow[j] < 0) { f.free[j] = 1; continue; }
        for (size_t k = 0; k < n; ++k) if (k != j && pivotRow[k] < 0 && ease[k] > 0 && std::abs(a[size_t(pivotRow[j]) * n + k]) > 1e-6) { f.free[j] = 1; break; }
    }
    return f;
}

} // namespace tabcad
