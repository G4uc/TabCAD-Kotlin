#include "Svg.h"
#include "Bent.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <map>
#include <sstream>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kPixel = 25.4 / 96; // mm
constexpr size_t kMostCurves = 3000, kMostPoints = 12000, kMostTags = 200000;
Dot unit(Dot d) { const double l = size(d); return l > 1e-300 ? d * (1 / l) : Dot{}; }

// ---- the file as a tree of tags -----------------------------------------------------------

struct Tag {
    std::string name;
    std::map<std::string, std::string> with;
    std::vector<int> children;
    const std::string& get(const std::string& key) const { static const std::string none; const auto i = with.find(key); return i == with.end() ? none : i->second; }
};
bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
std::string bare(const std::string& name) { const auto i = name.find(':'); return i == std::string::npos ? name : name.substr(i + 1); } // without a namespace
std::string decoded(const std::string& s) {
    if (s.find('&') == std::string::npos) return s;
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        bool known = false;
        for (const auto& [from, to] : {std::pair{"&quot;", '"'}, {"&apos;", '\''}, {"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&#10;", '\n'}, {"&#xA;", '\n'}, {"&#9;", '\t'}, {"&#13;", '\r'}})
            if (!known && s.compare(i, std::strlen(from), from) == 0) { out += to; i += std::strlen(from) - 1; known = true; }
        if (!known) out += s[i];
    }
    return out;
}
bool readTags(const std::string& f, std::vector<Tag>& tags) {
    std::vector<int> open;
    size_t i = 0;
    const auto skipTo = [&](const char* end) { const auto at = f.find(end, i); i = at == std::string::npos ? f.size() : at + std::strlen(end); };
    while ((i = f.find('<', i)) != std::string::npos) {
        if (f.compare(i, 4, "<!--") == 0) { skipTo("-->"); continue; }
        if (f.compare(i, 9, "<![CDATA[") == 0) { skipTo("]]>"); continue; }
        if (f.compare(i, 2, "<?") == 0) { skipTo("?>"); continue; }
        if (f.compare(i, 2, "<!") == 0) { // a doctype may have its own list in brackets
            const auto list = f.find('[', i), end = f.find('>', i);
            if (list != std::string::npos && list < end) skipTo("]");
            skipTo(">");
            continue;
        }
        if (f.compare(i, 2, "</") == 0) { if (!open.empty()) open.pop_back(); skipTo(">"); continue; }
        ++i;
        Tag t;
        while (i < f.size() && !space(f[i]) && f[i] != '>' && f[i] != '/') t.name += f[i++];
        t.name = bare(t.name);
        bool alone = false;
        while (i < f.size() && f[i] != '>') {
            if (space(f[i])) { ++i; continue; }
            if (f[i] == '/') { alone = true; ++i; continue; }
            alone = false;
            std::string key;
            while (i < f.size() && !space(f[i]) && f[i] != '=' && f[i] != '>' && f[i] != '/') key += f[i++];
            while (i < f.size() && space(f[i])) ++i;
            if (i >= f.size() || f[i] != '=') { if (key.empty()) ++i; continue; }
            ++i;
            while (i < f.size() && space(f[i])) ++i;
            if (i >= f.size() || (f[i] != '"' && f[i] != '\'')) continue;
            const char quote = f[i++];
            const auto end = f.find(quote, i);
            if (end == std::string::npos) return false;
            t.with[bare(key)] = decoded(f.substr(i, end - i));
            i = end + 1;
        }
        if (t.name.empty()) continue;
        if (tags.size() >= kMostTags || open.size() > 200) return false;
        tags.push_back(std::move(t));
        if (!open.empty()) tags[size_t(open.back())].children.push_back(int(tags.size()) - 1);
        if (!alone) open.push_back(int(tags.size()) - 1);
    }
    return !tags.empty();
}

// ---- numbers and places ---------------------------------------------------------------------

