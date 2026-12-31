#include "art/drawing.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <span>

#include "io/byte_reader.h"
#include "io/number.h"

namespace rerun::art {
namespace {

[[noreturn]] void fail(const std::string& why) { throw FormatError("drawing: " + why); }

Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y}; }
Vec operator*(Vec a, float by) { return {a.x * by, a.y * by}; }
float length(Vec a) { return std::sqrt(a.x * a.x + a.y * a.y); }

// ---------------------------------------------------------------- numbers and words

class Words {
public:
    explicit Words(std::string_view text) : left_(text) {}
    bool done() {
        while (!left_.empty() && (static_cast<uint8_t>(left_[0]) <= ' ' || left_[0] == ',')) left_.remove_prefix(1);
        return left_.empty();
    }
    char next() { return done() ? '\0' : left_[0]; }
    char take() {
        const char c = next();
        left_.remove_prefix(1);
        return c;
    }
    bool number() {
        const char c = next();
        return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
    }
    float value() {
        if (done()) fail("a number is missing at the end");
        if (left_[0] == '+') left_.remove_prefix(1);
        float out = 0;
        const auto [end, error] = readFloat(left_.data(), left_.data() + left_.size(), out);
        if (error != std::errc()) fail("not a number: " + std::string(left_.substr(0, 20)));
        left_.remove_prefix(static_cast<size_t>(end - left_.data()));
        return out;
    }
    float flag() {  // of an arc: may stand without a space before the next one
        const char c = take();
        if (c != '0' && c != '1') fail("an arc's flag is 0 or 1");
        return c == '1' ? 1.0f : 0.0f;
    }
    std::string_view name() {
        done();
        size_t n = 0;
        while (n < left_.size() && std::isalpha(static_cast<uint8_t>(left_[n]))) n++;
        const std::string_view out = left_.substr(0, n);
        left_.remove_prefix(n);
        return out;
    }

private:
    std::string_view left_;
};

float numberOf(std::string_view text) {
    Words words(text);
    const float out = words.value();
    if (words.next() == '%') return out / 100;
    return out;
}

// An arc as curves (SVG 1.1, F.6)
void arc(Path& out, Vec from, float rx, float ry, float turn, bool large, bool sweep, Vec to) {
    rx = std::abs(rx), ry = std::abs(ry);
    if (rx < 1e-6f || ry < 1e-6f) return out.steps.push_back({Path::Kind::Line, {}, {}, to});
    const float angle = turn * std::numbers::pi_v<float> / 180, c = std::cos(angle), s = std::sin(angle);
    const Vec half = (from - to) * 0.5f, p{c * half.x + s * half.y, -s * half.x + c * half.y};
    const float over = p.x * p.x / (rx * rx) + p.y * p.y / (ry * ry);
    if (over > 1) rx *= std::sqrt(over), ry *= std::sqrt(over);
    const float under = rx * rx * p.y * p.y + ry * ry * p.x * p.x;
    const float root = under > 0 ? std::sqrt(std::max(0.0f, (rx * rx * ry * ry - under) / under)) * (large == sweep ? -1.0f : 1.0f) : 0;
    const Vec m{root * rx * p.y / ry, -root * ry * p.x / rx}, middle{c * m.x - s * m.y + (from.x + to.x) / 2, s * m.x + c * m.y + (from.y + to.y) / 2};
    const float start = std::atan2((p.y - m.y) / ry, (p.x - m.x) / rx);
    float way = std::atan2((-p.y - m.y) / ry, (-p.x - m.x) / rx) - start;
    constexpr float kTurn = 2 * std::numbers::pi_v<float>;
    if (sweep && way < 0) way += kTurn;
    if (!sweep && way > 0) way -= kTurn;
    const int parts = std::max(1, static_cast<int>(std::ceil(std::abs(way) / (kTurn / 4) - 0.001f)));
    const float each = way / static_cast<float>(parts), reach = 4.0f / 3 * std::tan(each / 4);
    const auto at = [&](float x, float y) { return Vec{middle.x + c * rx * x - s * ry * y, middle.y + s * rx * x + c * ry * y}; };
    for (int i = 0; i < parts; i++) {
        const float a = start + each * static_cast<float>(i), b = a + each;
        out.steps.push_back({Path::Kind::Curve, at(std::cos(a) - reach * std::sin(a), std::sin(a) + reach * std::cos(a)), at(std::cos(b) + reach * std::sin(b), std::sin(b) - reach * std::cos(b)),
                             i + 1 == parts ? to : at(std::cos(b), std::sin(b))});
    }
}

// ---------------------------------------------------------------- the file

struct Node {
    std::string name;
    std::map<std::string, std::string, std::less<>> attributes;
    std::vector<Node> children;
    std::string_view get(std::string_view key) const {
        const auto found = attributes.find(key);
        return found == attributes.end() ? std::string_view() : std::string_view(found->second);
    }
    float number(std::string_view key, float usual = 0) const { return get(key).empty() ? usual : numberOf(get(key)); }
};

