#pragma once
#include <functional>
#include <vector>

namespace tabcad {

// One equation f(x) = 0 with its derivatives. It depends on a few variables only.
struct Equation {
    double value = 0;
    std::vector<std::pair<int, double>> slope; // variable, derivative
};
using Equations = std::function<void(const std::vector<double>& x, std::vector<Equation>& out)>;

struct SolveResult {
    bool ok = false;
    int steps = 0;
};
// Changes `x` as little as possible until every equation holds. `ease` says how willingly
// each variable moves (1 = normally, 0 = not at all). `x` is unchanged when it fails.
SolveResult solveEquations(std::vector<double>& x, const std::vector<double>& ease, const Equations& equations);

// How many equations are independent, and which variables can still move.
struct Freedom {
    int rank = 0;
    std::vector<char> free;
};
Freedom freedom(int variables, const std::vector<double>& ease, const std::vector<Equation>& equations);

} // namespace tabcad
