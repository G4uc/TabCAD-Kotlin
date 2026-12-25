#include "Drawing.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <locale>
#include <sstream>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kText = 3.5, kArrow = 3, kGap = 18, kMargin = 10, kBinding = 20, kBlockWidth = 180, kBlockRow = 10;
constexpr double kScales[] = {100, 50, 20, 10, 5, 2, 1, 0.5, 0.2, 0.1, 0.05, 0.02, 0.01, 0.005, 0.002, 0.001};

Dot unit(Dot d) { const double l = size(d); return l > 1e-12 ? d * (1 / l) : Dot{1, 0}; }
Dot left(Dot d) { return {-d.y, d.x}; }
Dot polar(Dot c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }
std::string number(double v) { // two decimals at most
    char b[40];
    std::snprintf(b, sizeof b, "%.2f", std::abs(v) < 0.005 ? 0. : v);
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}
std::string scaleName(double s) { return s >= 1 ? number(s) + ":1" : "1:" + number(1 / s); }
double width(const std::string& t, double height) { // about; the bytes that continue a character do not count
    return 0.62 * height * double(std::count_if(t.begin(), t.end(), [](char c) { return (c & 0xC0) != 0x80; }));
}

// ---- the title block -----------------------------------------------------------------------

struct Cell { const BlockField* field; double x, y, w, h; }; // from the lower left corner of the block
struct Block { double height = 0; std::vector<Cell> cells; };
// Below stand the owner, the people, the title and the numbers, as in the example of the standard; everything else is
// in full rows above. Who is missing leaves its place to the others.
Block blockOf(const Drawing& d, double width) {
    Block out;
    using Fields = std::vector<const BlockField*>;
    const auto shown = [&](std::initializer_list<const char*> keys) { Fields f; for (const char* k : keys) if (d.shows(k)) f.push_back(blockField(k)); return f; };
    const auto spread = [&](const Fields& f, double x, double y, double w, double h) {
        double all = 0;
        for (const auto* i : f) all += i->width;
        for (const auto* i : f) { out.cells.push_back({i, x, y, w * i->width / all, h}); x += w * i->width / all; }
    };
    const struct { double width; Fields rows[2]; } columns[] = {
        {34, {shown({"owner"}), {}}}, {34, {shown({"author"}), shown({"approved"})}}, {58, {shown({"title"}), shown({"subtitle"})}},
        {54, {shown({"number"}), shown({"revision", "date", "language", "page"})}}};
    double all = 0, x = 0;
    int high = 0;
    for (const auto& c : columns) { const int n = !c.rows[0].empty() + !c.rows[1].empty(); if (n) all += c.width; high = std::max(high, n); }
    for (const auto& c : columns) {
        const int n = !c.rows[0].empty() + !c.rows[1].empty();
        if (!n) continue;
        const double w = width * c.width / all, h = kBlockRow * high / n;
        double y = kBlockRow * high;
        for (const auto& r : c.rows) if (!r.empty()) spread(r, x, y -= h, w, h);
        x += w;
    }
    std::vector<Fields> rows(1);
    double used = 0;
    for (const auto* f : shown({"material", "tolerance", "surface", "mass", "units", "scale", "projection", "department", "reference", "type", "class", "status", "paper"})) {
        if (used + f->width > width) { rows.emplace_back(); used = 0; }
        rows.back().push_back(f);
        used += f->width;
    }
    out.height = kBlockRow * high;
    for (auto r = rows.rbegin(); r != rows.rend(); ++r) if (!r->empty()) { spread(*r, 0, out.height, width, kBlockRow); out.height += kBlockRow; }
    return out;
}
double blockWidth(const Drawing& d) { return std::min(kBlockWidth, d.size().x - kBinding - kMargin); }

// ---- where the views stand ---------------------------------------------------------------

struct Layout { double scale = 1; Dot at[size_t(Side::Count)]; };
Layout layout(const Drawing& d, const Projector& p) {
    // First angle: the view from the left stands at the right, the one from above below.
    const bool first = d.firstAngle;
    const auto cell = [first](Side s) -> std::pair<int, int> { // column and row, counted from the bottom
        switch (s) {
        case Side::Top: return {1, first ? 0 : 2};
        case Side::Bottom: return {1, first ? 2 : 0};
        case Side::Left: return {first ? 2 : 0, 1};
        case Side::Right: return {first ? 0 : 2, 1};
        case Side::Back: return {3, 1};
        case Side::Iso: return {2, first ? 0 : 2};
        default: return {1, 1};
        }
    };
    double w[4] = {}, h[3] = {};
    for (const auto& v : d.views) {
        const auto [c, r] = cell(v.side);
        const Dot half = p.side(v.side).half;
        w[c] = std::max(w[c], 2 * half.x);
        h[r] = std::max(h[r], 2 * half.y);
    }
    const Dot paper = d.size();
    const double under = blockOf(d, blockWidth(d)).height;
    const Dot room{paper.x - kBinding - kMargin, paper.y - 2 * kMargin - under};
    double sumW = 0, sumH = 0;
    int columns = 0, rows = 0;
    for (double x : w) if (x > 0) { sumW += x; ++columns; }
    for (double x : h) if (x > 0) { sumH += x; ++rows; }
    Layout l;
    l.scale = d.scale;
    if (l.scale <= 0) {
        l.scale = kScales[std::size(kScales) - 1];
        for (double s : kScales) if (sumW * s + kGap * (columns + 1) <= room.x && sumH * s + kGap * (rows + 1) <= room.y) { l.scale = s; break; }
    }
    const double gapX = std::max(2., (room.x - sumW * l.scale) / (columns + 1)), gapY = std::max(2., (room.y - sumH * l.scale) / (rows + 1));
    double x[4] = {}, y[3] = {}, at = kBinding;
    for (int c = 0; c < 4; ++c) if (w[c] > 0) { at += gapX + w[c] * l.scale / 2; x[c] = at; at += w[c] * l.scale / 2; }
    at = kMargin + under;
    for (int r = 0; r < 3; ++r) if (h[r] > 0) { at += gapY + h[r] * l.scale / 2; y[r] = at; at += h[r] * l.scale / 2; }
    for (const auto& v : d.views) {
        const auto [c, r] = cell(v.side);
        l.at[size_t(v.side)] = Dot{x[c], y[r]} + v.moved;
    }
    return l;
}

