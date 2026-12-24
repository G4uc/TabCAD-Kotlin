#include "Expression.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxDepth = 60;

struct Problem : std::runtime_error { using std::runtime_error::runtime_error; };
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

const std::map<std::string, double> kUnits{{"mm", 1}, {"cm", 10}, {"m", 1000}, {"in", 25.4}, {"ft", 304.8}, {"deg", 1}, {"rad", 180 / kPi}};
const std::map<std::string, double (*)(double)> kFunctions{
    {"sin", [](double d) { return std::sin(d * kPi / 180); }}, {"cos", [](double d) { return std::cos(d * kPi / 180); }},
    {"tan", [](double d) { return std::tan(d * kPi / 180); }}, {"asin", [](double v) { return std::asin(v) * 180 / kPi; }},
    {"acos", [](double v) { return std::acos(v) * 180 / kPi; }}, {"atan", [](double v) { return std::atan(v) * 180 / kPi; }},
    {"sqrt", [](double v) { return std::sqrt(v); }}, {"abs", [](double v) { return std::abs(v); }},
    {"round", [](double v) { return std::round(v); }}, {"floor", [](double v) { return std::floor(v); }}, {"ceil", [](double v) { return std::ceil(v); }}};

class Reader {
public:
    Reader(const std::string& text, const Lookup& lookup) : m_text(text), m_lookup(lookup) {}
    double all() {
        const double v = sum();
        if (peek()) throw Problem("Unexpected \"" + std::string(1, m_text[m_at]) + "\".");
        return v;
    }

private:
    char peek() {
        while (m_at < m_text.size() && (m_text[m_at] == ' ' || m_text[m_at] == '\t')) ++m_at;
        return m_at < m_text.size() ? m_text[m_at] : '\0';
    }
    bool take(char c) { if (peek() != c) return false; ++m_at; return true; }
    double sum() {
        if (++m_depth > kMaxDepth) throw Problem("The expression is too long.");
        double v = product();
        for (;;) {
            if (take('+')) v += product();
            else if (take('-')) v -= product();
            else { --m_depth; return v; }
        }
    }
    double product() {
        double v = power();
        for (;;) {
            if (take('*')) v *= power();
            else if (take('/')) {
                const double d = power();
                if (d == 0) throw Problem("Division by zero.");
                v /= d;
            } else return v;
        }
    }
    double power() {
        bool minus = false;
        for (;;) { if (take('-')) minus = !minus; else if (!take('+')) break; }
        double v = single();
        if (take('^')) { if (++m_depth > kMaxDepth) throw Problem("The expression is too long."); v = std::pow(v, power()); --m_depth; }
        return minus ? -v : v;
    }
    double single() {
        const char c = peek();
        if (take('(')) {
            const double v = sum();
            if (!take(')')) throw Problem("A bracket is not closed.");
            return v;
        }
        if (digit(c) || c == '.' || c == ',') return number();
        if (letter(c)) return named(word());
        throw Problem(c ? "Unexpected \"" + std::string(1, c) + "\"." : "The value is missing.");
    }
    std::string word() {
        const size_t from = m_at;
        while (m_at < m_text.size() && (letter(m_text[m_at]) || digit(m_text[m_at]))) ++m_at;
        return m_text.substr(from, m_at - from);
    }
    // Read by hand: strtod follows the language of the tablet.
    double number() {
        double v = 0, place = 1;
        bool any = false, fraction = false;
        for (; m_at < m_text.size(); ++m_at) {
            const char c = m_text[m_at];
            if (digit(c)) { any = true; if (fraction) v += (c - '0') * (place /= 10); else v = v * 10 + (c - '0'); }
            else if ((c == '.' || (c == ',' && !m_inCall)) && !fraction) fraction = true;
            else break;
        }
        if (!any) throw Problem("The value is missing.");
        const size_t before = m_at;
        if (letter(peek())) {
            const auto unit = kUnits.find(word());
            if (unit != kUnits.end()) return v * unit->second;
            m_at = before;
            throw Problem("Unknown unit after the number.");
        }
        return v;
    }
    double named(const std::string& name) {
        if (peek() == '(') {
            ++m_at;
            std::vector<double> in;
            ++m_inCall;
            do in.push_back(sum()); while (take(',') || take(';'));
            --m_inCall;
            if (!take(')')) throw Problem("A bracket is not closed.");
            if (name == "min") return *std::min_element(in.begin(), in.end());
            if (name == "max") return *std::max_element(in.begin(), in.end());
            const auto f = kFunctions.find(name);
            if (f == kFunctions.end()) throw Problem("Unknown function \"" + name + "\".");
            if (in.size() != 1) throw Problem("\"" + name + "\" takes one value.");
            return f->second(in[0]);
        }
        Value v;
        if (m_lookup && m_lookup(name, v)) {
            if (!v.ok()) throw Problem(v.error);
            return v.number;
        }
        if (name == "pi" || name == "PI") return kPi;
        throw Problem("Unknown name \"" + name + "\".");
    }

    const std::string& m_text;
    const Lookup& m_lookup;
    size_t m_at = 0;
    int m_depth = 0, m_inCall = 0;
};
} // namespace

Value evaluate(const std::string& text, const Lookup& lookup) {
    Value v;
    try {
        if (text.size() > 500) throw Problem("The expression is too long.");
        v.number = Reader(text, lookup).all();
        if (!std::isfinite(v.number)) throw Problem("The result is not a number.");
    } catch (const Problem& p) {
        v.number = 0;
        v.error = p.what();
    }
    return v;
}

Value Parameters::find(const std::string& name, int depth) const {
    for (const auto& p : items)
        if (p.name == name) return value(p.text, depth + 1);
    return {0, "Unknown name \"" + name + "\"."};
}
Value Parameters::value(const std::string& text, int depth) const {
    if (depth > 30) return {0, "Parameters depend on each other in a circle."};
    return evaluate(text, [&](const std::string& name, Value& out) {
        if (std::none_of(items.begin(), items.end(), [&](const Parameter& p) { return p.name == name; })) return false;
        out = find(name, depth);
        return true;
    });
}
Value Parameters::value(const std::string& text) const { return value(text, 0); }

std::string Parameters::check(size_t index, const std::string& name, const std::string& text) const {
    if (name.empty() || !letter(name[0]) || !std::all_of(name.begin(), name.end(), [](char c) { return letter(c) || digit(c); }) || name.size() > 40)
        return "A name starts with a letter and has only letters, digits and _.";
    if (kUnits.count(name) || kFunctions.count(name) || name == "pi" || name == "PI" || name == "min" || name == "max") return "\"" + name + "\" has another meaning.";
    for (size_t i = 0; i < items.size(); ++i) if (i != index && items[i].name == name) return "\"" + name + "\" already exists.";
    Parameters next = *this;
    if (index < next.items.size()) next.items[index] = {name, text}; else next.items.push_back({name, text});
    return next.value(name).error;
}

} // namespace tabcad
