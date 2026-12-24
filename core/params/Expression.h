#pragma once
#include <functional>
#include <string>
#include <vector>

namespace tabcad {

// Lengths are in millimetres, angles in degrees.
enum class Unit { Number, Length, Angle };

struct Value {
    double number = 0;
    std::string error; // empty when the expression is fine
    bool ok() const { return error.empty(); }
};

// Finds a parameter by name; returns false when there is none.
using Lookup = std::function<bool(const std::string& name, Value& out)>;

// Numbers with + - * / ^, brackets, units (mm cm m in ft deg rad), pi, parameters
// and the functions sin cos tan asin acos atan sqrt abs min max round floor ceil.
Value evaluate(const std::string& text, const Lookup& lookup = {});

struct Parameter { std::string name, text; };

// User parameters; they can use each other in any order.
class Parameters {
public:
    std::vector<Parameter> items;
    Value value(const std::string& text) const;
    // Empty text, or why this name and expression cannot be used for item `index`.
    std::string check(size_t index, const std::string& name, const std::string& text) const;

private:
    Value find(const std::string& name, int depth) const;
    Value value(const std::string& text, int depth) const;
};

} // namespace tabcad