struct Reader { // numbers one after the other, with spaces, commas or nothing between them
    const char* p;
    void skip() { while (*p && (space(*p) || *p == ',')) ++p; }
    bool number(double& out) {
        skip();
        const char* q = p;
        if (*q == '+' || *q == '-') ++q;
        double v = 0, place = 1;
        bool any = false;
        for (; *q >= '0' && *q <= '9'; ++q) { v = v * 10 + (*q - '0'); any = true; }
        if (*q == '.') for (++q; *q >= '0' && *q <= '9'; ++q) { place /= 10; v += (*q - '0') * place; any = true; }
        if (!any) return false;
        if ((*q == 'e' || *q == 'E') && ((q[1] >= '0' && q[1] <= '9') || ((q[1] == '+' || q[1] == '-') && q[2] >= '0' && q[2] <= '9'))) {
            char* end = nullptr;
            const long e = std::strtol(q + 1, &end, 10);
            v *= std::pow(10., double(std::clamp(e, -300L, 300L)));
            q = end;
        }
        out = *p == '-' ? -v : v;
        p = q;
        return std::isfinite(out);
    }
    bool flag(double& out) { skip(); if (*p != '0' && *p != '1') return false; out = *p++ - '0'; return true; } // may stand without a space after it
};
// A length in pixels; percentages count from `whole`
double lengthOf(const std::string& s, double whole, double otherwise = 0) {
    Reader r{s.c_str()};
    double v = 0;
    if (!r.number(v)) return otherwise;
    const std::string u(r.p, std::min<size_t>(2, std::strlen(r.p)));
    return v * (u[0] == '%' ? whole / 100 : u == "mm" ? 96 / 25.4 : u == "cm" ? 960 / 25.4 : u == "in" ? 96 : u == "pt" ? 96. / 72 : u == "pc" ? 16 : u == "em" ? 16 : 1);
}
struct Turn { // x' = a x + c y + e, y' = b x + d y + f
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Dot operator()(Dot p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    Dot way(Dot p) const { return {a * p.x + c * p.y, b * p.x + d * p.y}; }
    Turn operator*(const Turn& o) const { return {a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d, a * o.e + c * o.f + e, b * o.e + d * o.f + f}; }
    double area() const { return a * d - b * c; }
    bool even() const { return std::abs(a * a + b * b - c * c - d * d) < 1e-9 * (a * a + b * b + c * c + d * d) && std::abs(a * c + b * d) < 1e-9 * (a * a + b * b + c * c + d * d); } // circles stay circles
};
Turn turnOf(const std::string& s) {
    Turn all;
    size_t i = 0;
    for (;;) {
        const auto open = s.find('(', i), close = s.find(')', i);
        if (open == std::string::npos || close == std::string::npos || close < open) return all;
        std::string name;
        for (size_t k = i; k < open; ++k) if (!space(s[k]) && s[k] != ',') name += s[k];
        const std::string inside = s.substr(open + 1, close - open - 1);
        Reader r{inside.c_str()};
        std::vector<double> v;
        double x;
        while (v.size() < 6 && r.number(x)) v.push_back(x);
        i = close + 1;
        Turn t;
        const auto turned = [](double degrees) { const double w = degrees * kPi / 180; return Turn{std::cos(w), std::sin(w), -std::sin(w), std::cos(w), 0, 0}; };
        if (name == "matrix" && v.size() == 6) t = {v[0], v[1], v[2], v[3], v[4], v[5]};
        else if (name == "translate" && !v.empty()) { t.e = v[0]; t.f = v.size() > 1 ? v[1] : 0; }
        else if (name == "scale" && !v.empty()) { t.a = v[0]; t.d = v.size() > 1 ? v[1] : v[0]; }
        else if (name == "rotate" && !v.empty()) { t = turned(v[0]); if (v.size() > 2) t = Turn{1, 0, 0, 1, v[1], v[2]} * t * Turn{1, 0, 0, 1, -v[1], -v[2]}; }
        else if (name == "skewX" && !v.empty()) t.c = std::tan(v[0] * kPi / 180);
        else if (name == "skewY" && !v.empty()) t.b = std::tan(v[0] * kPi / 180);
        all = all * t;
    }
}

// ---- shapes ------------------------------------------------------------------------------------

struct Part { // of a path, in millimetres
    enum Kind { Line, Arc, Cubic } kind = Line;
    Dot a, b;    // ends
    Dot p, q;    // a cubic: its other two poles; an arc: p is the centre
    double turn = 0; // an arc: degrees, more than 0 counter-clockwise
    Dot at(double t) const {
        const double s = 1 - t;
        return a * (s * s * s) + p * (3 * s * s * t) + q * (3 * s * t * t) + b * (t * t * t);
    }
    Dot first() const { return kind == Line ? unit(b - a) : kind == Arc ? around(a) : unit(size(p - a) > 1e-9 ? p - a : size(q - a) > 1e-9 ? q - a : b - a); }
    Dot last() const { return kind == Line ? unit(b - a) : kind == Arc ? around(b) : unit(size(b - q) > 1e-9 ? b - q : size(b - p) > 1e-9 ? b - p : b - a); }
    Dot around(Dot x) const { const Dot w = unit(x - p); return turn > 0 ? Dot{-w.y, w.x} : Dot{w.y, -w.x}; }
};

class Importer {
public:
    Importer(const std::vector<Tag>& tags, SvgDrawing& out) : m_tags(tags), m_out(out) {}
    std::string run() {
        int root = -1;
        for (size_t i = 0; i < m_tags.size(); ++i) { if (root < 0 && m_tags[i].name == "svg") root = int(i); if (const auto& id = m_tags[i].get("id"); !id.empty()) m_ids.emplace(id, int(i)); }
        if (root < 0) return "This is not an SVG file.";
        // The box of the drawing decides how large its units are.
        const Tag& svg = m_tags[size_t(root)];
        Reader r{svg.get("viewBox").c_str()};
        double x = 0, y = 0, w = 0, h = 0;
        const bool box = r.number(x) && r.number(y) && r.number(w) && r.number(h) && w > 0 && h > 0;
        double scale = 1;
        m_wide = box ? w : lengthOf(svg.get("width"), 300, 300);
        m_high = box ? h : lengthOf(svg.get("height"), 150, 150);
        if (box) {
            const auto size = [&](const char* key, double whole) { const auto& t = svg.get(key); return t.empty() || t.find('%') != std::string::npos ? 0. : lengthOf(t, whole); };
            const double sw = size("width", w) / w, sh = size("height", h) / h;
            scale = sw > 0 && sh > 0 ? std::min(sw, sh) : sw > 0 ? sw : sh > 0 ? sh : 1;
        }
        const double k = scale * kPixel;
        for (int c : svg.children) walk(c, Turn{k, 0, 0, -k, 0, 0}, 0);
        if (!m_wrong.empty()) return m_wrong;
        Sketch& s = m_out.sketch;
        if (s.curves.empty()) return m_out.texts ? "This SVG only has texts. Turn them into paths first." : "There are no shapes in this SVG that can be drawn.";
        Box b = tight(s, s.curves[0]);
        for (const auto& c : s.curves) {
            const Box o = tight(s, c);
            b = {{std::min(b.low.x, o.low.x), std::min(b.low.y, o.low.y)}, {std::max(b.high.x, o.high.x), std::max(b.high.y, o.high.y)}};
        }
        const Dot middle = (b.low + b.high) * 0.5;
        m_out.size = b.high - b.low;
        for (auto& p : s.points) if (p.id != Sketch::kOrigin) p.at = p.at - middle;
        return {};
    }

private:
    static Box tight(const Sketch& s, const SketchCurve& c) { // boxOf() is a little larger
        const double end = c.kind == CurveKind::Line ? 1 : sweep(s, c);
        const Track track(s, c);
        Box b{track.at(0), track.at(0)};
        for (int i = 1; i <= 200; ++i) { const Dot p = track.at(end * i / 200); b = {{std::min(b.low.x, p.x), std::min(b.low.y, p.y)}, {std::max(b.high.x, p.x), std::max(b.high.y, p.y)}}; }
        return b;
    }
    bool shown(const Tag& t) const {
        const auto style = [&](const char* key) {
            const std::string& all = t.get("style");
            for (size_t i = 0; i < all.size();) {
                auto end = all.find(';', i);
                if (end == std::string::npos) end = all.size();
                const auto colon = all.find(':', i);
                std::string name, value;
                if (colon < end) { for (size_t k = i; k < colon; ++k) if (!space(all[k])) name += all[k]; for (size_t k = colon + 1; k < end; ++k) if (!space(all[k])) value += all[k]; }
                if (name == key) return value;
                i = end + 1;
            }
            return t.get(key);
        };
        return style("display") != "none" && style("visibility") != "hidden";
    }
    void walk(int index, Turn to, int depth) {
        const Tag& t = m_tags[size_t(index)];
        if (!m_wrong.empty() || depth > 60 || ++m_steps > 200000 || !shown(t)) return;
        static const char* const kHidden[] = {"defs", "clipPath", "mask", "pattern", "marker", "symbol", "linearGradient", "radialGradient", "filter", "metadata", "style", "script", "title", "desc", "foreignObject", "image"};
        if (std::any_of(std::begin(kHidden), std::end(kHidden), [&](const char* n) { return t.name == n; })) return;
        if (t.name == "text") { m_out.texts = true; return; }
        to = to * turnOf(t.get("transform"));
        const auto x = [&](const char* key) { return lengthOf(t.get(key), m_wide); };
        const auto y = [&](const char* key) { return lengthOf(t.get(key), m_high); };
        if (t.name == "use") {
            const std::string& to_ = t.get("href");
            const auto at = to_.empty() || to_[0] != '#' ? m_ids.end() : m_ids.find(to_.substr(1));
            if (at == m_ids.end()) return;
            const Turn moved = to * Turn{1, 0, 0, 1, x("x"), y("y")};
            if (m_tags[size_t(at->second)].name == "symbol") { for (int c : m_tags[size_t(at->second)].children) walk(c, moved, depth + 1); }
            else walk(at->second, moved, depth + 1);
            return;
        }
        if (t.name == "path") path(t.get("d"), to);
        else if (t.name == "rect") {
            const double w = x("width"), h = y("height"), l = x("x"), u = y("y");
            double rx = t.get("rx").empty() ? y("ry") : x("rx"), ry = t.get("ry").empty() ? rx : y("ry");
            if (!(w > 0) || !(h > 0)) return;
            rx = std::clamp(rx, 0., w / 2);
            ry = std::clamp(ry, 0., h / 2);
            std::ostringstream d;
            d.imbue(std::locale::classic());
            d.precision(15);
            if (rx > 0 && ry > 0) {
                const auto corner = [&](double cx, double cy) { d << 'A' << rx << ' ' << ry << " 0 0 1 " << cx << ' ' << cy; };
                d << 'M' << l + rx << ' ' << u << 'H' << l + w - rx; corner(l + w, u + ry); d << 'V' << u + h - ry; corner(l + w - rx, u + h);
                d << 'H' << l + rx; corner(l, u + h - ry); d << 'V' << u + ry; corner(l + rx, u); d << 'Z';
            } else d << 'M' << l << ' ' << u << 'H' << l + w << 'V' << u + h << 'H' << l << 'Z';
            path(d.str(), to);
        } else if (t.name == "circle") round(to, {x("cx"), y("cy")}, x("r"), x("r"));
        else if (t.name == "ellipse") round(to, {x("cx"), y("cy")}, t.get("rx").empty() ? y("ry") : x("rx"), t.get("ry").empty() ? x("rx") : y("ry"));
        else if (t.name == "line") {
            Part p;
            p.a = to(Dot{x("x1"), y("y1")});
            p.b = to(Dot{x("x2"), y("y2")});
            draw({p}, false);
        } else if (t.name == "polyline" || t.name == "polygon") path("M" + t.get("points") + (t.name == "polygon" ? "Z" : ""), to);
        else for (int c : t.children) walk(c, to, depth + 1); // groups, links, svg in svg
    }

