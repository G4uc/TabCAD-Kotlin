#include "Solver.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>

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
    std::vector<size_t> first(n); // what is before the first element of a row stays zero
    for (size_t i = 0; i < n; ++i) while (first[i] < i && a[i * n + first[i]] == 0) ++first[i];
    for (size_t j = 0; j < n; ++j) {
        double* rj = &a[j * n];
        double d = rj[j];
        for (size_t k = first[j]; k < j; ++k) d -= rj[k] * rj[k];
        if (!(d > 0)) return false;
        rj[j] = d = std::sqrt(d);
        for (size_t i = j + 1; i < n; ++i) {
            if (first[i] > j) continue;
            double* ri = &a[i * n];
            double s = ri[j];
            for (size_t k = std::max(first[i], first[j]); k < j; ++k) s -= ri[k] * rj[k];
            ri[j] = s / d;
        }
    }
    for (size_t i = 0; i < n; ++i) { double s = y[i]; for (size_t k = first[i]; k < i; ++k) s -= a[i * n + k] * y[k]; y[i] = s / a[i * n + i]; }
    for (size_t i = n; i-- > 0;) { y[i] /= a[i * n + i]; for (size_t k = first[i]; k < i; ++k) y[k] -= a[i * n + k] * y[i]; }
    return true;
}
// The equations that have something to do with one that does not hold yet
std::vector<size_t> concerned(const std::vector<Equation>& e, size_t variables, double exact) {
    std::vector<int> group(variables);
    for (size_t v = 0; v < variables; ++v) group[v] = int(v);
    const auto top = [&](int v) { while (group[size_t(v)] != v) v = group[size_t(v)] = group[size_t(group[size_t(v)])]; return v; };
    for (const auto& q : e) for (const auto& s : q.slope) group[size_t(top(s.first))] = top(q.slope[0].first);
    std::vector<char> open(variables);
    for (const auto& q : e) if (!q.slope.empty() && !(std::abs(q.value) < exact)) open[size_t(top(q.slope[0].first))] = 1;
    std::vector<size_t> v;
    for (size_t i = 0; i < e.size(); ++i) if (e[i].slope.empty() || open[size_t(top(e[i].slope[0].first))]) v.push_back(i);
    return v;
}
}