// ---- drawing on the paper ----------------------------------------------------------------

struct Sheet {
    Plot& out;
    void line(Pen pen, Dot a, Dot b) { PlotLine l; l.pen = pen; l.points = {a, b}; out.lines.push_back(std::move(l)); }
    void arc(Pen pen, Dot c, double r, double from, double sweep) {
        PlotLine l;
        l.pen = pen;
        l.c = c; l.r = r; l.from = from; l.sweep = sweep;
        const int n = std::clamp(int(std::abs(sweep) * std::sqrt(r) * 4), 8, 180);
        for (int i = 0; i <= n; ++i) l.points.push_back(polar(c, r, from + sweep * i / n));
        out.lines.push_back(std::move(l));
    }
    void arrow(Pen pen, Dot tip, Dot towards) { // `towards`: the way it points
        PlotLine l;
        l.pen = pen;
        l.filled = true;
        const Dot back = tip - towards * kArrow, side = left(towards) * (kArrow / 6);
        l.points = {tip, back + side, back - side};
        out.lines.push_back(std::move(l));
    }
    void text(Pen pen, Dot at, const std::string& t, double height = kText, double angle = 0, int align = 1) { PlotText p; p.pen = pen; p.at = at; p.text = t; p.height = height; p.angle = angle; p.align = align; out.texts.push_back(std::move(p)); }
};

struct Measure {
    enum Kind { None, Straight, Round, Corner } kind = None;
    Dot p, q, along; // straight: the points and the direction that counts
    Dot c;           // round, or where two lines meet
    double r = 0, from = 0, sweep = 0;
    double reach[2] = {0, 0}; // corner: how far the two edges go
    std::string text, error;
};
Dot foot(Dot p, Dot a, Dot dir) { return a + dir * dot(p - a, dir); }
// Everything in millimetres of the part, seen from this side; `at` is the place of the number.
Measure measured(const FlatEdge* a, const FlatEdge* b, Dot at) {
    Measure m;
    const auto fail = [&](const char* why) { m.kind = Measure::None; m.error = why; return m; };
    const auto between = [&](Dot p, Dot q, bool free) {
        m.kind = Measure::Straight;
        m.p = p;
        m.q = q;
        const Dot d = q - p;
        const double near = 1e-6 * (1 + size(d));
        if (size(d) < 1e-6) return fail("These are at the same place.");
        m.along = unit(d);
        if (free && std::abs(d.x) > near && std::abs(d.y) > near) { // the place of the number decides
            const bool inX = at.x > std::min(p.x, q.x) && at.x < std::max(p.x, q.x), inY = at.y > std::min(p.y, q.y) && at.y < std::max(p.y, q.y);
            if (inX && !inY) m.along = {1, 0};
            else if (inY && !inX) m.along = {0, 1};
        }
        if (m.along.x < -1e-9 || (std::abs(m.along.x) <= 1e-9 && m.along.y < 0)) m.along = m.along * -1;
        m.text = number(std::abs(dot(d, m.along)));
        return m;
    };
    if (a->kind == FlatEdge::Other || (b && b->kind == FlatEdge::Other)) return fail("This edge has no simple size from this side.");
    if (!b) {
        if (a->kind == FlatEdge::Straight) { between(a->a, a->b, !a->across); if (a->across && m.kind) m.text = "\u00D8" + m.text; return m; }
        m.kind = Measure::Round;
        m.c = a->c;
        m.r = a->r;
        m.text = a->full ? "\u00D8" + number(2 * a->r) : "R" + number(a->r);
        return m;
    }
    if (a->kind == FlatEdge::Round && b->kind == FlatEdge::Round) return between(a->c, b->c, true);
    if (a->kind == FlatEdge::Round) std::swap(a, b);
    const Dot d = unit(a->b - a->a);
    if (b->kind == FlatEdge::Round) return between(foot(b->c, a->a, d), b->c, false);
    const Dot e = unit(b->b - b->a);
    const double turn = cross(d, e);
    if (std::abs(turn) < 1e-6) { const Dot q = (b->a + b->b) * 0.5; return between(foot(q, a->a, d), q, false); }
    m.kind = Measure::Corner;
    m.c = a->a + d * (cross(b->a - a->a, e) / turn);
    // The number stands between two of the four directions; that angle is meant.
    const Dot l = at - m.c;
    const Dot u = d * (cross(l, e) / turn >= 0 ? 1. : -1.), v = e * (cross(d, l) / turn >= 0 ? 1. : -1.);
    const Dot &first = cross(u, v) > 0 ? u : v, &second = cross(u, v) > 0 ? v : u;
    const FlatEdge &ea = cross(u, v) > 0 ? *a : *b, &eb = cross(u, v) > 0 ? *b : *a;
    m.from = std::atan2(first.y, first.x);
    m.sweep = std::acos(std::clamp(dot(u, v), -1., 1.));
    m.reach[0] = std::max({0., dot(ea.a - m.c, first), dot(ea.b - m.c, first)});
    m.reach[1] = std::max({0., dot(eb.a - m.c, second), dot(eb.b - m.c, second)});
    m.text = number(m.sweep * 180 / kPi) + "\u00B0";
    return m;
}