    bool room() {
        if (m_out.sketch.curves.size() < kMostCurves && m_out.sketch.points.size() < kMostPoints) return true;
        m_wrong = "This SVG has too many shapes for one sketch.";
        return false;
    }
    void round(const Turn& to, Dot c, double rx, double ry) {
        if (!(rx > 0) || !(ry > 0) || !room()) return;
        Sketch& s = m_out.sketch;
        const Dot m = to(c), u = to.way({rx, 0}), v = to.way({0, ry});
        // The half axes of what became of it: where the way from the middle stands upright on the curve
        const double w = std::atan2(2 * dot(u, v), dot(u, u) - dot(v, v)) / 2;
        const Dot a = u * std::cos(w) + v * std::sin(w), b = v * std::cos(w) - u * std::sin(w);
        if (size(a) < 1e-3 || size(b) < 1e-3) return;
        if (std::abs(size(a) - size(b)) < 1e-9 * size(a)) s.addCircle(s.addPoint(m), size(a));
        else { const int centre = s.addPoint(m), one = s.addPoint(m + a), two = s.addPoint(m + b); s.addEllipse(centre, one, two); }
    }

    void path(const std::string& d, const Turn& to) {
        Reader r{d.c_str()};
        std::vector<Part> parts;
        Dot now, start, pole; // `pole`: the last one, for the smooth commands
        char command = 0, before = 0;
        const auto end = [&](bool closed) { if (!parts.empty()) draw(parts, closed); parts.clear(); };
        const auto line = [&](Dot p) { Part k; k.a = to(now); k.b = to(p); parts.push_back(k); now = p; };
        const auto cubic = [&](Dot p, Dot q, Dot b) { Part k; k.kind = Part::Cubic; k.a = to(now); k.p = to(p); k.q = to(q); k.b = to(b); parts.push_back(k); now = b; };
        for (;;) {
            r.skip();
            if (!*r.p || !m_wrong.empty()) break;
            if ((*r.p >= 'a' && *r.p <= 'z') || (*r.p >= 'A' && *r.p <= 'Z')) command = *r.p++;
            else if (command == 'Z' || command == 'z' || !command) break; // numbers belong to nothing
            const bool beside = command >= 'a';
            const char what = beside ? char(command - 32) : command;
            double v[7] = {};
            const int count = what == 'M' || what == 'L' || what == 'T' ? 2 : what == 'H' || what == 'V' ? 1 : what == 'S' || what == 'Q' ? 4 : what == 'C' ? 6 : what == 'A' ? 7 : 0;
            bool fine = count > 0 || what == 'Z';
            for (int i = 0; fine && i < count; ++i) fine = what == 'A' && (i == 3 || i == 4) ? r.flag(v[i]) : r.number(v[i]);
            if (!fine) break; // what comes before a mistake is drawn, as in browsers
            const Dot o = beside ? now : Dot{};
            const auto dot2 = [&](int i) { return o + Dot{v[i], v[i + 1]}; };
            switch (what) {
            case 'M': end(false); now = start = dot2(0); command = beside ? 'l' : 'L'; break;
            case 'Z': if (size(to(now) - to(start)) > 1e-9) line(start); end(true); now = start; break;
            case 'L': line(dot2(0)); break;
            case 'H': line({o.x + v[0], now.y}); break;
            case 'V': line({now.x, o.y + v[0]}); break;
            case 'C': pole = dot2(2); cubic(dot2(0), pole, dot2(4)); break;
            case 'S': { const Dot p = before == 'C' || before == 'S' ? now * 2 - pole : now; pole = dot2(0); cubic(p, pole, dot2(2)); break; }
            case 'Q': case 'T': {
                pole = what == 'Q' ? dot2(0) : before == 'Q' || before == 'T' ? now * 2 - pole : now;
                const Dot b = dot2(what == 'Q' ? 2 : 0);
                cubic(now + (pole - now) * (2. / 3), b + (pole - b) * (2. / 3), b);
                break;
            }
            case 'A': arc(parts, to, now, dot2(5), std::abs(v[0]), std::abs(v[1]), v[2], v[3] != 0, v[4] != 0); now = dot2(5); break;
            default: break;
            }
            before = what;
        }
        end(false);
    }
    // As in the annex of the SVG standard about elliptical arcs
    static void arc(std::vector<Part>& parts, const Turn& to, Dot a, Dot b, double rx, double ry, double tilt, bool large, bool forward) {
        if (size(b - a) < 1e-12) return;
        Part k;
        k.a = to(a);
        k.b = to(b);
        if (!(rx > 0) || !(ry > 0)) { parts.push_back(k); return; }
        const double w = tilt * kPi / 180, co = std::cos(w), si = std::sin(w);
        const Dot h = (a - b) * 0.5, p{co * h.x + si * h.y, co * h.y - si * h.x};
        const double over = p.x * p.x / (rx * rx) + p.y * p.y / (ry * ry);
        if (over > 1) { rx *= std::sqrt(over); ry *= std::sqrt(over); }
        const double q = rx * rx * p.y * p.y + ry * ry * p.x * p.x, f = std::sqrt(std::max(0., rx * rx * ry * ry / q - 1)) * (large == forward ? -1 : 1);
        const Dot c{f * rx * p.y / ry, -f * ry * p.x / rx}, m = (a + b) * 0.5, centre{co * c.x - si * c.y + m.x, si * c.x + co * c.y + m.y};
        const double from = std::atan2((p.y - c.y) / ry, (p.x - c.x) / rx), last = std::atan2((-p.y - c.y) / ry, (-p.x - c.x) / rx);
        double turn = last - from;
        if (forward && turn <= 0) turn += 2 * kPi;
        if (!forward && turn >= 0) turn -= 2 * kPi;
        if (std::abs(rx - ry) < 1e-9 * rx && to.even()) {
            k.kind = Part::Arc;
            k.p = to(centre);
            k.turn = turn * 180 / kPi * (to.area() < 0 ? -1 : 1);
            parts.push_back(k);
            return;
        }
        const int n = int(std::ceil(std::abs(turn) / (kPi / 6)));
        const auto at = [&](double t) { return centre + Dot{co * rx * std::cos(t) - si * ry * std::sin(t), si * rx * std::cos(t) + co * ry * std::sin(t)}; };
        const auto way = [&](double t) { return Dot{-co * rx * std::sin(t) - si * ry * std::cos(t), -si * rx * std::sin(t) + co * ry * std::cos(t)}; };
        const double step = turn / n, reach = 4. / 3 * std::tan(step / 4);
        for (int i = 0; i < n; ++i) {
            const double s = from + step * i, t = s + step;
            const Dot u = i ? at(s) : a, v = i + 1 < n ? at(t) : b;
            Part c3;
            c3.kind = Part::Cubic;
            c3.a = to(u); c3.p = to(u + way(s) * reach); c3.q = to(v - way(t) * reach); c3.b = to(v);
            parts.push_back(c3);
        }
    }