class Xml {
public:
    explicit Xml(std::string_view text) : text_(text) {}
    Node root() {
        for (Node node; element(node);)
            if (node.name == "svg") return node;
        fail("there is no svg in it");
    }

private:
    void skipTo(std::string_view end) {
        const size_t at = text_.find(end, at_);
        if (at == std::string_view::npos) fail("no end of what begins at " + std::to_string(at_));
        at_ = at + end.size();
    }
    void space() {
        while (at_ < text_.size() && static_cast<uint8_t>(text_[at_]) <= ' ') at_++;
    }
    std::string word() {
        const size_t from = at_;
        while (at_ < text_.size() && (std::isalnum(static_cast<uint8_t>(text_[at_])) || std::string_view(":-_.").find(text_[at_]) != std::string_view::npos)) at_++;
        if (at_ == from) fail("a name is missing at " + std::to_string(at_));
        return std::string(text_.substr(from, at_ - from));
    }
    // The next element with everything in it; false: the one around it ends here, or the file
    bool element(Node& out) {
        while (true) {
            at_ = text_.find('<', at_);
            if (at_ == std::string_view::npos) return at_ = text_.size(), false;
            if (text_.substr(at_).starts_with("<!--")) skipTo("-->");
            else if (text_.substr(at_).starts_with("<?") || text_.substr(at_).starts_with("<!")) skipTo(">");
            else break;
        }
        if (text_.substr(at_).starts_with("</")) return skipTo(">"), false;
        at_++;
        out = {word(), {}, {}};
        while (true) {
            space();
            if (at_ >= text_.size()) fail("the file ends in " + out.name);
            if (text_[at_] == '/') return skipTo(">"), true;
            if (text_[at_] == '>') break;
            const std::string key = word();
            space();
            if (at_ >= text_.size() || text_[at_++] != '=') fail("no value for " + key);
            space();
            const char quote = at_ < text_.size() ? text_[at_++] : '\0';
            const size_t end = text_.find(quote, at_);
            if ((quote != '"' && quote != '\'') || end == std::string_view::npos) fail("no value for " + key);
            out.attributes[key] = std::string(text_.substr(at_, end - at_));
            at_ = end + 1;
        }
        at_++;
        for (Node child; element(child);) out.children.push_back(std::move(child));
        return true;
    }

    std::string_view text_;
    size_t at_ = 0;
};

std::array<float, 4> colourOf(std::string_view text) {
    const auto digit = [&](char c) {
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0) fail("not a colour: " + std::string(text));
        return static_cast<float>(v);
    };
    if (text.size() == 7 && text[0] == '#') return {(digit(text[1]) * 16 + digit(text[2])) / 255, (digit(text[3]) * 16 + digit(text[4])) / 255, (digit(text[5]) * 16 + digit(text[6])) / 255, 1};
    if (text.size() == 4 && text[0] == '#') return {digit(text[1]) / 15, digit(text[2]) / 15, digit(text[3]) / 15, 1};
    if (text == "black") return {0, 0, 0, 1};
    if (text == "white") return {1, 1, 1, 1};
    fail("not a colour: " + std::string(text));
}

Matrix matrixOf(std::string_view text) {
    Matrix out;
    Words words(text);
    while (!words.done()) {
        const std::string_view what = words.name();
        if (words.take() != '(') fail("not a transform: " + std::string(text));
        std::vector<float> v;
        while (words.number()) v.push_back(words.value());
        if (words.take() != ')') fail("not a transform: " + std::string(text));
        const auto at = [&](size_t i, float usual) { return i < v.size() ? v[i] : usual; };
        if (what == "translate") out = out * Matrix{1, 0, 0, 1, at(0, 0), at(1, 0)};
        else if (what == "scale") out = out * Matrix{at(0, 1), 0, 0, at(1, at(0, 1)), 0, 0};
        else if (what == "rotate") {
            const float a = at(0, 0) * std::numbers::pi_v<float> / 180, c = std::cos(a), s = std::sin(a);
            out = out * Matrix{1, 0, 0, 1, at(1, 0), at(2, 0)} * Matrix{c, s, -s, c, 0, 0} * Matrix{1, 0, 0, 1, -at(1, 0), -at(2, 0)};
        } else if (what == "skewX") out = out * Matrix{1, 0, std::tan(at(0, 0) * std::numbers::pi_v<float> / 180), 1, 0, 0};
        else if (what == "skewY") out = out * Matrix{1, std::tan(at(0, 0) * std::numbers::pi_v<float> / 180), 0, 1, 0, 0};
        else if (what == "matrix" && v.size() == 6) out = out * Matrix{v[0], v[1], v[2], v[3], v[4], v[5]};
        else fail("not a transform: " + std::string(text));
    }
    return out;
}