Dot labelOf(const DrawingDimension& d, Dot half) { return {d.within.x * half.x + d.beyond.x, d.within.y * half.y + d.beyond.y}; } // half in mm of paper
void setLabel(DrawingDimension& d, Dot l, Dot half) {
    const auto split = [](double v, double h, double& in, double& out) {
        in = h > 1e-9 ? std::clamp(v / h, -1., 1.) : 0;
        out = v - in * h;
    };
    split(l.x, half.x, d.within.x, d.beyond.x);
    split(l.y, half.y, d.within.y, d.beyond.y);
}

// `m` in millimetres of the part, `at` = middle of the view, `l` = the number on the paper
void drawDimension(Sheet& s, const Measure& m, Dot at, double k, Dot l, Pen pen, PlotBox& box, std::vector<Dot>& grip) {
    const double w = width(m.text, kText);
    if (m.kind == Measure::Straight) {
        const Dot p = at + m.p * k, q = at + m.q * k, along = m.along;
        Dot a = l + along * dot(p - l, along), b = l + along * dot(q - l, along);
        for (const auto& [from, to] : {std::pair<Dot, Dot>{p, a}, {q, b}}) {
            const Dot way = to - from;
            if (size(way) > 1.5) s.line(pen, from + unit(way) * 1, to + unit(way) * 2);
        }
        if (dot(b - a, along) < 0) std::swap(a, b);
        const double length = dot(b - a, along), t = dot(l - a, along);
        const bool inside = length >= 3 * kArrow;
        const double tail = inside ? 0 : 2 * kArrow;
        const double from = std::min(-tail, t < 0 ? t - w / 2 : 0.), to = std::max(length + tail, t > length ? t + w / 2 : length);
        s.line(pen, a + along * from, a + along * to);
        grip = {a + along * from, a + along * to};
        s.arrow(pen, a, along * (inside ? -1. : 1.));
        s.arrow(pen, b, along * (inside ? 1. : -1.));
        double angle = std::atan2(along.y, along.x) * 180 / kPi; // readable from below and from the right
        if (angle <= -90 + 1e-6) angle += 180;
        if (angle > 90 + 1e-6) angle -= 180;
        const Dot up{-std::sin(angle * kPi / 180), std::cos(angle * kPi / 180)};
        s.text(pen, l + up * 1, m.text, kText, angle);
        const Dot middle = l + up * (1 + kText / 2);
        const double c = std::abs(std::cos(angle * kPi / 180)), n = std::abs(std::sin(angle * kPi / 180));
        const Dot reach{(w * c + kText * n) / 2 + 1, (w * n + kText * c) / 2 + 1};
        box.min = middle - reach;
        box.max = middle + reach;
        return;
    }
    if (m.kind == Measure::Round) {
        const Dot c = at + m.c * k, dir = unit(l - c), edge = c + dir * (m.r * k);
        const bool outside = size(l - c) > m.r * k;
        const double way = l.x >= c.x ? 1 : -1;
        s.line(pen, outside ? edge : c, outside ? l : edge);
        grip = {outside ? edge : c, outside ? l : edge};
        s.arrow(pen, edge, dir * (outside ? -1. : 1.));
        s.line(pen, l, l + Dot{way * (w + 2), 0});
        s.text(pen, l + Dot{way * (w / 2 + 1), 1}, m.text);
        box.min = l + Dot{way > 0 ? 0 : -(w + 2), -1};
        box.max = l + Dot{way > 0 ? w + 2 : 0, kText + 2};
        return;
    }
    const Dot c = at + m.c * k;
    const double r = std::max(size(l - c), 4.);
    s.arc(pen, c, r, m.from, m.sweep);
    for (int i = 0; i <= 12; ++i) grip.push_back(polar(c, r, m.from + m.sweep * i / 12));
    for (int i = 0; i < 2; ++i) {
        const double angle = m.from + (i ? m.sweep : 0), end = m.reach[i] * k;
        if (r > end) s.line(pen, polar(c, end + 1, angle), polar(c, r + 2, angle));
        s.arrow(pen, polar(c, r, angle), left(polar({}, 1, angle)) * (i ? 1. : -1.));
    }
    const Dot t = c + unit(l - c) * (r + 1 + w / 3);
    s.text(pen, t - Dot{0, kText / 2}, m.text);
    box.min = t - Dot{w / 2 + 1, kText / 2 + 1};
    box.max = t + Dot{w / 2 + 1, kText / 2 + 1};
}