    // One line of parts that go on from each other becomes curves with common points.
    void draw(std::vector<Part> parts, bool closed) {
        constexpr double kShort = 1e-3; // mm
        for (auto& k : parts) if (k.kind == Part::Cubic) { // flat ones are lines
            const Dot d = k.b - k.a, u = unit(d);
            const double l = size(d);
            const auto on = [&](Dot x) { const double f = dot(x - k.a, u); return std::abs(cross(u, x - k.a)) < 1e-6 && f > -1e-6 && f < l + 1e-6; };
            if (l > kShort && on(k.p) && on(k.q)) k.kind = Part::Line;
        }
        std::vector<Part> kept;
        for (auto& k : parts) {
            const bool tiny = size(k.b - k.a) < kShort && (k.kind == Part::Line || (k.kind == Part::Cubic && size(k.p - k.a) < kShort && size(k.q - k.a) < kShort) || (k.kind == Part::Arc && size(k.a - k.p) * std::abs(k.turn) * kPi / 180 < 4 * kShort));
            if (!kept.empty()) { if (tiny) { kept.back().b = k.b; continue; } k.a = kept.back().b; }
            else if (tiny) continue;
            kept.push_back(k);
        }
        parts = std::move(kept);
        if (parts.empty()) return;
        if (!closed && parts.size() > 1 && size(parts.back().b - parts.front().a) < kShort) closed = true;
        if (closed) parts.back().b = parts.front().a;
        if (closed && parts.size() == 1 && parts[0].kind != Part::Cubic) { if (parts[0].kind == Part::Line) return; closed = false; }
        Sketch& s = m_out.sketch;
        if (std::all_of(parts.begin(), parts.end(), [&](const Part& k) { return k.kind == Part::Arc && size(k.p - parts[0].p) < 1e-6 * size(k.a - k.p) && (k.turn > 0) == (parts[0].turn > 0); }) && closed) { // two halves of a circle
            double turn = 0;
            for (const auto& k : parts) turn += std::abs(k.turn);
            if (std::abs(turn - 360) < 1e-3) { if (room()) s.addCircle(s.addPoint(parts[0].p), size(parts[0].a - parts[0].p)); return; }
        }
        const size_t n = parts.size();
        const auto goesOn = [&](size_t i) { // from part i to the next one, both bent, without a corner
            const Part &p = parts[i], &q = parts[(i + 1) % n];
            return p.kind == Part::Cubic && q.kind == Part::Cubic && dot(p.last(), q.first()) > 0.9998;
        };
        size_t first = 0;
        bool loop = closed;
        if (closed) for (size_t i = 0; i < n; ++i) if (!goesOn(i)) { first = (i + 1) % n; loop = false; break; }
        const int begin = loop ? 0 : s.addPoint(parts[first].a);
        int from = begin;
        for (size_t i = 0; i < n && room();) {
            const size_t k = (first + i) % n;
            size_t many = 1;
            while (i + many < n && many < 60 && goesOn((k + many - 1) % n)) ++many;
            const bool whole = loop && many == n;
            const auto last = [&] { return closed && i + many == n && begin ? begin : s.addPoint(parts[(k + many - 1) % n].b); };
            const Part& p = parts[k];
            if (p.kind == Part::Line) { const int b = last(); s.addLine(from, b); from = b; i += many; continue; }
            if (p.kind == Part::Arc) {
                const int b = last(), c = s.addPoint(p.p);
                if (p.turn > 0) s.addArc(c, from, b); else s.addArc(c, b, from);
                from = b;
                i += many;
                continue;
            }
            if (!whole && !from) from = s.addPoint(p.a);
            const auto at = [&](double f) { const double x = f * double(many); const size_t j = std::min(size_t(x), many - 1); return parts[(k + j) % n].at(x - double(j)); };
            std::vector<double> places;
            for (size_t j = 1; j < many; ++j) places.push_back(double(j) / double(many));
            double length = 0;
            for (int j = 0; j < 64; ++j) length += size(at((j + 1) / 64.) - at(j / 64.));
            const auto spots = splineThrough(at, places, whole, std::clamp(length * 1e-4, 1e-3, 1e-2));
            if (spots.empty()) { m_wrong = "A curve of this SVG is too complicated."; return; }
            std::vector<int> through{whole ? s.addPoint(at(0)) : from};
            for (double f : spots) if (f > 0 && f < 1) through.push_back(s.addPoint(at(f)));
            through.push_back(whole ? through.front() : last());
            if (through.size() == 3 && through[0] == through[2]) return; // a closed curve needs three points
            s.addSpline(through);
            from = through.back();
            i += many;
        }
    }