Matrix inverse(const Matrix& m) {
    const float det = m.a * m.d - m.b * m.c;
    if (std::abs(det) < 1e-12f) fail("something is flat");
    return {m.d / det, -m.b / det, -m.c / det, m.a / det, (m.c * m.f - m.d * m.e) / det, (m.b * m.e - m.a * m.f) / det};
}

struct Bounds {
    float left = 1e30f, top = 1e30f, right = -1e30f, bottom = -1e30f;
    void take(Vec v) { left = std::min(left, v.x), top = std::min(top, v.y), right = std::max(right, v.x), bottom = std::max(bottom, v.y); }
};

class Reader {
public:
    Drawing read(std::string_view svg) {
        const Node root = Xml(svg).root();
        Words box(root.get("viewBox"));
        if (box.done()) fail("there is no viewBox");
        out_.left = box.value(), out_.top = box.value(), out_.width = box.value(), out_.height = box.value();
        if (!(out_.width > 0) || !(out_.height > 0)) fail("the viewBox is empty");
        remember(root);
        State state;
        for (const Node& child : root.children) take(child, take(root, state, false));
        return std::move(out_);
    }

private:
    struct State {
        Matrix place;
        std::string fill = "#000000", line = "none";
        float wide = 1, opacity = 1, fillOpacity = 1, lineOpacity = 1;
        bool evenOdd = false, pointed = false;
        Piece::End end = Piece::End::Flat;
        std::vector<std::shared_ptr<Path>> clip;
    };

    void remember(const Node& node) {
        if (!node.get("id").empty()) known_[std::string(node.get("id"))] = &node;
        for (const Node& child : node.children) remember(child);
    }
    const Node& named(std::string_view link) const {
        if (link.starts_with("url(")) link = link.substr(4, link.size() - 5);
        const auto found = link.starts_with('#') ? known_.find(std::string(link.substr(1))) : known_.end();
        if (found == known_.end()) fail("nothing has the name " + std::string(link));
        return *found->second;
    }

    void set(State& s, std::string_view key, std::string_view value) {
        if (key == "fill") s.fill = value;
        else if (key == "stroke") s.line = value;
        else if (key == "stroke-width") s.wide = numberOf(value);
        else if (key == "opacity") s.opacity *= numberOf(value);
        else if (key == "fill-opacity") s.fillOpacity = numberOf(value);
        else if (key == "stroke-opacity") s.lineOpacity = numberOf(value);
        else if (key == "fill-rule") s.evenOdd = value == "evenodd";
        else if (key == "stroke-linejoin") s.pointed = value == "miter";
        else if (key == "stroke-linecap") s.end = value == "round" ? Piece::End::Round : value == "square" ? Piece::End::Square : Piece::End::Flat;
        else if (key == "clip-path") clip(s, named(value));
        else fail("not known: " + std::string(key));
    }

    static bool shapes(std::string_view key) {
        for (const char* one : {"id", "d", "x", "y", "width", "height", "rx", "ry", "cx", "cy", "r", "x1", "y1", "x2", "y2", "points", "viewBox", "xmlns", "version", "href", "xlink:href", "xmlns:xlink"})
            if (key == one) return true;
        return false;
    }

    State take(const Node& node, State s, bool draws = true) {
        if (node.name == "defs" || node.name == "clipPath" || node.name == "title" || node.name == "desc" || node.name.ends_with("Gradient")) return s;
        s.place = s.place * matrixOf(node.get("transform"));
        for (const auto& [key, value] : node.attributes) {
            if (key == "style") {
                for (size_t at = 0, end; at < value.size(); at = end + 1) {
                    end = std::min(value.find(';', at), value.size());
                    const std::string_view one = std::string_view(value).substr(at, end - at);
                    const size_t colon = one.find(':');
                    if (colon != std::string_view::npos) set(s, one.substr(one.find_first_not_of(' '), colon - one.find_first_not_of(' ')), one.substr(one.find_first_not_of(' ', colon + 1)));
                }
            } else if (key != "transform" && !shapes(key)) set(s, key, value);
        }
        if (!draws) return s;
        if (node.name == "g") {
            for (const Node& child : node.children) take(child, s);
        } else if (node.name == "use") {
            if (++depth_ > 20) fail("use goes round in a circle");
            s.place = s.place * Matrix{1, 0, 0, 1, node.number("x"), node.number("y")};
            const Node& what = named(node.get(node.get("href").empty() ? "xlink:href" : "href"));
            take(what, s);
            depth_--;
        } else piece(shapeOf(node), s);
        return s;
    }