// The sign of the projection method: a cone from its side and from its end
void drawMethod(Sheet& s, bool first, double x, double y) {
    const double ends = x + (first ? 5 : -5), body = x + (first ? -5 : 5), big = 2.6, small = 1.3, half = 3;
    s.arc(Pen::Frame, {ends, y}, big, 0, 2 * kPi);
    s.arc(Pen::Frame, {ends, y}, small, 0, 2 * kPi);
    PlotLine cone;
    cone.pen = Pen::Frame;
    cone.points = {{body - half, y - small}, {body + half, y - big}, {body + half, y + big}, {body - half, y + small}, {body - half, y - small}};
    s.out.lines.push_back(std::move(cone));
    s.line(Pen::Centre, {body - half - 1, y}, {body + half + 1, y});
    s.line(Pen::Centre, {ends - big - 0.8, y}, {ends + big + 0.8, y});
    s.line(Pen::Centre, {ends, y - big - 0.8}, {ends, y + big + 0.8});
}

void drawFrame(Sheet& s, const Drawing& d, double scale) {
    const Dot p = d.size(), a{kBinding, kMargin}, b{p.x - kMargin, p.y - kMargin};
    const auto rectangle = [&](Pen pen, Dot from, Dot to) {
        PlotLine l;
        l.pen = pen;
        l.points = {from, {to.x, from.y}, to, {from.x, to.y}, from};
        s.out.lines.push_back(std::move(l));
    };
    rectangle(Pen::Border, a, b);
    const Block block = blockOf(d, blockWidth(d));
    if (block.cells.empty()) return;
    const Dot at{b.x - blockWidth(d), a.y};
    for (const auto& c : block.cells) {
        const std::string key = c.field->key, value = key == "scale" ? scaleName(scale) : key == "paper" ? d.paper : key == "units" ? "mm" : d.word(key);
        const Dot from = at + Dot{c.x, c.y}, to = from + Dot{c.w, c.h};
        if (c.x > 1e-6) s.line(Pen::Frame, from, {from.x, to.y}); // each one draws the lines to its left and below it
        if (c.y > 1e-6) s.line(Pen::Frame, from, {to.x, from.y});
        const auto fits = [&](const std::string& t, double most) { return std::min(most, most * (c.w - 2.4) / std::max(1., 1.3 * width(t, most))); };
        s.text(Pen::Frame, {from.x + 1.2, to.y - 2.8}, c.field->label, fits(c.field->label, 1.8), 0, 0);
        if (key == "projection") drawMethod(s, d.firstAngle, from.x + c.w / 2, from.y + (c.h - 2) / 2);
        else if (!value.empty()) {
            const double high = fits(value, key == "title" || key == "owner" || key == "number" ? 4.5 : 3.5);
            s.text(Pen::Frame, {from.x + 1.2, from.y + (c.h - 2.8 - high) / 2}, value, high, 0, 0);
        }
    }
    rectangle(Pen::Border, at, {b.x, a.y + block.height});
}

FlatEdge extent(char which, Dot half) { // the whole width or height as an edge
    FlatEdge e;
    e.kind = FlatEdge::Straight;
    if (which == 'w') { e.a = {-half.x, -half.y}; e.b = {half.x, -half.y}; }
    else { e.a = {-half.x, -half.y}; e.b = {-half.x, half.y}; }
    return e;
}
} // namespace

// ---- the drawing itself --------------------------------------------------------------------

// Those that can be typed or taken away are in ui/DrawingUi.kt too.
const std::vector<BlockField>& blockFields() {
    static const std::vector<BlockField> all = {
        {"owner", "Legal owner", true}, {"number", "Identification number", true}, {"revision", "Rev.", false, false, 10}, {"date", "Date of issue", true, false, 22},
        {"page", "Sheet", true, false, 13}, {"language", "Lang.", false, false, 11}, {"title", "Title", true}, {"subtitle", "Supplementary title"},
        {"department", "Responsible department", false, false, 38}, {"reference", "Technical reference", false, false, 38}, {"author", "Created by", true}, {"approved", "Approved by", true},
        {"type", "Document type", true, false, 40}, {"class", "Classification", false, false, 34}, {"status", "Document status", false, false, 34}, {"paper", "Paper size", false, true, 18},
        {"material", "Material", false, false, 40}, {"tolerance", "General tolerances", false, false, 40}, {"surface", "Surface texture", false, false, 30}, {"mass", "Mass", false, false, 20},
        {"units", "Units", false, true, 14}, {"scale", "Scale", false, true, 18}, {"projection", "Projection", false, true, 28}};
    return all;
}
const BlockField* blockField(const std::string& key) { for (const auto& f : blockFields()) if (key == f.key) return &f; return nullptr; }
std::vector<std::string> Drawing::standardBlock() {
    std::vector<std::string> out;
    for (const auto& f : blockFields()) if (f.needed) out.push_back(f.key);
    for (const char* f : {"material", "scale", "projection"}) out.push_back(f);
    return out;
}
bool Drawing::readBlock(const std::string& key, const std::string& rest) {
    if (key == "block") {
        block.clear();
        std::istringstream in(rest);
        for (std::string f; in >> f;) if (blockField(f) && !shows(f)) block.push_back(f);
        return true;
    }
    const auto* f = blockField(key);
    if (!f || f->made) return false;
    if (rest.empty()) words.erase(key); else words[key] = rest;
    return true;
}