SolveResult solveEquations(std::vector<double>& x, const std::vector<double>& ease, const Equations& equations) {
    constexpr double kExact = 1e-10; // mm
    SolveResult result;
    std::vector<Equation> now, next;
    std::vector<double> at = x, trial;
    equations(at, now);
    const auto part = concerned(now, x.size(), kExact);
    const size_t m = part.size();
    double damping = 1e-9;
    std::vector<double> row(x.size()), a(m * m), y(m);
    for (; result.steps < 120; ++result.steps) {
        if (worst(now) < kExact) { x = at; result.ok = true; return result; }
        // Least movement: dx = E J' (J E J' + damping)^-1 (-f), with E = ease squared
        double trace = 0;
        for (size_t i = 0; i < m; ++i) {
            for (const auto& [v, d] : now[part[i]].slope) row[size_t(v)] += d * ease[size_t(v)] * ease[size_t(v)];
            for (size_t k = 0; k <= i; ++k) {
                double s = 0;
                for (const auto& [v, d] : now[part[k]].slope) s += d * row[size_t(v)];
                a[i * m + k] = a[k * m + i] = s;
            }
            for (const auto& [v, d] : now[part[i]].slope) { (void)d; row[size_t(v)] = 0; }
            trace += a[i * m + i];
        }
        const double base = squares(now), unit = trace / double(m) + 1e-12;
        bool better = false;
        for (int tries = 0; tries < 14 && !better; ++tries) {
            auto damped = a;
            for (size_t i = 0; i < m; ++i) { damped[i * m + i] += damping * unit; y[i] = -now[part[i]].value; }
            if (cholesky(std::move(damped), y, m)) {
                trial = at;
                for (size_t i = 0; i < m; ++i)
                    for (const auto& [v, d] : now[part[i]].slope) trial[size_t(v)] += ease[size_t(v)] * ease[size_t(v)] * d * y[i];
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
    using Row = std::vector<std::pair<int, double>>; // only what is not zero, in order
    const size_t n = size_t(variables), m = equations.size();
    std::vector<Row> rows(m);
    std::vector<int> uses(n); // rows with this variable
    for (size_t i = 0; i < m; ++i) {
        double size = 0;
        for (const auto& [v, d] : equations[i].slope) if (ease[size_t(v)] > 0) size += d * d;
        if (size <= 0) continue;
        Row& row = rows[i];
        for (const auto& [v, d] : equations[i].slope) if (ease[size_t(v)] > 0) row.push_back({v, d / std::sqrt(size)});
        std::sort(row.begin(), row.end());
        for (const auto& e : row) ++uses[size_t(e.first)];
    }
    Freedom f;
    std::vector<int> pivotRow(n, -1);
    std::vector<char> used(m);
    std::vector<std::vector<int>> holders(n); // the rows that have this variable, or had it once
    for (size_t i = 0; i < m; ++i) for (const auto& e : rows[i]) holders[size_t(e.first)].push_back(int(i));
    // Eliminate with a large element that changes few others: the best one of this row
    struct Pick { double work = 1e300, value = 0; int column = -1; };
    const auto pick = [&](size_t i) {
        Pick p;
        double most = 0;
        for (const auto& e : rows[i]) most = std::max(most, std::abs(e.second));
        if (most <= 1e-7) return p;
        for (const auto& [v, d] : rows[i]) {
            const double work = double(rows[i].size() - 1) * double(uses[size_t(v)] - 1), a = std::abs(d);
            if (a < 0.3 * most || work > p.work || (work == p.work && a <= std::abs(p.value))) continue;
            p = {work, d, v};
        }
        return p;
    };
    // The rows with the least work first. What stands here can be out of date; it is looked at again when its turn comes.
    using Turn = std::pair<double, int>;
    std::priority_queue<Turn, std::vector<Turn>, std::greater<Turn>> turns;
    const auto queue = [&](size_t i) { if (const Pick p = pick(i); p.column >= 0) turns.push({p.work, int(i)}); };
    for (size_t i = 0; i < m; ++i) queue(i);
    Row sum;
    while (!turns.empty()) {
        const auto [work, row] = turns.top();
        turns.pop();
        const size_t pi = size_t(row);
        if (used[pi]) continue;
        const Pick best = pick(pi);
        if (best.column < 0) continue;
        if (best.work > work && !turns.empty() && best.work > turns.top().first) { turns.push({best.work, row}); continue; }
        const int pj = best.column;
        used[pi] = 1;
        pivotRow[size_t(pj)] = row;
        ++f.rank;
        for (auto& e : rows[pi]) e.second /= best.value;
        const Row& pivot = rows[pi];
        for (int h : holders[size_t(pj)]) if (h != row) {
            Row& other = rows[size_t(h)];
            const auto at = std::lower_bound(other.begin(), other.end(), pj, [](const auto& e, int v) { return e.first < v; });
            if (at == other.end() || at->first != pj) continue;
            const double q = at->second;
            sum.clear();
            auto a = other.begin();
            auto b = pivot.begin();
            while (a != other.end() || b != pivot.end()) {
                if (b == pivot.end() || (a != other.end() && a->first < b->first)) { sum.push_back(*a++); continue; }
                const bool both = a != other.end() && a->first == b->first;
                const double d = (both ? a->second : 0) - q * b->second;
                const bool zero = b->first == pj || std::abs(d) < 1e-14;
                if (!zero) sum.push_back({b->first, d});
                if (!zero && !both) holders[size_t(b->first)].push_back(h);
                uses[size_t(b->first)] += int(!zero) - int(both);
                if (both) ++a;
                ++b;
            }
            other.swap(sum);
            if (!used[size_t(h)]) queue(size_t(h));
        }
    }
    f.free.assign(n, 0);
    for (size_t j = 0; j < n; ++j) {
        if (ease[j] <= 0) continue;
        if (pivotRow[j] < 0) { f.free[j] = 1; continue; }
        for (const auto& [k, d] : rows[size_t(pivotRow[j])]) if (size_t(k) != j && pivotRow[size_t(k)] < 0 && std::abs(d) > 1e-6) { f.free[j] = 1; break; }
    }
    return f;
}

} // namespace tabcad