    static Path shapeOf(const Node& node) {
        Path out;
        const auto oval = [&](float cx, float cy, float rx, float ry) {
            out.steps.push_back({Path::Kind::Move, {}, {}, {cx + rx, cy}});
            arc(out, {cx + rx, cy}, rx, ry, 0, false, true, {cx - rx, cy}), arc(out, {cx - rx, cy}, rx, ry, 0, false, true, {cx + rx, cy});
            out.steps.push_back({Path::Kind::Close, {}, {}, {}});
        };
        if (node.name == "path") return readPath(node.get("d"));
        if (node.name == "circle") oval(node.number("cx"), node.number("cy"), node.number("r"), node.number("r"));
        else if (node.name == "ellipse") oval(node.number("cx"), node.number("cy"), node.number("rx"), node.number("ry"));
        else if (node.name == "line") out.steps = {{Path::Kind::Move, {}, {}, {node.number("x1"), node.number("y1")}}, {Path::Kind::Line, {}, {}, {node.number("x2"), node.number("y2")}}};
        else if (node.name == "polygon" || node.name == "polyline") {
            for (Words words(node.get("points")); !words.done();) {
                const float x = words.value(), y = words.value();
                out.steps.push_back({out.steps.empty() ? Path::Kind::Move : Path::Kind::Line, {}, {}, {x, y}});
            }
            if (node.name == "polygon") out.steps.push_back({Path::Kind::Close, {}, {}, {}});
        } else if (node.name == "rect") {
            const float x = node.number("x"), y = node.number("y"), w = node.number("width"), h = node.number("height");
            const float rx = std::min(node.number("rx", node.number("ry")), w / 2), ry = std::min(node.number("ry", rx), h / 2);
            const auto line = [&](float px, float py) { out.steps.push_back({Path::Kind::Line, {}, {}, {px, py}}); };
            out.steps.push_back({Path::Kind::Move, {}, {}, {x + rx, y}});
            line(x + w - rx, y), arc(out, {x + w - rx, y}, rx, ry, 0, false, true, {x + w, y + ry}), line(x + w, y + h - ry), arc(out, {x + w, y + h - ry}, rx, ry, 0, false, true, {x + w - rx, y + h});
            line(x + rx, y + h), arc(out, {x + rx, y + h}, rx, ry, 0, false, true, {x, y + h - ry}), line(x, y + ry), arc(out, {x, y + ry}, rx, ry, 0, false, true, {x + rx, y});
            out.steps.push_back({Path::Kind::Close, {}, {}, {}});
        } else fail("not known: " + node.name);
        return out;
    }

    static Path placed(Path path, const Matrix& m) {
        for (Path::Step& s : path.steps) s.one = m(s.one), s.two = m(s.two), s.to = m(s.to);
        return path;
    }

    void clip(State& s, const Node& node) const {
        auto all = std::make_shared<Path>();
        for (const Node& child : node.children) {
            const Path one = placed(shapeOf(child.name == "use" ? named(child.get("href")) : child), s.place * matrixOf(child.get("transform")));
            all->steps.insert(all->steps.end(), one.steps.begin(), one.steps.end());
        }
        s.clip.push_back(all);
    }

    Paint paintOf(const std::string& what, float opacity, const Path& path, const Matrix& place) const {
        Paint out;
        if (what == "none" || opacity <= 0) return out;
        if (!what.starts_with("url(")) {
            out.kind = Paint::Kind::Plain, out.colour = colourOf(what), out.colour[3] = opacity;
            return out;
        }
        const Node& node = named(what);
        for (const Node& stop : node.children) {
            if (stop.name != "stop") continue;
            Paint::Stop one{stop.number("offset"), colourOf(stop.get("stop-color"))};
            one.colour[3] = stop.number("stop-opacity", 1) * opacity;
            out.stops.push_back(one);
        }
        if (out.stops.empty()) fail("a gradient without stops");
        // Its places are parts of the shape's box unless it says otherwise
        Matrix unit = place;
        if (node.get("gradientUnits") != "userSpaceOnUse") {
            Bounds box;
            for (const Path::Step& s : path.steps)
                if (s.kind != Path::Kind::Close) box.take(s.to);
            unit = unit * Matrix{std::max(box.right - box.left, 1e-3f), 0, 0, std::max(box.bottom - box.top, 1e-3f), box.left, box.top};
        }
        unit = unit * matrixOf(node.get("gradientTransform"));
        if (node.name == "linearGradient") {
            const Vec a{node.number("x1"), node.number("y1")}, b{node.number("x2", 1), node.number("y2")}, way = b - a;
            out.kind = Paint::Kind::Linear, out.toUnit = inverse(unit * Matrix{way.x, way.y, -way.y, way.x, a.x, a.y});
        } else {
            const float r = node.number("r", 0.5f);
            out.kind = Paint::Kind::Radial, out.toUnit = inverse(unit * Matrix{r, 0, 0, r, node.number("cx", 0.5f), node.number("cy", 0.5f)});
        }
        return out;
    }