Drawing Drawing::standard(const std::string& title) {
    Drawing d;
    d.block = standardBlock();
    d.words = {{"title", title}, {"page", "1/1"}, {"type", "Part drawing"}};
    for (Side s : {Side::Front, Side::Top, Side::Left, Side::Iso}) { DrawingView v; v.side = s; d.views.push_back(v); }
    d.setOverall(true);
    return d;
}
Dot Drawing::size() const {
    static const struct { const char* name; double w, h; } sizes[] = {{"A4", 210, 297}, {"A3", 297, 420}, {"A2", 420, 594}, {"A1", 594, 841}, {"Letter", 215.9, 279.4}};
    Dot s{210, 297};
    for (const auto& p : sizes) if (paper == p.name) s = {p.w, p.h};
    return landscape ? Dot{s.y, s.x} : s;
}
const DrawingView* Drawing::view(Side s) const { for (const auto& v : views) if (v.side == s) return &v; return nullptr; }
int Drawing::nextId() const { int n = 0; for (const auto& d : dimensions) n = std::max(n, d.id); return n + 1; }
bool Drawing::overall() const { return std::any_of(dimensions.begin(), dimensions.end(), [](const DrawingDimension& d) { return d.a.name[0] == 'w' || d.a.name[0] == 'h'; }); }
void Drawing::setOverall(bool on) {
    dimensions.erase(std::remove_if(dimensions.begin(), dimensions.end(), [](const DrawingDimension& d) { return d.a.name[0] == 'w' || d.a.name[0] == 'h'; }), dimensions.end());
    if (!on) return;
    const auto add = [this](Side s, const char* name) {
        if (!view(s)) return false;
        DrawingDimension d;
        d.id = nextId();
        d.side = s;
        d.a.name = name;
        if (name[0] == 'w') { d.within.y = -1; d.beyond.y = -9; } else { d.within.x = -1; d.beyond.x = -8; }
        dimensions.push_back(d);
        return true;
    };
    add(Side::Front, "w:") || add(Side::Back, "w:") || add(Side::Top, "w:") || add(Side::Bottom, "w:");
    add(Side::Front, "h:") || add(Side::Left, "h:") || add(Side::Right, "h:") || add(Side::Back, "h:");
    add(Side::Top, "h:") || add(Side::Bottom, "h:") || add(Side::Left, "w:") || add(Side::Right, "w:");
}

std::string Drawing::text() const {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o.precision(12);
    o << "paper " << paper << "\nsheet " << landscape << ' ' << firstAngle << ' ' << hidden << ' ' << tangent << ' ' << scale << '\n';
    for (const auto& f : blockFields()) if (const std::string t = word(f.key); !t.empty()) o << f.key << ' ' << t << '\n';
    o << "block ";
    for (const auto& f : block) o << f << ' ';
    o << '\n';
    for (const auto& v : views) o << "view " << int(v.side) << ' ' << v.moved.x << ' ' << v.moved.y << '\n';
    const auto item = [&](const Item& i) { o << ' ' << (i.name.empty() ? "-" : i.name) << ' ' << i.near.X() << ' ' << i.near.Y() << ' ' << i.near.Z(); };
    for (const auto& d : dimensions) {
        o << "dimension " << d.id << ' ' << int(d.side) << ' ' << d.within.x << ' ' << d.within.y << ' ' << d.beyond.x << ' ' << d.beyond.y;
        item(d.a);
        item(d.b);
        o << '\n';
    }
    return o.str();
}
bool Drawing::read(const std::string& text, Drawing& out) {
    Drawing d;
    d.views.clear();
    d.block = {"title", "author", "date", "material", "scale", "projection", "paper", "units"}; // of older files
    std::istringstream lines(text);
    const auto good = [](double v) { return std::abs(v) < 1e6; }; // also false for nan
    for (std::string line; std::getline(lines, line);) {
        const size_t space = line.find(' ');
        if (space == std::string::npos) return false;
        const std::string key = line.substr(0, space), rest = line.substr(space + 1);
        std::istringstream in(rest);
        in.imbue(std::locale::classic());
        const auto side = [&](Side& s) { int n = -1; in >> n; s = Side(std::clamp(n, 0, int(Side::Count) - 1)); return bool(in) && n == int(s); };
        if (key == "paper") d.paper = rest.substr(0, 10);
        else if (key == "sheet") { if (!(in >> d.landscape >> d.firstAngle >> d.hidden >> d.tangent >> d.scale) || !good(d.scale) || d.scale < 0) return false; }
        else if (d.readBlock(key, rest)) continue;
        else if (key == "view") {
            DrawingView v;
            if (!side(v.side) || !(in >> v.moved.x >> v.moved.y) || !good(v.moved.x) || !good(v.moved.y) || d.view(v.side)) return false;
            d.views.push_back(v);
        } else if (key == "dimension") {
            DrawingDimension m;
            const auto item = [&](Item& i) {
                double x = 0, y = 0, z = 0;
                in >> i.name >> x >> y >> z;
                if (!in || !good(x) || !good(y) || !good(z)) return false;
                if (i.name == "-") i.name.clear();
                i.near = gp_Pnt(x, y, z);
                return i.name.empty() || (i.name.size() >= 2 && i.name[1] == ':' && (i.name[0] == 'e' || i.name[0] == 'w' || i.name[0] == 'h'));
            };
            if (!(in >> m.id) || !side(m.side) || !(in >> m.within.x >> m.within.y >> m.beyond.x >> m.beyond.y)) return false;
            for (double v : {m.within.x, m.within.y, m.beyond.x, m.beyond.y}) if (!good(v)) return false;
            if (!item(m.a) || !item(m.b) || m.a.name.empty() || d.dimensions.size() >= 2000) return false;
            d.dimensions.push_back(std::move(m));
        } // lines of later versions are left out
    }
    if (d.views.empty()) return false;
    out = std::move(d);
    return true;
}