    const std::vector<Tag>& m_tags;
    SvgDrawing& m_out;
    std::map<std::string, int> m_ids;
    std::string m_wrong;
    double m_wide = 0, m_high = 0;
    int m_steps = 0;
};
} // namespace

std::string readSvg(const std::string& file, SvgDrawing& out) {
    out = {};
    std::vector<Tag> tags;
    if (file.size() > (size_t(20) << 20)) return "This SVG is too large.";
    if (!readTags(file, tags)) return "This is not an SVG file.";
    SvgDrawing d;
    if (const auto e = Importer(tags, d).run(); !e.empty()) return e;
    for (const auto& p : d.sketch.points) if (!std::isfinite(p.at.x) || !std::isfinite(p.at.y) || std::abs(p.at.x) > 1e6 || std::abs(p.at.y) > 1e6) return "This SVG is too large.";
    out = std::move(d);
    return {};
}

std::vector<int> addSvg(Sketch& s, const Sketch& svg, const SvgPlace& place) {
    const double x = std::cos(place.angle * kPi / 180) * place.scale, y = std::sin(place.angle * kPi / 180) * place.scale;
    const bool other = place.aside != place.over; // arcs run the other way round
    std::map<int, int> known;
    std::vector<int> made;
    const auto spot = [&](int id) {
        if (!id) return 0;
        int& to = known[id];
        if (!to) {
            const Dot p = svg.at(id), q{place.aside ? -p.x : p.x, place.over ? -p.y : p.y};
            to = s.addPoint(place.at + Dot{q.x * x - q.y * y, q.x * y + q.y * x});
        }
        return to;
    };
    for (const auto& c : svg.curves) {
        const int m = spot(c.c), a = spot(other && c.kind != CurveKind::Line ? c.b : c.a), b = spot(other && c.kind != CurveKind::Line ? c.a : c.b);
        std::vector<int> through;
        for (int id : c.through) through.push_back(spot(id));
        switch (c.kind) {
        case CurveKind::Line: made.push_back(s.addLine(a, b)); break;
        case CurveKind::Circle: made.push_back(s.addCircle(m, c.r * place.scale)); break;
        case CurveKind::Arc: made.push_back(s.addArc(m, a, b)); break;
        case CurveKind::Ellipse: made.push_back(s.addEllipse(m, through[0], through[1], a, b)); break;
        case CurveKind::Spline: made.push_back(s.addSpline(through)); break;
        }
    }
    return made;
}

} // namespace tabcad