    void piece(Path path, const State& s) {
        Piece out;
        out.fill = paintOf(s.fill, s.opacity * s.fillOpacity, path, s.place), out.line = paintOf(s.line, s.opacity * s.lineOpacity, path, s.place);
        out.path = std::move(path), out.place = s.place, out.wide = s.wide, out.evenOdd = s.evenOdd, out.end = s.end, out.pointed = s.pointed, out.clip = s.clip;
        out_.pieces.push_back(std::move(out));
    }

    Drawing out_;
    std::map<std::string, const Node*> known_;
    int depth_ = 0;
};

// ---------------------------------------------------------------- from shapes to how much of each pixel they cover

struct Line {
    std::vector<Vec> points;
    bool closed = false;
};

std::vector<Line> flatten(const Path& path, const Matrix& m) {
    std::vector<Line> out;
    Vec start;
    for (const Path::Step& s : path.steps) {
        const Vec to = m(s.to);
        if (s.kind == Path::Kind::Move) out.push_back({{to}, false}), start = to;
        else if (out.empty()) fail("a path begins without a place");
        else if (s.kind == Path::Kind::Close) out.back().closed = true;
        else {
            if (out.back().closed) out.push_back({{start}, false});  // goes on after a close
            std::vector<Vec>& points = out.back().points;
            if (s.kind == Path::Kind::Curve) {
                const Vec a = points.back(), b = m(s.one), c = m(s.two);
                // So many parts that none is farther than a twelfth of a pixel from the curve
                const float bend = std::max(length(a - b * 2 + c), length(b - c * 2 + to));
                const int parts = std::clamp(static_cast<int>(std::ceil(std::sqrt(bend * 0.75f * 12))), 1, 200);
                for (int i = 1; i < parts; i++) {
                    const float t = static_cast<float>(i) / static_cast<float>(parts), u = 1 - t;
                    points.push_back(a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + to * (t * t * t));
                }
            }
            points.push_back(to);
        }
    }
    return out;
}

// Adds up how much area lies to the right of each edge, with its direction: one pass over the row then gives the part of each pixel that is inside
class Cover {
public:
    Cover(int width, int height) : width_(width), height_(height), rows_(height), sum_(static_cast<size_t>(width + 2) * static_cast<size_t>(height)) {}

    void clear() {
        for (int y = top_; y < bottom_; y++) {
            auto& range = rows_[y];
            if (range.end) std::fill_n(sum_.begin() + static_cast<ptrdiff_t>(y) * (width_ + 2) + range.first, range.end - range.first, 0.0f);
            range = {};
        }
        top_ = height_, bottom_ = 0;
    }
    void edge(Vec a, Vec b) {
        if (a.y == b.y) return;
        const float way = a.y < b.y ? 1.0f : -1.0f;
        if (way < 0) std::swap(a, b);
        const float slope = (b.x - a.x) / (b.y - a.y);
        if (b.y <= 0 || a.y >= static_cast<float>(height_)) return;
        if (a.y < 0) a = {a.x - a.y * slope, 0};
        if (b.y > static_cast<float>(height_)) b = {b.x + (static_cast<float>(height_) - b.y) * slope, static_cast<float>(height_)};
        const int first = static_cast<int>(a.y), last = std::min(height_, static_cast<int>(std::ceil(b.y)));
        top_ = std::min(top_, first), bottom_ = std::max(bottom_, last);
        float x = a.x;
        for (int y = first; y < last; y++) {
            const float high = std::min(static_cast<float>(y + 1), b.y) - std::max(static_cast<float>(y), a.y), next = x + slope * high;
            row(y, x, next, way * high);
            x = next;
        }
    }
    void shape(std::span<const Vec> points) {
        for (size_t i = 0; i < points.size(); i++) edge(points[i], points[(i + 1) % points.size()]);
    }
    // The same way round whatever it was: shapes that lie over one another never take from each other
    void part(std::span<const Vec> points) {
        float area = 0;
        for (size_t i = 0; i < points.size(); i++) {
            const Vec a = points[i], b = points[(i + 1) % points.size()];
            area += a.x * b.y - a.y * b.x;
        }
        for (size_t i = 0; i < points.size(); i++) {
            const Vec a = points[i], b = points[(i + 1) % points.size()];
            area > 0 ? edge(a, b) : edge(b, a);
        }
    }
    int top() const { return std::max(0, top_); }
    int bottom() const { return std::min(height_, bottom_); }
    // Calls with x and how much is covered, for every pixel of the row that is touched
    template <class F>
    void read(int y, bool evenOdd, F&& f) const {
        const float* row = &sum_[static_cast<size_t>(y) * static_cast<size_t>(width_ + 2)];
        float all = 0;
        for (int x = rows_[y].first; x < std::min(width_, rows_[y].end); x++) {
            all += row[x];
            float in = std::abs(all);
            if (evenOdd) in = std::fmod(in, 2.0f), in = in > 1 ? 2 - in : in;
            if (in > 0.002f) f(x, std::min(in, 1.0f));
        }
    }

private:
    void row(int y, float x0, float x1, float high) {
        float* row = &sum_[static_cast<size_t>(y) * static_cast<size_t>(width_ + 2)];
        const auto end = static_cast<float>(width_);
        if (x0 > x1) std::swap(x0, x1);
        if (x0 >= end) {
            rows_[y].first = std::min(rows_[y].first, width_);
            rows_[y].end = width_ + 2;
            return;
        }
        // Only clear and walk the span touched by this shape on this line.
        // Include the extra difference at the pixel just past the edge.
        auto& range = rows_[y];
        range.first = std::min(range.first, static_cast<int>(std::max(0.f, x0)));
        range.end = std::max(range.end, static_cast<int>(std::min(end, std::max(0.f, x1))) + 2);
        if (x1 <= 0) return void(row[0] += high);
        if (x0 < 0 || x1 > end) {  // what is outside counts as straight up along the side
            const float wide = x1 - x0, before = std::max(0.0f, -x0) / wide, after = std::max(0.0f, x1 - end) / wide;
            row[0] += high * before, high *= 1 - before - after, x0 = std::max(x0, 0.0f), x1 = std::min(x1, end);
        }
        const int from = std::min(static_cast<int>(x0), width_ - 1), to = std::min(static_cast<int>(std::ceil(x1)), width_);
        if (to <= from + 1) {
            const float middle = (x0 + x1) / 2 - static_cast<float>(from);
            row[from] += high * (1 - middle), row[from + 1] += high * middle;
            return;
        }
        const float each = high / (x1 - x0), first = static_cast<float>(from + 1) - x0, start = 0.5f * each * first * first;
        row[from] += start;
        if (to == from + 2) {
            const float rest = x1 - static_cast<float>(from + 1), end2 = 0.5f * each * rest * rest;
            row[from + 1] += high - start - end2, row[from + 2] += end2;
            return;
        }
        row[from + 1] += each * (first + 0.5f) - start;
        for (int x = from + 2; x < to - 1; x++) row[x] += each;
        const float rest = x1 - static_cast<float>(to - 1), done = each * (static_cast<float>(to - 2) - x0 + 0.5f), end2 = 0.5f * each * rest * rest;
        row[to - 1] += high - done - end2, row[to] += end2;
    }