// ---- plot ------------------------------------------------------------------------------------

double scaleOf(const Drawing& d, const Projector& p) { return layout(d, p).scale; }
Dot placeOf(const Drawing& d, const Projector& p, Side s) { return layout(d, p).at[size_t(s)]; }

Plot plot(const Drawing& d, const Projector& p, const Chosen& chosen) {
    Plot out;
    out.size = d.size();
    const Layout l = layout(d, p);
    const double k = out.scale = l.scale;
    Sheet s{out};
    drawFrame(s, d, k);
    for (const auto& v : d.views) {
        const auto& r = p.side(v.side);
        const Dot at = l.at[size_t(v.side)];
        for (const auto& line : r.lines) {
            if ((line.pen == Pen::Hidden && (!d.hidden || v.side == Side::Iso)) || (line.pen == Pen::Tangent && !d.tangent)) continue;
            PlotLine q = line;
            for (Dot& x : q.points) x = at + x * k;
            q.c = at + q.c * k;
            q.r *= k;
            out.lines.push_back(std::move(q));
        }
        if (v.side != Side::Iso) {
            for (const auto& c : d.hidden ? r.circles : r.seenCircles) {
                const Dot m = at + c.c * k;
                const double reach = c.r * k + 2.5;
                s.line(Pen::Centre, m - Dot{reach, 0}, m + Dot{reach, 0});
                s.line(Pen::Centre, m - Dot{0, reach}, m + Dot{0, reach});
            }
            for (const auto& a : d.hidden ? r.axes : r.seenAxes) { const Dot e = unit(a.b - a.a) * 2.5; s.line(Pen::Centre, at + a.a * k - e, at + a.b * k + e); }
        }
        const Dot half = r.half * k;
        if (chosen.view == int(v.side)) {
            PlotLine box;
            box.pen = Pen::Picked;
            const Dot h = half + Dot{3, 3};
            box.points = {at - h, at + Dot{h.x, -h.y}, at + h, at + Dot{-h.x, h.y}, at - h};
            out.lines.push_back(std::move(box));
        }
        PlotBox box;
        box.id = int(v.side);
        box.min = at - half;
        box.max = at + half;
        out.boxes.push_back(box);
    }
    for (const auto& [side, edge] : chosen.edges) {
        const auto& r = p.side(side);
        if (edge < 0 || size_t(edge) >= r.edges.size() || !d.view(side)) continue;
        PlotLine q;
        q.pen = Pen::Picked;
        for (const Dot& x : r.edges[size_t(edge)].points) q.points.push_back(l.at[size_t(side)] + x * k);
        out.lines.push_back(std::move(q));
    }
    std::vector<PlotBox> lines;
    for (const auto& m : d.dimensions) {
        if (!d.view(m.side)) continue;
        std::vector<Dot> grip;
        const auto& r = p.side(m.side);
        const Dot at = l.at[size_t(m.side)], label = labelOf(m, r.half * k);
        PlotBox box;
        box.dimension = true;
        box.id = m.id;
        Measure size;
        if (m.a.name[0] == 'e') {
            const int a = p.find(m.a), b = m.b.name.empty() ? -2 : p.find(m.b);
            if (a >= 0 && b != -1) size = measured(&r.edges[size_t(a)], b >= 0 ? &r.edges[size_t(b)] : nullptr, label * (1 / k));
        } else {
            const FlatEdge e = extent(m.a.name[0], r.half);
            size = measured(&e, nullptr, label * (1 / k));
        }
        if (size.kind == Measure::None) { // its edges are gone: say so in place of a wrong number
            s.text(Pen::Lost, at + label, "?", 5);
            box.min = at + label - Dot{3, 2};
            box.max = at + label + Dot{3, 6};
        } else drawDimension(s, size, at, k, at + label, chosen.dimension == m.id ? Pen::Picked : Pen::Dimension, box, grip);
        out.boxes.push_back(box);
        for (size_t i = 1; i < grip.size(); ++i) { // in short pieces, because they can be slanted
            const Dot a = grip[i - 1], way = grip[i] - a;
            const int n = std::clamp(int(std::hypot(way.x, way.y) / 3) + 1, 1, 300);
            for (int j = 0; j < n; ++j) {
                const Dot b = a + way * (double(j) / n), e = a + way * (double(j + 1) / n);
                PlotBox piece;
                piece.dimension = piece.line = true;
                piece.id = m.id;
                piece.min = {std::min(b.x, e.x), std::min(b.y, e.y)};
                piece.max = {std::max(b.x, e.x), std::max(b.y, e.y)};
                lines.push_back(piece);
            }
        }
    }
    out.boxes.insert(out.boxes.end(), lines.begin(), lines.end());
    return out;
}