    struct Range {
        int first = std::numeric_limits<int>::max(), end = 0;
    };
    int width_, height_, top_ = height_, bottom_ = 0;
    std::vector<Range> rows_;
    std::vector<float> sum_;
};

void addLine(Cover& cover, const Line& line, float half, Piece::End end, bool pointed) {
    std::vector<Vec> points;
    for (const Vec p : line.points)
        if (points.empty() || length(p - points.back()) > 1e-3f) points.push_back(p);
    const bool closed = line.closed && points.size() > 2;
    if (closed && length(points.front() - points.back()) < 1e-3f) points.pop_back();
    std::vector<Vec> round;
    const int corners = std::clamp(static_cast<int>(std::ceil(std::numbers::pi_v<float> * std::sqrt(half * 6) / 1.2f)), 8, 96);
    const auto disc = [&](Vec at) {
        round.clear();
        for (int i = 0; i < corners; i++) {
            const float angle = 2 * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(corners);
            round.push_back(at + Vec{std::cos(angle), std::sin(angle)} * half);
        }
        cover.part(round);
    };
    const size_t n = points.size(), parts = closed ? n : n - 1;
    if (n == 1) return end == Piece::End::Flat ? void() : disc(points[0]);
    for (size_t i = 0; i < parts; i++) {
        Vec a = points[i], b = points[(i + 1) % n];
        const Vec way = (b - a) * (1 / length(b - a)), side = Vec{-way.y, way.x} * half;
        if (!closed && end == Piece::End::Square) a = i ? a : a - way * half, b = i + 1 < parts ? b : b + way * half;
        const Vec quad[] = {a + side, b + side, b - side, a - side};
        cover.part(quad);
        const bool last = !closed && i + 1 == parts;
        if (last ? end != Piece::End::Round : false) continue;
        if (last) disc(b);
        else {
            const Vec c = points[(i + 2) % n], then = (c - b) * (1 / length(c - b));
            const float turn = way.x * then.y - way.y * then.x, along = way.x * then.x + way.y * then.y;
            if (std::abs(turn) < 0.02f && along > 0) continue;
            if (pointed && along > -0.8f) {
                const float s = turn > 0 ? -1.0f : 1.0f;
                const Vec p = b + side * s, q = b + Vec{-then.y, then.x} * (half * s), far = b + (p + q - b * 2) * (1 / (1 + along));
                const Vec corner[] = {b, p, far, q};
                cover.part(corner);
            } else disc(b);
        }
    }
    if (!closed && end == Piece::End::Round) disc(points[0]);
}

std::array<float, 4> colourAt(const Paint& paint, Vec at) {
    if (paint.kind == Paint::Kind::Plain) return paint.colour;
    const Vec unit = paint.toUnit(at);
    const float place = paint.kind == Paint::Kind::Linear ? unit.x : length(unit);
    if (place <= paint.stops.front().at) return paint.stops.front().colour;
    for (size_t i = 1; i < paint.stops.size(); i++) {
        const auto &a = paint.stops[i - 1], &b = paint.stops[i];
        if (place > b.at) continue;
        const float t = b.at > a.at ? (place - a.at) / (b.at - a.at) : 1;
        std::array<float, 4> out{};
        for (size_t c = 0; c < 4; c++) out[c] = a.colour[c] + (b.colour[c] - a.colour[c]) * t;
        return out;
    }
    return paint.stops.back().colour;
}

using Pixel = std::array<float, 4>;  // the colours times how much is covered

}  // namespace

Matrix Matrix::operator*(const Matrix& in) const {
    return {a * in.a + c * in.b, b * in.a + d * in.b, a * in.c + c * in.d, b * in.c + d * in.d, a * in.e + c * in.f + e, b * in.e + d * in.f + f};
}
float Matrix::size() const { return std::sqrt(std::abs(a * d - b * c)); }

Path readPath(std::string_view d) {
    Path out;
    Words words(d);
    char command = 0;
    Vec now, start, before;  // `before`: the last curve's second handle
    bool cubic = false, quadratic = false;
    while (!words.done()) {
        if (!words.number()) command = words.take();
        else if (command == 'M') command = 'L';
        else if (command == 'm') command = 'l';
        else if (command == 'Z' || command == 'z') fail("unexpected number after closing a path");
        const bool relative = command >= 'a';
        const char kind = static_cast<char>(relative ? command - 32 : command);
        const auto point = [&] {
            const float x = words.value(), y = words.value();
            return relative ? now + Vec{x, y} : Vec{x, y};
        };
        const auto curve = [&](Vec one, Vec two, Vec to) { out.steps.push_back({Path::Kind::Curve, one, two, to}), now = to; };
        const auto bent = [&](Vec by, Vec to) { curve(now + (by - now) * (2.0f / 3), to + (by - to) * (2.0f / 3), to), before = by; };
        bool wasCubic = false, wasQuadratic = false;
        switch (kind) {
            case 'M': now = start = point(), out.steps.push_back({Path::Kind::Move, {}, {}, now}); break;
            case 'L': now = point(), out.steps.push_back({Path::Kind::Line, {}, {}, now}); break;
            case 'H': now.x = words.value() + (relative ? now.x : 0), out.steps.push_back({Path::Kind::Line, {}, {}, now}); break;
            case 'V': now.y = words.value() + (relative ? now.y : 0), out.steps.push_back({Path::Kind::Line, {}, {}, now}); break;
            case 'C': {
                const Vec one = point(), two = point(), to = point();
                curve(one, two, to), before = two, wasCubic = true;
                break;
            }
            case 'S': {
                const Vec one = cubic ? now * 2 - before : now, two = point(), to = point();
                curve(one, two, to), before = two, wasCubic = true;
                break;
            }
            case 'Q': {
                const Vec by = point(), to = point();
                bent(by, to), wasQuadratic = true;
                break;
            }
            case 'T': {
                const Vec by = quadratic ? now * 2 - before : now, to = point();
                bent(by, to), wasQuadratic = true;
                break;
            }
            case 'A': {
                const float rx = words.value(), ry = words.value(), turn = words.value();
                const bool large = words.flag() > 0, sweep = words.flag() > 0;
                const Vec to = point();
                arc(out, now, rx, ry, turn, large, sweep, to), now = to;
                break;
            }
            case 'Z': out.steps.push_back({Path::Kind::Close, {}, {}, {}}), now = start; break;
            default: fail(std::string("not known in a path: ") + command);
        }
        cubic = wasCubic, quadratic = wasQuadratic;
    }
    return out;
}

Drawing readDrawing(std::string_view svg) { return Reader().read(svg); }