void moveView(Drawing& d, Side side, Dot by) {
    const auto* front = d.view(Side::Front);
    for (auto& v : d.views) if (v.side == side) {
        v.moved = v.moved + by;
        if (!front || side == Side::Front || side == Side::Iso) continue;
        const bool above = side == Side::Top || side == Side::Bottom;
        double &mine = above ? v.moved.x : v.moved.y;
        const double line = above ? front->moved.x : front->moved.y;
        if (std::abs(mine - line) < 2) mine = line;
    }
}
std::vector<Dot> outline(const Drawing& d, const Projector& p, Side side, int edge) {
    std::vector<Dot> out;
    const auto& r = p.side(side);
    if (edge < 0 || size_t(edge) >= r.edges.size() || !d.view(side)) return out;
    const Layout l = layout(d, p);
    for (const Dot& x : r.edges[size_t(edge)].points) out.push_back(l.at[size_t(side)] + x * l.scale);
    return out;
}

bool edgeAt(const Drawing& d, const Projector& p, Dot at, double reach, Side& side, int& edge) {
    const Layout l = layout(d, p);
    double best = reach;
    bool found = false;
    for (const auto& v : d.views) {
        if (v.side == Side::Iso) continue;
        const auto& r = p.side(v.side);
        const Dot q = (at - l.at[size_t(v.side)]) * (1 / l.scale);
        if (std::abs(q.x) > r.half.x + reach / l.scale || std::abs(q.y) > r.half.y + reach / l.scale) continue;
        const auto onPaper = [&](Dot x) { // with hidden edges off there is nothing to tap where none is drawn
            return d.hidden || std::any_of(r.lines.begin(), r.lines.end(), [&](const PlotLine& w) {
                if (w.pen == Pen::Hidden || (w.pen == Pen::Tangent && !d.tangent)) return false;
                for (size_t j = 1; j < w.points.size(); ++j) {
                    const Dot a = w.points[j - 1], ab = w.points[j] - a;
                    const double n = dot(ab, ab), t = n > 0 ? std::clamp(dot(x - a, ab) / n, 0., 1.) : 0;
                    if (size(x - a - ab * t) < 0.1) return true;
                }
                return false;
            });
        };
        for (size_t i = 0; i < r.edges.size(); ++i) {
            const auto& e = r.edges[i];
            if (e.kind == FlatEdge::Other) continue;
            for (size_t k = 1; k < e.points.size(); ++k) {
                const Dot a = e.points[k - 1], ab = e.points[k] - a;
                const double n = dot(ab, ab), t = n > 0 ? std::clamp(dot(q - a, ab) / n, 0., 1.) : 0;
                // What is seen from its side comes after what is seen as it is.
                const double far = size(q - a - ab * t) * l.scale + (e.across ? 0.01 : 0);
                if (far < best && onPaper(a + ab * t)) { best = far; side = v.side; edge = int(i); found = true; }
            }
        }
    }
    return found;
}

std::string measure(const Drawing& d, const Projector& p, Side side, const std::vector<int>& edges, Dot at, DrawingDimension& out) {
    const auto& r = p.side(side);
    if (edges.empty() || edges.size() > 2 || !d.view(side)) return "Tap an edge first.";
    if (side == Side::Iso) return "This view is not suited for dimensions.";
    for (int e : edges) if (e < 0 || size_t(e) >= r.edges.size()) return "Tap an edge first.";
    const Layout l = layout(d, p);
    const Dot label = at - l.at[size_t(side)];
    const Measure m = measured(&r.edges[size_t(edges[0])], edges.size() > 1 ? &r.edges[size_t(edges[1])] : nullptr, label * (1 / l.scale));
    if (m.kind == Measure::None) return m.error;
    out = {};
    out.id = d.nextId();
    out.side = side;
    out.a = p.item(edges[0]);
    if (edges.size() > 1) out.b = p.item(edges[1]);
    setLabel(out, label, r.half * l.scale);
    return {};
}
void moveLabel(const Drawing& d, const Projector& p, DrawingDimension& m, Dot by) {
    const Dot half = p.side(m.side).half * scaleOf(d, p);
    setLabel(m, labelOf(m, half) + by, half);
}

// ---- DXF -----------------------------------------------------------------------------------------

// Release 12, which every program reads
std::string dxf(const Plot& plot) {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o.precision(10);
    const auto pair = [&](int code, const auto& value) { o << code << '\n' << value << '\n'; };
    static const struct { const char* name; int colour; const char* type; } layers[] = {
        {"VISIBLE", 7, "CONTINUOUS"}, {"HIDDEN", 8, "HIDDEN"}, {"TANGENT", 9, "CONTINUOUS"}, {"CENTER", 1, "CENTER"}, {"DIMENSION", 3, "CONTINUOUS"}, {"FRAME", 7, "CONTINUOUS"}, {"BORDER", 7, "CONTINUOUS"}};
    pair(0, "SECTION"); pair(2, "HEADER"); pair(9, "$ACADVER"); pair(1, "AC1009");
    pair(9, "$EXTMIN"); pair(10, 0); pair(20, 0); pair(9, "$EXTMAX"); pair(10, plot.size.x); pair(20, plot.size.y); pair(0, "ENDSEC");
    pair(0, "SECTION"); pair(2, "TABLES");
    pair(0, "TABLE"); pair(2, "LTYPE"); pair(70, 3);
    const auto type = [&](const char* name, const char* about, const std::vector<double>& dashes) {
        pair(0, "LTYPE"); pair(2, name); pair(70, 0); pair(3, about); pair(72, 65); pair(73, dashes.size());
        double all = 0;
        for (double d : dashes) all += std::abs(d);
        pair(40, all);
        for (double d : dashes) pair(49, d);
    };
    type("CONTINUOUS", "Solid line", {});
    type("HIDDEN", "Hidden __ __ __", {3, -1.5});
    type("CENTER", "Center ____ _ ____", {8, -1.5, 1.5, -1.5});
    pair(0, "ENDTAB"); pair(0, "TABLE"); pair(2, "LAYER"); pair(70, std::size(layers));
    for (const auto& l : layers) { pair(0, "LAYER"); pair(2, l.name); pair(70, 0); pair(62, l.colour); pair(6, l.type); }
    pair(0, "ENDTAB"); pair(0, "ENDSEC"); pair(0, "SECTION"); pair(2, "ENTITIES");
    const auto start = [&](const char* what, Pen pen) { pair(0, what); pair(8, layers[std::min(size_t(pen), pen == Pen::Lost ? size_t(Pen::Dimension) : std::size(layers) - 1)].name); };
    const auto at = [&](Dot p, int code = 10) { pair(code, p.x); pair(code + 10, p.y); };
    for (const auto& l : plot.lines) {
        if (l.pen == Pen::Picked) continue;
        if (l.filled && l.points.size() >= 3) { start("SOLID", l.pen); at(l.points[0]); at(l.points[1], 11); at(l.points[2], 12); at(l.points[2], 13); }
        else if (l.r > 0 && l.sweep >= 2 * kPi - 1e-9) { start("CIRCLE", l.pen); at(l.c); pair(40, l.r); }
        else if (l.r > 0) { start("ARC", l.pen); at(l.c); pair(40, l.r); pair(50, l.from * 180 / kPi); pair(51, (l.from + l.sweep) * 180 / kPi); }
        else if (l.points.size() == 2) { start("LINE", l.pen); at(l.points[0]); at(l.points[1], 11); }
        else if (l.points.size() > 2) {
            start("POLYLINE", l.pen); pair(66, 1); pair(10, 0); pair(20, 0); pair(70, 0);
            for (Dot p : l.points) { start("VERTEX", l.pen); at(p); }
            start("SEQEND", l.pen);
        }
    }
    for (const auto& t : plot.texts) {
        std::string s; // characters beyond ASCII as this version of the format writes them
        for (size_t i = 0; i < t.text.size();) {
            const auto c = static_cast<unsigned char>(t.text[i]);
            const size_t n = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : c >> 3 == 30 ? 4 : 0;
            if (n == 1) s += c < 32 ? ' ' : char(c);
            if (n <= 1) { ++i; continue; }
            unsigned code = c & (0xFFu >> (n + 1));
            size_t k = 1;
            for (; k < n && i + k < t.text.size() && (t.text[i + k] & 0xC0) == 0x80; ++k) code = code << 6 | (t.text[i + k] & 0x3F);
            if (k == n) {
                char b[16];
                if (code == 0xD8) s += "%%c";
                else if (code == 0xB0) s += "%%d";
                else { std::snprintf(b, sizeof b, "\\U+%04X", code); s += b; }
            }
            i += k;
        }
        start("TEXT", t.pen);
        at(t.at); pair(40, t.height); pair(1, s); pair(50, t.angle); pair(72, t.align);
        if (t.align) at(t.at, 11);
    }
    pair(0, "ENDSEC"); pair(0, "EOF");
    return o.str();
}

} // namespace tabcad