namespace {

template <class Put>
void raster(const Drawing& drawing, int w, int h, Put put) {
    const Matrix toPicture = Matrix{static_cast<float>(w) / drawing.width, 0, 0, static_cast<float>(h) / drawing.height, 0, 0} * Matrix{1, 0, 0, 1, -drawing.left, -drawing.top};
    const Matrix back = inverse(toPicture);
    Cover cover(w, h);
    std::optional<Cover> mask;
    std::vector<float> inside;                                                       // of the clips
    std::vector<std::shared_ptr<Path>> known;                                        // whose `inside` it is
    const auto lay = [&](const Paint& paint, bool evenOdd, bool clipped) {
        for (int y = cover.top(); y < cover.bottom(); y++)
            cover.read(y, evenOdd, [&](int x, float in) {
                const size_t at = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                if (clipped) in *= inside[at];
                const std::array<float, 4> colour = colourAt(paint, back({static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f}));
                put(at, colour, in * colour[3]);
            });
        cover.clear();
    };
    for (const Piece& piece : drawing.pieces) {
        if (piece.clip != known) {
            known = piece.clip;
            if (!known.empty() && !mask) mask.emplace(w, h);
            if (!known.empty()) inside.assign(static_cast<size_t>(w) * h, 1.0f);
            for (const auto& clip : known) {
                for (const Line& line : flatten(*clip, toPicture)) mask->shape(line.points);
                std::vector<float> one(inside.size());
                for (int y = mask->top(); y < mask->bottom(); y++) mask->read(y, false, [&](int x, float in) { one[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = in; });
                for (size_t i = 0; i < one.size(); i++) inside[i] *= one[i];
                mask->clear();
            }
        }
        const Matrix place = toPicture * piece.place;
        const std::vector<Line> lines = flatten(piece.path, place);
        if (piece.fill.kind != Paint::Kind::None) {
            for (const Line& line : lines) cover.shape(line.points);
            lay(piece.fill, piece.evenOdd, !known.empty());
        }
        if (piece.line.kind != Paint::Kind::None) {
            for (const Line& line : lines) addLine(cover, line, piece.wide * place.size() / 2, piece.end, piece.pointed);
            lay(piece.line, false, !known.empty());
        }
    }
}

}  // namespace

Image render(const Drawing& drawing, uint32_t width, uint32_t height, const Tint& tint) {
    const int w = static_cast<int>(width), h = static_cast<int>(height);
    std::vector<Pixel> pixels(static_cast<size_t>(w) * static_cast<size_t>(h));
    raster(drawing, w, h, [&](size_t at, const Pixel& colour, float over) {
        Pixel& p = pixels[at];
        for (size_t c = 0; c < 3; c++) p[c] = colour[c] * over + p[c] * (1 - over);
        p[3] = over + p[3] * (1 - over);
    });

    // All sizes. Where nothing is, the colour of what is beside it stays, or its edges would get dark on the screen
    std::vector<std::vector<Pixel>> sizes;
    sizes.push_back(std::move(pixels));
    std::vector<std::array<uint32_t, 2>> wide{{width, height}};
    while (wide.back()[0] > 1 || wide.back()[1] > 1) {
        const auto [fromW, fromH] = wide.back();
        const uint32_t toW = std::max(1u, fromW / 2), toH = std::max(1u, fromH / 2);
        std::vector<Pixel> next(static_cast<size_t>(toW) * toH);
        const std::vector<Pixel>& from = sizes.back();
        for (uint32_t y = 0; y < toH; y++)
            for (uint32_t x = 0; x < toW; x++) {
                const uint32_t x1 = std::min(2 * x + 1, fromW - 1), y1 = std::min(2 * y + 1, fromH - 1);
                for (size_t c = 0; c < 4; c++)
                    next[static_cast<size_t>(y) * toW + x][c] = (from[static_cast<size_t>(2 * y) * fromW + 2 * x][c] + from[static_cast<size_t>(2 * y) * fromW + x1][c] + from[static_cast<size_t>(y1) * fromW + 2 * x][c] + from[static_cast<size_t>(y1) * fromW + x1][c]) / 4;
            }
        sizes.push_back(std::move(next)), wide.push_back({toW, toH});
    }
    Image out;
    out.levels.resize(sizes.size());
    std::vector<std::array<float, 3>> under;
    for (size_t i = sizes.size(); i-- > 0;) {
        ImageLevel& level = out.levels[i];
        level.width = wide[i][0], level.height = wide[i][1];
        level.rgba.resize(sizes[i].size() * 4);
        std::vector<std::array<float, 3>> colours(sizes[i].size());
        for (uint32_t y = 0; y < level.height; y++)
            for (uint32_t x = 0; x < level.width; x++) {
                const size_t at = static_cast<size_t>(y) * level.width + x;
                const Pixel& p = sizes[i][at];
                std::array<float, 3>& c = colours[at];
                const std::array<float, 3> beside = under.empty() ? std::array<float, 3>{} : under[static_cast<size_t>(std::min(y / 2, wide[i + 1][1] - 1)) * wide[i + 1][0] + std::min(x / 2, wide[i + 1][0] - 1)];
                for (size_t k = 0; k < 3; k++) c[k] = p[3] > 0.004f ? p[k] / p[3] : beside[k];
                const float grey = c[0] * 0.3f + c[1] * 0.59f + c[2] * 0.11f;
                const auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
                for (size_t k = 0; k < 3; k++) level.rgba[at * 4 + k] = byte((c[k] + (grey - c[k]) * tint.grey) * tint.times[k] + tint.plus[k]);
                level.rgba[at * 4 + 3] = byte(p[3] * tint.times[3] + (p[3] > 0 ? tint.plus[3] : 0));
            }
        under = std::move(colours);
    }
    out.hasAlpha = true;
    return out;
}

}  // namespace rerun::art
