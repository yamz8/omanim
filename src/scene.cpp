#include "scene.h"

#include <QFont>
#include <QGlyphRun>
#include <QPolygonF>
#include <QRawFont>
#include <QTextLayout>
#include <QTransform>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>

#include "colors.h"
#include "equations.h"

using Py::Node;

namespace {

constexpr double pi = 3.14159265358979323846;

// Manim's default easing.
double smooth(double t) {
    auto sigmoid = [](double x) { return 1 / (1 + std::exp(-x)); };
    const double error = sigmoid(-5);
    return std::clamp((sigmoid(10 * (t - 0.5)) - error) / (1 - 2 * error), 0.0, 1.0);
}

double thereAndBack(double t) { return smooth(t < 0.5 ? 2 * t : 2 * (1 - t)); }

QColor mix(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t));
}

QPainterPath polygon(const QList<QPointF> &points) {
    QPainterPath path;
    path.addPolygon(QPolygonF(points));
    path.closeSubpath();
    return path;
}

// A circle or an ellipse of Manim's eight curves. How it is divided shows when
// something moves along it.
QPainterPath ring(QPointF center, double across, double up) {
    constexpr int curves = 8;
    constexpr double step = 2 * pi / curves;
    auto at = [&](double angle) { return center + QPointF(across * std::cos(angle), up * std::sin(angle)); };
    auto along = [&](double angle) { return step / 3 * QPointF(-across * std::sin(angle), up * std::cos(angle)); };
    QPainterPath path(at(0));
    for (int i = 0; i < curves; ++i) {
        const double from = i * step, to = (i + 1) % curves * step;
        path.cubicTo(at(from) + along(from), at(to) - along(to), at(to));
    }
    return path;
}

// An arc in Manim's sense: start_angle from the positive x-axis, angle swept
// counterclockwise, y up. Divided like the circle, so a point can ride it.
QPainterPath arcPath(QPointF center, double radius, double start, double sweep) {
    const int curves = std::clamp(int(std::ceil(std::abs(sweep) / (pi / 4))), 1, 64);
    const double step = sweep / curves;
    auto at = [&](double angle) { return center + radius * QPointF(std::cos(angle), std::sin(angle)); };
    auto along = [&](double angle) { return radius * step / 3 * QPointF(-std::sin(angle), std::cos(angle)); };
    QPainterPath path(at(start));
    for (int i = 0; i < curves; ++i) {
        const double from = start + i * step, to = start + (i + 1) * step;
        path.cubicTo(at(from) + along(from), at(to) - along(to), at(to));
    }
    return path;
}

struct Curve {
    QPointF points[4];
    double length = 0;

    QPointF at(double t) const {
        const double u = 1 - t;
        return points[0] * (u * u * u) + points[1] * (3 * u * u * t) + points[2] * (3 * u * t * t) + points[3] * (t * t * t);
    }
};

// Its curves, each as long as Manim measures it: by ten points on it.
QList<Curve> curvesOf(const QPainterPath &path) {
    QList<Curve> curves;
    QPointF last;
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element element = path.elementAt(i);
        Curve curve;
        curve.points[0] = last;
        if (element.isCurveTo() && i + 2 < path.elementCount()) {
            curve.points[1] = element;
            curve.points[2] = path.elementAt(++i);
            curve.points[3] = path.elementAt(++i);
        } else {
            curve.points[3] = element;
            curve.points[1] = last + (QPointF(element) - last) / 3;
            curve.points[2] = last + (QPointF(element) - last) * 2 / 3;
        }
        last = curve.points[3];
        if (element.isMoveTo())
            continue;
        for (int k = 1; k < 10; ++k)
            curve.length += QLineF(curve.at((k - 1) / 9.0), curve.at(k / 9.0)).length();
        curves << curve;
    }
    return curves;
}

// The curve Manim draws through points: the natural cubic spline.
QPainterPath smoothThrough(const QList<QPointF> &points) {
    QPainterPath path;
    const int n = int(points.size()) - 1;
    if (n < 0)
        return path;
    path.moveTo(points[0]);
    if (n == 1)
        path.lineTo(points[1]);
    if (n < 2)
        return path;
    // The first handle of each curve, from a tridiagonal system.
    QList<double> upper(n);
    QList<QPointF> first(n);
    for (int i = 0; i < n; ++i) {
        const double lower = i == 0 ? 0 : i == n - 1 ? 2 : 1, middle = i == 0 ? 2 : i == n - 1 ? 7 : 4;
        const QPointF right = i == 0 ? points[0] + 2 * points[1] : i == n - 1 ? 8 * points[i] + points[n] : 4 * points[i] + 2 * points[i + 1];
        const double pivot = middle - (i ? lower * upper[i - 1] : 0);
        upper[i] = 1 / pivot;
        first[i] = (right - (i ? lower * first[i - 1] : QPointF())) / pivot;
    }
    for (int i = n - 2; i >= 0; --i)
        first[i] -= upper[i] * first[i + 1];
    for (int i = 0; i < n; ++i)
        path.cubicTo(first[i], i == n - 1 ? (points[n] + first[i]) / 2 : 2 * points[i + 1] - first[i + 1], points[i + 1]);
    return path;
}

// The first part of a path as Manim draws it: as many of its curves, each
// taking as long as any other, whatever its length.
QPainterPath firstPart(const QPainterPath &path, double fraction) {
    if (fraction >= 1)
        return path;
    QPainterPath result;
    const QList<Curve> curves = curvesOf(path);
    const double upTo = fraction * double(curves.size());
    for (int i = 0; i < curves.size() && i < upTo; ++i) {
        const auto &p = curves[i].points;
        if (result.elementCount() == 0 || result.currentPosition() != p[0])
            result.moveTo(p[0]);
        const double t = std::min(1.0, upTo - i);
        // The first t of a Bézier curve is one, too.
        const QPointF a = p[0] + (p[1] - p[0]) * t, b = p[1] + (p[2] - p[1]) * t, c = p[2] + (p[3] - p[2]) * t;
        const QPointF ab = a + (b - a) * t, bc = b + (c - b) * t;
        result.cubicTo(a, ab, t < 1 ? ab + (bc - ab) * t : p[3]);
    }
    return result;
}

bool sameShape(const QPainterPath &a, const QPainterPath &b) {
    if (a.elementCount() != b.elementCount())
        return false;
    for (int i = 0; i < a.elementCount(); ++i)
        if (a.elementAt(i).type != b.elementAt(i).type)
            return false;
    return true;
}

// The same line in more curves: each in as many even parts as it takes.
QList<Curve> cut(const QList<Curve> &curves, qsizetype count) {
    if (curves.isEmpty() || count <= curves.size())
        return curves;
    QList<Curve> all;
    for (qsizetype i = 0, done = 0; i < curves.size(); ++i) {
        const qsizetype upTo = ((i + 1) * count + curves.size() - 1) / curves.size(), parts = upTo - done;
        done = upTo;
        const auto &p = curves[i].points;
        // The slope at a point of it, for the handles of a part.
        const auto slope = [&](double t) {
            const double u = 1 - t;
            return (p[1] - p[0]) * (3 * u * u) + (p[2] - p[1]) * (6 * u * t) + (p[3] - p[2]) * (3 * t * t);
        };
        for (qsizetype k = 0; k < parts; ++k) {
            const double from = double(k) / double(parts), to = double(k + 1) / double(parts);
            Curve part;
            part.points[0] = curves[i].at(from);
            part.points[3] = curves[i].at(to);
            part.points[1] = part.points[0] + slope(from) * (to - from) / 3;
            part.points[2] = part.points[3] - slope(to) * (to - from) / 3;
            all << part;
        }
    }
    return all;
}

QPainterPath mixPaths(const QPainterPath &a, const QPainterPath &b, double t) {
    if (sameShape(a, b)) {
        QPainterPath path = a;
        for (int i = 0; i < a.elementCount(); ++i) {
            const QPointF from = a.elementAt(i), to = b.elementAt(i), at = from + (to - from) * t;
            path.setElementPositionAt(i, at.x(), at.y());
        }
        return path;
    }
    // As Manim does it: outline by outline, the one of fewer curves cut into as
    // many. One without a counterpart comes out of the end of the last.
    const auto outlines = [](const QPainterPath &path) {
        QList<QList<Curve>> all;
        const QList<Curve> curves = curvesOf(path);
        for (int i = 0, k = 0; i < path.elementCount(); ++i) {
            const QPainterPath::Element element = path.elementAt(i);
            if (element.isMoveTo())
                all << QList<Curve>();
            else if (element.type != QPainterPath::CurveToDataElement)
                all.last() << curves[k++];
        }
        all.removeIf([](const QList<Curve> &each) { return each.isEmpty(); });
        return all;
    };
    const QList<QList<Curve>> from = outlines(a), to = outlines(b);
    if (from.isEmpty() || to.isEmpty())
        return t < 0.5 ? a : b;
    const auto nth = [](const QList<QList<Curve>> &all, qsizetype n) {
        if (n < all.size())
            return all[n];
        const QPointF end = all.last().last().points[3];
        return QList<Curve>{Curve{{end, end, end, end}, 0}};
    };
    QPainterPath path;
    for (qsizetype n = 0; n < std::max(from.size(), to.size()); ++n) {
        const qsizetype count = std::max(nth(from, n).size(), nth(to, n).size());
        const QList<Curve> one = cut(nth(from, n), count), two = cut(nth(to, n), count);
        const auto between = [&](qsizetype i, int k) { return one[i].points[k] + (two[i].points[k] - one[i].points[k]) * t; };
        path.moveTo(between(0, 0));
        for (qsizetype i = 0; i < count; ++i)
            path.cubicTo(between(i, 1), between(i, 2), between(i, 3));
    }
    return path;
}

Part mixParts(const Part &a, const Part &b, double t) {
    Part part;
    part.path = mixPaths(a.path, b.path, t);
    part.stroke = mix(a.stroke, b.stroke, t);
    part.fill = mix(a.fill, b.fill, t);
    part.strokeOpacity = a.strokeOpacity + (b.strokeOpacity - a.strokeOpacity) * t;
    part.fillOpacity = a.fillOpacity + (b.fillOpacity - a.fillOpacity) * t;
    part.strokeWidth = a.strokeWidth + (b.strokeWidth - a.strokeWidth) * t;
    return part;
}

void fade(QList<Part> &parts, double opacity) {
    for (Part &part : parts) {
        part.strokeOpacity *= opacity;
        part.fillOpacity *= opacity;
    }
}

QList<Part> mixObjects(const Object &a, const Object &b, double t) {
    const QList<Part> &one = a.parts, &two = b.parts;
    if (t <= 0)
        return one;
    if (t >= 1)
        return two;
    QList<Part> mixed;
    const auto pairwise = [&](const QList<Part> &from, const QList<Part> &to) {
        for (int i = 0; i < from.size(); ++i)
            mixed << mixParts(from[i], to[i], t);
        return mixed;
    };
    if (one.size() == two.size() && (one.size() == 1 || std::equal(one.begin(), one.end(), two.begin(), [](const Part &x, const Part &y) {
            return sameShape(x.path, y.path);
        })))
        return pairwise(one, two);
    // To Manim a shape is itself, with an arrow's head under it, and a text is
    // nothing but its letters.
    struct Family {
        QList<Part> own, under;
    };
    const auto family = [](const Object &object) -> std::optional<Family> {
        if (object.kind == "Text" || object.kind == "MathTypst")
            return Family{{}, object.parts};
        if (object.kind == "Arrow" && object.parts.size() == 2)
            return Family{{object.parts[0]}, {object.parts[1]}};
        return object.parts.size() == 1 ? std::optional(Family{object.parts, {}}) : std::nullopt;
    };
    auto from = family(a), to = family(b);
    if (!from || !to || one.isEmpty() || two.isEmpty()) {
        // One that became something else before: it fades into the other.
        QList<Part> out = one, in = two;
        fade(out, 1 - t);
        fade(in, t);
        return out + in;
    }
    // What meets a text goes among the letters itself.
    for (const auto &[text, other] : {std::pair(&*from, &*to), std::pair(&*to, &*from)})
        if (text->own.isEmpty() && !other->own.isEmpty())
            other->under << other->own.takeFirst();
    const qsizetype count = std::max(from->under.size(), to->under.size());
    // Too few letters: they come more than once, all but the first unseen.
    const auto fill = [count](Family &family, const Object &object) {
        QList<Part> all;
        const qsizetype has = family.under.size();
        for (qsizetype i = 0, last = -1; i < count; ++i) {
            if (has == 0) {
                Part point = family.own[0];
                const QPointF at = object.center();
                point.path = QPainterPath(at);
                point.path.lineTo(at);
                // QPainterPath leaves out a line that goes nowhere.
                if (point.path.elementCount() < 2)
                    point.path.cubicTo(at, at, at + QPointF(1e-9, 0));
                all << point;
                continue;
            }
            const qsizetype which = i * has / count;
            QList<Part> part{family.under[which]};
            if (which == last)
                fade(part, 0);
            last = which;
            all << part;
        }
        family.under = all;
    };
    fill(*from, a);
    fill(*to, b);
    return pairwise(from->own + from->under, to->own + to->under);
}

// How far along part i of n is when each starts a little after the last.
double lagged(double t, int i, int n, double lag) {
    return std::clamp(t * (1 + (n - 1) * lag) - i * lag, 0.0, 1.0);
}

// Manim's Write: the outline draws itself, then the inside fills.
void write(QList<Part> &parts, double t) {
    const int count = int(parts.size());
    const double lag = std::min(4.0 / std::max(1, count), 0.2);
    for (int i = 0; i < count; ++i) {
        Part &part = parts[i];
        const double at = lagged(t, i, count, lag);
        if (at >= 1)
            continue;
        // The outline is 2 wide whatever the shape's own, which it grows into.
        const double outline = 2;
        if (at < 0.5) {
            part.path = firstPart(part.path, at * 2);
            if (part.strokeWidth <= 0 || part.strokeOpacity <= 0)
                part.stroke = part.fill;
            part.strokeWidth = outline;
            part.strokeOpacity = 1;
            part.fillOpacity = 0;
        } else {
            part.fillOpacity *= at * 2 - 1;
            if (part.strokeWidth <= 0) {
                part.stroke = part.fill;
                part.strokeWidth = 2 * (2 - at * 2);
            } else {
                part.strokeWidth = outline + (part.strokeWidth - outline) * (at * 2 - 1);
            }
        }
    }
}

// One part after another, each easing by itself.
void draw(QList<Part> &parts, double raw, const std::function<double(double)> &ease, bool away = false) {
    const int count = int(parts.size());
    for (int i = 0; i < count; ++i) {
        const double at = lagged(raw, i, count, 1);
        parts[i].path = firstPart(parts[i].path, ease(away ? 1 - at : at));
    }
}

const QStringList &appearing() {
    static const QStringList kinds{"Create", "Write", "DrawBorderThenFill", "FadeIn", "GrowFromCenter", "GrowArrow",
                                   "SpinInFromNothing", "ShowIncreasingSubsets", "AddTextLetterByLetter"};
    return kinds;
}
const QStringList &leaving() {
    static const QStringList kinds{"Uncreate", "Unwrite", "FadeOut", "ShrinkToCenter"};
    return kinds;
}

// Runs steps on a World. What it can't follow it says through `unknown`, and
// `reason` names the first such thing, so check can say why.
class Runner {
public:
    explicit Runner(World &world) : w(world) {}
    bool unknown = false;
    // An updater that can't be read is at work.
    bool stale = false;
    QString reason;

    void miss(const QString &why) {
        if (reason.isEmpty())
            reason = why;
        unknown = true;
    }

    std::optional<double> number(const Node *node) {
        if (!node)
            return {};
        switch (node->kind) {
        case Node::Number:
            return node->number;
        case Node::Name:
            if (node->text == m_parameter && !m_parameter.isEmpty())
                return m_argument;
            if (node->text == "PI")
                return pi;
            if (node->text == "TAU")
                return 2 * pi;
            if (node->text == "DEGREES")
                return pi / 180;
            if (const auto it = w.numbers.constFind(node->text); it != w.numbers.constEnd())
                return *it;
            return {};
        case Node::Unary: {
            const auto value = number(&node->children[0]);
            return value ? std::optional(node->text == "-" ? -*value : *value) : value;
        }
        case Node::Binary: {
            const auto a = number(&node->children[0]), b = number(&node->children[1]);
            if (!a || !b)
                return {};
            double value = 0;
            if (node->text == "+")
                value = *a + *b;
            else if (node->text == "-")
                value = *a - *b;
            else if (node->text == "*")
                value = *a * *b;
            else if (node->text == "/")
                value = *a / *b;
            else if (node->text == "%")
                // Python's takes the sign of what it divides by.
                value = *a - *b * std::floor(*a / *b);
            else
                value = std::pow(*a, *b);
            return std::isfinite(value) ? std::optional(value) : std::nullopt;
        }
        case Node::Call: {
            // m.get_x(), and the way from one point to another.
            if (node->isMethodCall() && node->children.size() == 1 && (node->children[0].text == "get_x" || node->children[0].text == "get_y"))
                if (const Object *object = objectAt(&node->children[0].children[0]))
                    return node->children[0].text == "get_x" ? object->center().x() : object->center().y();
            if (node->isCall("angle_of_vector") && node->children.size() == 2) {
                const auto way = point(&node->children[1]);
                return way ? std::optional(std::atan2(way->y(), way->x())) : std::nullopt;
            }
            return function(*node);
        }
        case Node::Index: {
            const auto place = number(&node->children[1]);
            const auto from = place && (*place == 0 || *place == 1) ? point(&node->children[0]) : std::nullopt;
            return from ? std::optional(*place == 0 ? from->x() : from->y()) : std::nullopt;
        }
        case Node::Attribute:
            if (node->children[0].kind == Node::Name && (node->children[0].text == "np" || node->children[0].text == "math")
                && (node->text == "pi" || node->text == "e"))
                return node->text == "e" ? std::exp(1.0) : pi;
            if (const Object *object = objectAt(&node->children[0])) {
                if (node->text == "width")
                    return object->bounds().width();
                if (node->text == "height")
                    return object->bounds().height();
            }
            return {};
        default:
            return {};
        }
    }

    // np.sin(x), math.sqrt(x), abs(x)…
    std::optional<double> function(const Node &call) {
        const Node &callee = call.children[0];
        const bool library = callee.kind == Node::Attribute && callee.children[0].kind == Node::Name
            && (callee.children[0].text == "np" || callee.children[0].text == "math");
        if (call.children.size() != 2 || !(library || callee.kind == Node::Name))
            return {};
        using Function = double (*)(double);
        // Python's own, and Manim's easings, which a rate_func is made of.
        static const QHash<QString, Function> bare{{"abs", std::fabs}, {"smooth", smooth}, {"there_and_back", thereAndBack},
                                                   {"linear", [](double t) { return t; }}};
        static const QHash<QString, Function> functions{
            {"sin", std::sin},       {"cos", std::cos},       {"tan", std::tan},       {"arcsin", std::asin}, {"asin", std::asin},
            {"arccos", std::acos},   {"acos", std::acos},     {"arctan", std::atan},   {"atan", std::atan},   {"sinh", std::sinh},
            {"cosh", std::cosh},     {"tanh", std::tanh},     {"exp", std::exp},       {"log", std::log},     {"log2", std::log2},
            {"log10", std::log10},   {"sqrt", std::sqrt},     {"abs", std::fabs},      {"fabs", std::fabs},   {"floor", std::floor},
            {"ceil", std::ceil},
        };
        const auto &known = library ? functions : bare;
        const auto found = known.constFind(callee.text);
        const auto argument = number(&call.children[1]);
        if (found == known.constEnd()) {
            m_strange = true;
            // A probe such as `DecimalNumber(0)` is not a function in a graph.
            // The caller that was drawing one says so.
            if (m_strangeName.isEmpty())
                m_strangeName = callee.text;
            return {};
        }
        if (!argument)
            return {};
        const double value = (*found)(*argument);
        return std::isfinite(value) ? std::optional(value) : std::nullopt;
    }

    std::optional<double> valueAt(const Node &function, double x) {
        if (function.kind != Node::Lambda)
            return {};
        m_parameter = function.text;
        m_argument = x;
        const auto value = number(&function.children[0]);
        m_parameter.clear();
        return value;
    }

    std::optional<QPointF> point(const Node *node) {
        if (!node)
            return {};
        switch (node->kind) {
        case Node::List: {
            if (node->children.size() < 2 || node->children.size() > 3)
                return {};
            const auto x = number(&node->children[0]), y = number(&node->children[1]);
            return x && y ? std::optional(QPointF(*x, *y)) : std::nullopt;
        }
        case Node::Name: {
            static const QHash<QString, QPointF> directions{
                {"UP", {0, 1}},  {"DOWN", {0, -1}}, {"LEFT", {-1, 0}},  {"RIGHT", {1, 0}},  {"ORIGIN", {0, 0}},
                {"UL", {-1, 1}}, {"UR", {1, 1}},    {"DL", {-1, -1}},   {"DR", {1, -1}},    {"IN", {0, 0}},
                {"OUT", {0, 0}},
            };
            if (const auto it = directions.constFind(node->text); it != directions.constEnd())
                return *it;
            if (const auto it = w.points.constFind(node->text); it != w.points.constEnd())
                return *it;
            return {};
        }
        case Node::Unary: {
            const auto value = point(&node->children[0]);
            return value ? std::optional(node->text == "-" ? -*value : *value) : value;
        }
        case Node::Binary: {
            const bool leftList = node->children[0].kind == Node::List;
            const bool rightList = node->children[1].kind == Node::List;
            // A list plus a list is a longer list in Python, and a list times a
            // number repeats it. Adding them as points draws a scene that will not run.
            if ((node->text == "+" || node->text == "-") && leftList && rightList) {
                unknown = true;
                return {};
            }
            if (node->text == "*" && (leftList || rightList)) {
                unknown = true;
                return {};
            }
            const auto a = point(&node->children[0]), b = point(&node->children[1]);
            if (a && b && node->text == "+")
                return *a + *b;
            if (a && b && node->text == "-")
                return *a - *b;
            const auto x = number(&node->children[0]), y = number(&node->children[1]);
            if (a && y && node->text == "*")
                return *a * *y;
            if (a && y && node->text == "/" && *y != 0)
                return *a / *y;
            if (x && b && node->text == "*")
                return *b * *x;
            return {};
        }
        case Node::Call: {
            if (!node->isMethodCall())
                return {};
            const Node &method = node->children[0];
            const auto given = node->positional();
            if (method.text == "array" && method.children[0].text == "np" && given.size() == 1)
                return point(given[0]);
            const Object *object = objectAt(&method.children[0]);
            if (!object)
                return {};
            if ((method.text == "c2p" || method.text == "coords_to_point") && isGrid(object->kind) && given.size() >= 2) {
                const auto x = number(given[0]), y = number(given[1]);
                return x && y ? std::optional(object->coordinates.map(QPointF(*x, *y))) : std::nullopt;
            }
            if ((method.text == "p2c" || method.text == "point_to_coords") && isGrid(object->kind) && given.size() == 1) {
                const auto at = point(given[0]);
                return at ? std::optional(object->coordinates.inverted().map(*at)) : std::nullopt;
            }
            // Where a graph is over an x, on or past the stretch it is drawn.
            if ((method.text == "i2gp" || method.text == "input_to_graph_point") && isGrid(object->kind) && given.size() == 2) {
                const auto x = number(given[0]);
                const Object *graph = objectAt(given[1]);
                const Object *axes = graph && graph->kind == "plot" ? objectNamed(graph->on) : nullptr;
                const auto y = x && axes ? valueAt(graph->function, *x) : std::nullopt;
                return y ? std::optional(axes->coordinates.map(QPointF(*x, *y))) : std::nullopt;
            }
            const QRectF box = object->bounds();
            static const QHash<QString, QPointF> sides{
                {"get_center", {0, 0}}, {"get_top", {0, 1}}, {"get_bottom", {0, -1}}, {"get_left", {-1, 0}}, {"get_right", {1, 0}},
            };
            if (const auto it = sides.constFind(method.text); it != sides.constEnd())
                return side(box, *it);
            // An arrow's end is its tip's, so only its start is a path's.
            if (isPath(object->kind) && !object->parts.isEmpty() && !object->parts[0].path.isEmpty()) {
                if (method.text == "get_start")
                    return QPointF(object->parts[0].path.elementAt(0));
                // An arrow's end is the tip, the head's first point, not the shaft.
                if (method.text == "get_end" && (object->kind == "Arrow" || object->kind == "Vector") && object->parts.size() > 1
                    && !object->parts[1].path.isEmpty())
                    return QPointF(object->parts[1].path.elementAt(0));
                if (method.text == "get_end" && object->kind != "Arrow" && object->kind != "Vector")
                    return object->parts[0].path.currentPosition();
            }
            if (method.text == "get_corner" && given.size() == 1)
                if (const auto direction = point(given[0]))
                    return side(box, *direction);
            return {};
        }
        default:
            return {};
        }
    }

    QColor color(const Node *node) {
        if (!node)
            return {};
        if (node->kind == Node::Name) {
            const QColor named = manimColor(node->text);
            return named.isValid() ? named : w.colors.value(node->text);
        }
        if (node->kind == Node::String) {
            const QColor named = manimColor(node->text.toUpper());
            return named.isValid() ? named : node->text.startsWith('#') ? QColor(node->text) : QColor();
        }
        if (node->isCall("ManimColor") && node->children.size() == 2)
            return color(&node->children[1]);
        return {};
    }

    static QPointF side(const QRectF &box, QPointF direction) {
        auto sign = [](double v) { return v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0; };
        return box.center() + QPointF(sign(direction.x()) * box.width() / 2, sign(direction.y()) * box.height() / 2);
    }

    const Object *objectAt(const Node *node) {
        // Put in its own place first, which here it always is.
        if (node && node->isMethodCall() && node->children[0].text == "update" && node->children.size() == 1)
            node = &node->children[0].children[0];
        return node && node->kind == Node::Name ? objectNamed(node->text) : nullptr;
    }
    const Object *objectNamed(const QString &name) {
        const auto it = w.objects.constFind(name);
        return it == w.objects.constEnd() ? nullptr : &*it;
    }

    double numberOr(const Node *node, double fallback) {
        if (!node)
            return fallback;
        const auto value = number(node);
        unknown |= !value;
        return value.value_or(fallback);
    }
    QPointF pointOr(const Node *node, QPointF fallback) {
        if (!node)
            return fallback;
        const auto value = point(node);
        unknown |= !value;
        return value.value_or(fallback);
    }

    // The object a constructor and the methods after it make.
    std::optional<Object> make(const Node &node) {
        const Node *root = chainRoot(node);
        if (!root || (root->children[0].kind != Node::Name && !isPlot(*root)))
            return {};
        // `other.copy()` and the like start from an object, not a class.
        const QString kind = root->children[0].text;
        if (!isKnownKind(kind))
            return {};
        Object object;
        object.kind = kind;
        if (kind == "plot") {
            const Object *axes = objectAt(&root->children[0].children[0]);
            if (!axes || !isGrid(axes->kind) || !plot(object, *axes, *root))
                return {};
        } else if (isGrid(kind)) {
            grid(object, *root);
        } else {
            construct(object, *root);
        }
        for (const Node *call : chainCalls(node))
            apply(object, *call);
        return object;
    }

    struct Range {
        double from, to, step;
    };
    static constexpr int maxTicks = 1000;
    Range range(const Node *node, Range fallback) {
        if (!node)
            return fallback;
        const auto from = node->kind == Node::List && node->children.size() >= 2 ? number(&node->children[0]) : std::nullopt;
        const auto to = from ? number(&node->children[1]) : std::nullopt;
        const auto step = to && node->children.size() > 2 ? number(&node->children[2]) : std::optional(1.0);
        // Ticks past counting would be a gray bar, and take forever.
        if (!to || !step || *to <= *from || *step <= 0 || (*to - *from) / *step > maxTicks) {
            unknown = true;
            return fallback;
        }
        return {*from, *to, *step};
    }

    static Part stroke(QPointF from, QPointF to, double width, const QColor &color = Qt::white) {
        Part part;
        part.path.moveTo(from);
        part.path.lineTo(to);
        part.strokeWidth = width;
        part.stroke = part.fill = color;
        return part;
    }

    // Axes and NumberPlane, line for line as Manim lays them out.
    void grid(Object &object, const Node &call) {
        const bool plane = object.kind == "NumberPlane";
        static const QSet<QString> understood{"x_range", "y_range", "x_length", "y_length", "tips", "color"};
        for (int i = 1; i < call.children.size(); ++i)
            if (!call.children[i].keyword.isEmpty() && !understood.contains(call.children[i].keyword))
                miss("unknown keyword " + call.children[i].keyword);
        const QColor tint = color(call.argument("color"));
        if (call.argument("color") && !tint.isValid())
            miss("unknown color");
        const QColor axisColor = tint.isValid() ? tint : QColor(Qt::white);
        const Range x = range(constructorArgument(call, "x_range"), plane ? Range{-frameWidth / 2, frameWidth / 2, 1} : Range{-7, 7, 1});
        const Range y = range(constructorArgument(call, "y_range"), plane ? Range{-frameHeight / 2, frameHeight / 2, 1} : Range{-4, 4, 1});
        const double width = std::max(0.01, numberOr(constructorArgument(call, "x_length"), plane ? x.to - x.from : 12));
        const double height = std::max(0.01, numberOr(constructorArgument(call, "y_length"), plane ? y.to - y.from : 6));
        const Node *tipsNode = call.argument("tips");
        const bool tips = !plane && !(tipsNode && tipsNode->text == "False");
        const double sx = width / (x.to - x.from), sy = height / (y.to - y.from);
        object.coordinates = QTransform(sx, 0, 0, sy, -sx * (x.from + x.to) / 2, -sy * (y.from + y.to) / 2);
        object.range = {x.from, x.to};
        object.heights = {y.from, y.to};
        object.step = x.step;
        // The axes cross at zero, or at the end nearest to it.
        const double cx = std::clamp(0.0, x.from, x.to), cy = std::clamp(0.0, y.from, y.to);
        const QTransform &map = object.coordinates;
        auto marks = [](const Range &range) {
            QList<double> values;
            // Counted from zero when it is inside, as Manim does.
            const double base = range.from < 0 && range.to > 0 ? 0 : range.from;
            // The tolerance is in ticks. On a tiny axis even 1e-9 units
            // past the end could add millions of marks.
            const double last = (range.to - base) / range.step + 1e-9;
            for (double k = std::ceil((range.from - base) / range.step - 1e-9); k <= last; ++k)
                values << base + k * range.step;
            return values;
        };
        if (plane) {
            // Manim lays the lines from the middle out, one way and then the
            // other, which shows as they are drawn.
            auto outward = [&](const Range &range) {
                QList<double> values = marks(range);
                const auto below = std::partition_point(values.begin(), values.end(), [](double at) { return at < 0; });
                std::reverse(values.begin(), below);
                std::rotate(values.begin(), below, values.end());
                return values;
            };
            const QColor blue = manimColor("BLUE_D");
            for (const double at : outward(y))
                if (at > y.from + y.step * 1e-9 && at < y.to - y.step * 1e-9)
                    object.parts << stroke(map.map(QPointF(x.from, at)), map.map(QPointF(x.to, at)), 2, blue);
            for (const double at : outward(x))
                if (at > x.from + x.step * 1e-9 && at < x.to - x.step * 1e-9)
                    object.parts << stroke(map.map(QPointF(at, y.from)), map.map(QPointF(at, y.to)), 2, blue);
        }
        auto axis = [&](bool across) {
            const Range &range = across ? x : y;
            const double other = across ? cy : cx;
            auto place = [&](double value) { return map.map(across ? QPointF(value, other) : QPointF(other, value)); };
            const QPointF along = across ? QPointF(1, 0) : QPointF(0, 1), side = across ? QPointF(0, 1) : QPointF(1, 0);
            const QPointF end = place(range.to);
            object.parts << stroke(place(range.from), tips ? end - along * 0.35 : end, 2, axisColor);
            if (tips) {
                Part tip;
                tip.path = polygon({end, end - along * 0.35 + side * 0.175, end - along * 0.35 - side * 0.175});
                tip.stroke = tip.fill = axisColor;
                tip.strokeWidth = 2;
                tip.fillOpacity = 1;
                object.parts << tip;
            }
            if (plane)
                return;
            const double origin = across ? cx : cy;
            for (const double at : marks(range))
                if (std::abs(at - origin) > range.step * 1e-9 && !(tips && at > range.to - range.step * 1e-9))
                    object.parts << stroke(place(at) - side * 0.1, place(at) + side * 0.1, 2, axisColor);
        };
        axis(true);
        axis(false);
    }

    bool plot(Object &object, const Object &axes, const Node &call) {
        const Node *function = constructorArgument(call, "function");
        if (!function || function->kind != Node::Lambda)
            return false;
        static const QSet<QString> understood{"function", "x_range", "color", "stroke_width", "stroke_opacity"};
        for (int i = 1; i < call.children.size(); ++i)
            if (!call.children[i].keyword.isEmpty() && !understood.contains(call.children[i].keyword))
                miss("unknown keyword " + call.children[i].keyword);
        const Node *given = constructorArgument(call, "x_range");
        Range over = range(given, {axes.range.x(), axes.range.y(), axes.step});
        // No step of its own: as fine as the ticks, and never coarser than
        // Manim's 0.01. A coarser spline is a different curve.
        if (!given || given->children.size() < 3)
            over.step = std::min(axes.step / 10, 0.01);
        // A plot may span much more than its axes. Check the final spacing
        // and count by index, since adding a small step to a large x can stall.
        const double intervals = std::ceil((over.to - over.from) / over.step);
        if (!(intervals >= 1 && intervals <= 10 * maxTicks) || over.from + over.step == over.from)
            return false;
        m_strange = false;
        m_strangeName.clear();
        // A point Manim takes without a value there leaves the film without the
        // graph, so the canvas mustn't show one.
        QList<QPointF> points;
        const int count = int(intervals);
        for (int i = 0; i <= count; ++i) {
            const double x = i == count ? over.to : over.from + i * over.step;
            const auto y = valueAt(*function, x);
            if (!y || std::abs(*y) > 1e6 || m_strange) {
                if (m_strange && reason.isEmpty())
                    reason = "unknown function " + (m_strangeName.isEmpty() ? QString("in the graph") : m_strangeName);
                return false;
            }
            points << axes.coordinates.map(QPointF(x, *y));
        }
        Part part;
        part.path = smoothThrough(points);
        const Node *paint = call.argument("color");
        const QColor tint = color(paint);
        unknown |= paint && !tint.isValid();
        part.stroke = part.fill = tint.isValid() ? tint : QColor(Qt::white);
        part.strokeWidth = numberOr(call.argument("stroke_width"), 4);
        part.strokeOpacity = numberOr(call.argument("stroke_opacity"), 1);
        object.parts = {part};
        object.function = *function;
        object.on = call.children[0].children[0].text;
        return true;
    }

    void construct(Object &object, const Node &call) {
        const QString &kind = object.kind;
        auto argument = [&](const char *name) { return constructorArgument(call, name); };
        static const QSet<QString> understood{
            "color",        "stroke_color", "fill_color", "stroke_width", "stroke_opacity", "fill_opacity", "radius",
            "side_length",  "width",        "height",     "font_size",    "text",           "start",        "end",
            "buff",         "point",        "n",          "outer_radius", "math_expression", "font",        "weight",
            "slant",        "start_angle",  "angle",      "arc_center",   "direction",
        };
        const bool polygonPoints = kind == "Polygon";
        const QStringList places = positionalNames(kind);
        for (int i = 1, place = 0; i < call.children.size(); ++i) {
            const Node &child = call.children[i];
            if (child.keyword.isEmpty())
                unknown |= !polygonPoints && place++ >= places.size();
            else if (!understood.contains(child.keyword))
                miss("unknown keyword " + child.keyword);
        }

        Part part;
        if (kind == "Circle" || kind == "Dot") {
            const double radius = numberOr(argument("radius"), kind == "Dot" ? 0.08 : 1);
            part.path = ring(pointOr(argument("point"), {}), radius, radius);
        } else if (kind == "Ellipse") {
            part.path = ring({}, numberOr(argument("width"), 2) / 2, numberOr(argument("height"), 1) / 2);
        } else if (kind == "Square" || kind == "Rectangle") {
            const double length = numberOr(argument("side_length"), 2);
            const double width = kind == "Square" ? length : numberOr(argument("width"), 4);
            const double height = kind == "Square" ? length : numberOr(argument("height"), 2);
            const double x = width / 2, y = height / 2;
            part.path = polygon({{x, y}, {-x, y}, {-x, -y}, {x, -y}});
        } else if (kind == "Triangle") {
            const double radius = numberOr(argument("radius"), 1);
            QList<QPointF> corners;
            for (int i = 0; i < 3; ++i)
                corners << radius * QPointF(std::cos(pi / 2 + i * 2 * pi / 3), std::sin(pi / 2 + i * 2 * pi / 3));
            part.path = polygon(corners);
        } else if (kind == "Star") {
            const int n = std::clamp(int(numberOr(argument("n"), 5)), 5, 100);
            const double outer = numberOr(argument("outer_radius"), 1);
            const double inner = outer * std::cos(2 * pi / n) / std::cos(pi / n);
            QList<QPointF> corners;
            for (int i = 0; i < 2 * n; ++i)
                corners << (i % 2 ? inner : outer) * QPointF(std::cos(pi / 2 + i * pi / n), std::sin(pi / 2 + i * pi / n));
            part.path = polygon(corners);
        } else if (kind == "Line" || kind == "Arrow" || kind == "Vector") {
            object.arrowWidth = numberOr(argument("stroke_width"), 6);
            const bool arrow = kind != "Line";
            const QPointF start = kind == "Vector" ? QPointF() : pointOr(argument("start"), {-1, 0});
            const QPointF end = kind == "Vector" ? pointOr(argument("direction"), {1, 0}) : pointOr(argument("end"), {1, 0});
            object.parts = line(arrow, start, end, numberOr(argument("buff"), kind == "Arrow" ? 0.25 : 0),
                                numberOr(argument("stroke_width"), arrow ? 6 : 4));
        } else if (kind == "Polygon") {
            QList<QPointF> corners;
            for (const Node *each : call.positional()) {
                const auto at = point(each);
                unknown |= !at;
                if (at)
                    corners << *at;
            }
            unknown |= corners.size() < 3;
            if (corners.size() >= 3)
                part.path = polygon(corners);
        } else if (kind == "Arc") {
            const double radius = std::max(0.0, numberOr(argument("radius"), 1));
            const double start = numberOr(argument("start_angle"), 0);
            const double sweep = numberOr(argument("angle"), pi / 2);
            unknown |= radius == 0 || sweep == 0;
            part.path = arcPath(pointOr(argument("arc_center"), {}), radius, start, sweep);
        } else if (kind == "Text") {
            object.parts = letters(argument("text"), argument("font"), argument("weight"), argument("slant"));
        } else {
            object.parts = equation(argument("math_expression"));
        }
        if (object.parts.isEmpty())
            object.parts = {part};

        const bool words = kind == "Text" || kind == "MathTypst";
        if (words) {
            const double scale = numberOr(argument("font_size"), 48) / 48;
            object.transform(QTransform::fromScale(scale, scale));
        }
        QColor color = kind == "Circle" || kind == "Ellipse" ? manimColor("RED") : kind == "Triangle" || kind == "Star" ? manimColor("BLUE") : QColor(Qt::white);
        auto paint = [&](const char *name, QColor fallback) {
            const Node *node = argument(name);
            const QColor given = this->color(node);
            unknown |= node && !given.isValid();
            return given.isValid() ? given : fallback;
        };
        color = paint("color", color);
        const bool solid = words || kind == "Dot";
        for (int i = 0; i < object.parts.size(); ++i) {
            Part &each = object.parts[i];
            each.stroke = paint("stroke_color", color);
            each.fill = paint("fill_color", color);
            // A line's own width is already set, and its arrowhead has none.
            if (kind != "Line" && kind != "Arrow" && kind != "Vector") {
                each.strokeWidth = numberOr(argument("stroke_width"), solid ? 0 : 4);
                each.fillOpacity = numberOr(argument("fill_opacity"), solid ? 1 : 0);
            }
            each.strokeOpacity = numberOr(argument("stroke_opacity"), 1);
        }
    }

    static QList<Part> line(bool arrow, QPointF start, QPointF end, double buff, double width) {
        QLineF line(start, end);
        const double whole = line.length();
        if (buff > 0 && whole > 2 * buff)
            line = QLineF(line.pointAt(buff / whole), line.pointAt(1 - buff / whole));
        Part shaft;
        shaft.strokeWidth = width;
        if (!arrow || line.length() <= 0) {
            shaft.path.moveTo(line.p1());
            shaft.path.lineTo(line.p2());
            return {shaft};
        }
        const double length = line.length();
        const double tip = std::min(0.35, 0.25 * length);
        shaft.strokeWidth = std::min(width, 5 * length);
        const QPointF along = (line.p2() - line.p1()) / length, across(-along.y(), along.x());
        const QPointF base = line.p2() - along * tip;
        shaft.path.moveTo(line.p1());
        shaft.path.lineTo(base);
        Part head;
        head.strokeWidth = 0;
        head.fillOpacity = 1;
        head.path = polygon({line.p2(), base + across * tip / 2, base - across * tip / 2});
        return {shaft, head};
    }

    // Letters as Manim sets them at its default size, 48.
    QList<Part> letters(const Node *text, const Node *family, const Node *weight, const Node *slant) {
        const bool given = text && text->kind == Node::String;
        unknown |= !given;
        const QString words = given ? text->text : "…";
        // Shaping them takes longer than all else in a scene, which is read
        // again and again under a drag, with the same words in it.
        static QHash<QStringList, QList<Part>> shaped;
        const auto told = [](const Node *node) { return node ? node->text : QString(); };
        const QStringList key{words, told(family), told(weight), told(slant)};
        if (const auto known = shaped.constFind(key); known != shaped.constEnd())
            return *known;
        if (shaped.size() > 500)
            shaped.clear();
        QFont font(family && family->kind == Node::String && !family->text.isEmpty() ? family->text : QString("serif"));
        // Manim names no font by default, and the Pango it comes with picks a serif.
        // Hinting would round the outlines to whole pixels.
        font.setHintingPreference(QFont::PreferNoHinting);
        constexpr int size = 100;
        font.setPixelSize(size);
        auto named = [](const Node *node, const char *name) {
            return node && node->text.compare(QLatin1String(name), Qt::CaseInsensitive) == 0;
        };
        font.setBold(named(weight, "BOLD"));
        font.setItalic(named(slant, "ITALIC"));
        constexpr double em = 2.0 / 3, lineHeight = 0.98;
        QList<Part> parts;
        const QStringList rows = words.split('\n');
        for (int row = 0; row < rows.size(); ++row) {
            QTextLayout layout(rows[row], font);
            layout.beginLayout();
            QTextLine line = layout.createLine();
            layout.endLayout();
            if (!line.isValid())
                continue;
            for (const QGlyphRun &run : line.glyphRuns()) {
                const QRawFont raw = run.rawFont();
                const QList<quint32> glyphs = run.glyphIndexes();
                const QList<QPointF> places = run.positions();
                for (int i = 0; i < glyphs.size(); ++i) {
                    Part part;
                    part.path = raw.pathForGlyph(glyphs[i]);
                    if (part.path.isEmpty())
                        continue;
                    part.path.translate(places[i].x(), row * lineHeight * size);
                    part.path = QTransform::fromScale(em / size, -em / size).map(part.path);
                    parts << part;
                }
            }
        }
        return *shaped.insert(key, centered(parts));
    }

    QList<Part> equation(const Node *source) {
        const bool given = source && source->kind == Node::String;
        unknown |= !given;
        QList<Part> parts;
        if (given)
            for (const QPainterPath &path : Equations::instance().outlines(source->text)) {
                Part part;
                part.path = path;
                parts << part;
            }
        if (parts.isEmpty()) {
            // Until Typst has set it, or when it can't: a box to hold on to.
            Part part;
            const double x = 0.75, y = 0.3;
            part.path = polygon({{x, y}, {-x, y}, {-x, -y}, {x, -y}});
            QPainterPath inside = polygon({{x - 0.04, y - 0.04}, {x - 0.04, 0.04 - y}, {0.04 - x, 0.04 - y}, {0.04 - x, y - 0.04}});
            part.path.addPath(inside);
            return {part};
        }
        return centered(parts);
    }

    static QList<Part> centered(const QList<Part> &parts) {
        Object object;
        object.parts = parts;
        object.moveTo({});
        return object.parts;
    }

    // An arrow's head keeps its size as Manim scales it.
    static void scaleArrow(Object &object, double factor, QPointF about) {
        Part &shaft = object.parts[0], &head = object.parts[1];
        if (shaft.path.isEmpty() || head.path.elementCount() < 3)
            return;
        const QPointF start = shaft.path.elementAt(0), end = head.path.elementAt(0);
        const QPointF base = (QPointF(head.path.elementAt(1)) + QPointF(head.path.elementAt(2))) / 2;
        // The head keeps its size. The shaft grows about the given point, which
        // is the center when none is written, so a tail at the origin stays there.
        const QPointF from = about + (start - about) * factor, to = about + (end - about) * factor;
        head.path.translate(to - end);
        QPainterPath path(from);
        path.lineTo(to + base - end);
        shaft.path = path;
        shaft.strokeWidth = std::min(object.arrowWidth, 5 * QLineF(from, to).length());
    }

    void apply(Object &object, const Node &call) {
        const QString &method = call.children[0].text;
        const auto given = call.positional();
        const Node *first = given.value(0), *second = given.value(1), *third = given.value(2);
        // Told more than is read here, it does something else.
        static const QHash<QString, QPair<int, QSet<QString>>> takes{
            {"move_to", {2, {"aligned_edge"}}}, {"shift", {99, {}}}, {"center", {0, {}}}, {"set_x", {1, {}}}, {"set_y", {1, {}}},
            {"scale", {1, {"about_point", "scale_tips"}}}, {"stretch", {2, {}}}, {"scale_to_fit_width", {1, {}}}, {"scale_to_fit_height", {1, {}}},
            {"rotate", {1, {"about_point"}}}, {"next_to", {4, {"direction", "buff", "aligned_edge"}}}, {"to_edge", {2, {"edge", "buff"}}},
            {"to_corner", {2, {"corner", "buff"}}}, {"set_color", {1, {"color"}}}, {"set_fill", {2, {"color", "opacity"}}},
            {"set_stroke", {3, {"color", "width", "opacity"}}}, {"set_opacity", {1, {}}},
        };
        if (const auto known = takes.constFind(method); known != takes.constEnd()) {
            unknown |= given.size() > known->first;
            for (int i = 1; i < call.children.size(); ++i)
                unknown |= !call.children[i].keyword.isEmpty() && !known->second.contains(call.children[i].keyword);
        }
        auto about = [&](const QTransform &transform) {
            const QPointF center = pointOr(call.argument("about_point"), object.center());
            object.transform(QTransform::fromTranslate(-center.x(), -center.y()) * transform
                             * QTransform::fromTranslate(center.x(), center.y()));
        };
        const QRectF box = object.bounds();
        if (method == "move_to" && first) {
            // By its middle, or with one of its sides where the other's is.
            const QPointF edge = pointOr(second ? second : call.argument("aligned_edge"), {});
            const Object *other = objectAt(first);
            const QPointF to = other ? side(other->bounds(), edge) : pointOr(first, box.center());
            object.moveTo(to + box.center() - side(box, edge));
        } else if (method == "shift") {
            QPointF by;
            for (const Node *each : given)
                by += pointOr(each, {});
            object.moveTo(box.center() + by);
        } else if (method == "center") {
            object.moveTo({});
        } else if ((method == "set_x" || method == "set_y") && first) {
            const double value = numberOr(first, 0);
            object.moveTo(method == "set_x" ? QPointF(value, box.center().y()) : QPointF(box.center().x(), value));
        } else if (method == "scale" && first) {
            const double factor = numberOr(first, 1);
            const bool arrow = object.kind == "Arrow" || object.kind == "Vector";
            if (arrow && object.parts.size() == 2 && !call.argument("scale_tips"))
                scaleArrow(object, factor, pointOr(call.argument("about_point"), object.center()));
            else
                about(QTransform::fromScale(factor, factor));
        } else if (method == "stretch" && first && second) {
            // Across is 0 and up is 1.
            const double factor = numberOr(first, 1), across = numberOr(second, 0);
            unknown |= across != 0 && across != 1;
            about(across == 0 ? QTransform::fromScale(factor, 1) : QTransform::fromScale(1, factor));
        } else if ((method == "scale_to_fit_width" || method == "scale_to_fit_height") && first) {
            const double size = method == "scale_to_fit_width" ? box.width() : box.height();
            const double factor = size > 0 ? numberOr(first, size) / size : 1;
            about(QTransform::fromScale(factor, factor));
        } else if (method == "rotate" && first) {
            about(QTransform().rotateRadians(numberOr(first, 0)));
        } else if (method == "next_to" && first) {
            const Node *direction = second ? second : call.argument("direction");
            const QPointF way = pointOr(direction, {1, 0});
            const double buff = numberOr(third ? third : call.argument("buff"), 0.25);
            const QPointF edge = pointOr(given.size() > 3 ? given[3] : call.argument("aligned_edge"), {});
            QPointF target;
            if (const Object *other = objectAt(first))
                target = side(other->bounds(), edge + way);
            else
                target = pointOr(first, {});
            object.moveTo(target + way * buff + (box.center() - side(box, edge - way)));
        } else if ((method == "to_edge" || method == "to_corner")) {
            const Node *direction = first ? first : call.argument(method == "to_edge" ? "edge" : "corner");
            const QPointF way = pointOr(direction, method == "to_edge" ? QPointF(-1, 0) : QPointF(-1, -1));
            const double buff = numberOr(second ? second : call.argument("buff"), 0.5);
            QPointF to = box.center();
            if (way.x() != 0)
                to.setX((way.x() > 0 ? 1 : -1) * (frameWidth / 2 - buff - box.width() / 2));
            if (way.y() != 0)
                to.setY((way.y() > 0 ? 1 : -1) * (frameHeight / 2 - buff - box.height() / 2));
            object.moveTo(to);
        } else if (method == "set_color" || method == "set_fill" || method == "set_stroke") {
            const Node *node = first ? first : call.argument("color");
            const QColor color = this->color(node);
            unknown |= node && !color.isValid();
            const Node *opacity = call.argument("opacity"), *width = call.argument("width");
            if (method == "set_fill" && second)
                opacity = second;
            if (method == "set_stroke" && second)
                width = second;
            if (method == "set_stroke" && third)
                opacity = third;
            for (Part &part : object.parts) {
                if (color.isValid() && method != "set_fill")
                    part.stroke = color;
                if (color.isValid() && method != "set_stroke")
                    part.fill = color;
                if (method == "set_fill")
                    part.fillOpacity = numberOr(opacity, part.fillOpacity);
                if (method == "set_stroke") {
                    part.strokeOpacity = numberOr(opacity, part.strokeOpacity);
                    part.strokeWidth = numberOr(width, part.strokeWidth);
                }
            }
        } else if (method == "add_updater" && first && call.children.size() == (call.argument("call_updater") ? 3 : 2) && first->kind == Node::Lambda && !object.name.isEmpty()) {
            // Only one that places it, by itself: `lambda m: m.move_to(…)`.
            const Node &body = first->children[0];
            // Or that first turns a line, or puts its two ends.
            const auto calls = chainCalls(body);
            static const QSet<QString> placing{"move_to", "next_to", "set_x", "set_y", "put_start_and_end_on"};
            const bool turns = calls.size() == 2 && calls[0]->children[0].text == "set_angle" && calls[1]->children[0].text == "move_to";
            const bool places = turns || (calls.size() == 1 && placing.contains(calls[0]->children[0].text));
            const bool itself = !calls.isEmpty() && calls[0]->children[0].children[0].kind == Node::Name && calls[0]->children[0].children[0].text == first->text;
            if (!places)
                miss("an updater can only move, turn, or join");
            else if (!itself)
                miss("an updater has to place itself");
            else if (w.updaters.contains(object.name))
                miss("an object already has an updater");
            if (!unknown) {
                // Manim reads it on every frame, and so must this be able to.
                Object there = object;
                for (const Node *each : calls)
                    apply(there, *each);
                w.updaters.insert(object.name, *first);
                if (unknown)
                    w.unread.insert(object.name);
                else if (const Node *now = call.argument("call_updater"); now && now->text == "True")
                    object = there;
            }
        } else if (method == "clear_updaters" && call.children.size() == 1) {
            w.updaters.remove(object.name);
            w.unread.remove(object.name);
        } else if (method == "set_angle" && first && object.kind == "Line" && object.parts.size() == 1 && object.parts[0].path.elementCount() == 2) {
            const QPointF start = object.parts[0].path.elementAt(0), end = object.parts[0].path.elementAt(1);
            const QPointF way = end - start, middle = (start + end) / 2;
            unknown |= call.children.size() != 2;
            const double by = numberOr(first, 0) - std::atan2(way.y(), way.x());
            // Manim turns a line about its center, not its start.
            object.transform(QTransform::fromTranslate(-middle.x(), -middle.y()) * QTransform().rotateRadians(by) * QTransform::fromTranslate(middle.x(), middle.y()));
        } else if (method == "put_start_and_end_on" && first && second && object.kind == "Line" && object.parts.size() == 1 && !object.parts[0].path.isEmpty()) {
            const auto from = point(first), to = point(second);
            // A join that passes through zero length is still that join. Qt
            // drops a line that doesn't move, which would leave nothing for
            // the next update to replace, so the end is put back afterwards.
            unknown |= call.children.size() != 3 || !from || !to;
            if (from && to) {
                QPainterPath path(*from);
                path.lineTo(*from == *to ? *from + QPointF(1, 0) : *to);
                if (*from == *to && path.elementCount() > 1)
                    path.setElementPositionAt(1, to->x(), to->y());
                object.parts[0].path = path;
            }
        } else if (method == "set_opacity" && first) {
            for (Part &part : object.parts)
                part.fillOpacity = part.strokeOpacity = numberOr(first, 1);
        } else {
            unknown = true;
        }
    }

    // Plays one animation as it is `elapsed` seconds in.
    // Easing given to play() goes before the animation's own, as in Manim.
    // What it says is read in the world as it was before the step.
    void animate(const Animation &animation, double elapsed, double length, World &before, const Node *whole) {
        Runner early(before);
        const auto found = w.objects.find(animation.target);
        if (found == w.objects.end()) {
            unknown = true;
            return;
        }
        const double raw = length > 0 ? std::clamp(elapsed / length, 0.0, 1.0) : 1;
        const bool done = raw >= 1;
        double t = smooth(raw);
        const Node *easing = animation.node.argument("rate_func");
        if (animation.kind == "animate")
            for (const Node *call : chainCalls(animation.node))
                if (const Node *set = call->argument("rate_func"); set && call->children[0].text == "animate")
                    easing = set;
        // Indicate goes there and back by itself.
        if (animation.kind == "Indicate" && (whole ? whole : easing))
            unknown |= (whole ? whole : easing)->text != "there_and_back";
        if (whole)
            easing = whole;
        const QString rate = easing ? easing->text : QString();
        const bool lambda = easing && easing->kind == Node::Lambda;
        // Write goes evenly unless it is told how, and then this can't show it.
        static const QSet<QString> even{"Write", "Unwrite", "AddTextLetterByLetter", "ShowIncreasingSubsets", "DrawBorderThenFill"};
        unknown |= even.contains(animation.kind) && !rate.isEmpty() && rate != "linear";
        if (!lambda && rate == "linear")
            t = raw;
        else if (!lambda && rate == "there_and_back")
            t = thereAndBack(raw);
        else
            unknown |= !rate.isEmpty() && (lambda ? animation.kind != "MoveAlongPath" : rate != "smooth");

        // What else it is told, this doesn't show.
        static const QSet<QString> usual{"run_time", "rate_func"};
        static const QHash<QString, QSet<QString>> more{{"FadeIn", {"shift", "scale"}}, {"FadeOut", {"shift", "scale"}}, {"Rotate", {"angle", "about_point"}},
                                                        {"Rotating", {"angle", "about_point"}}, {"MoveAlongPath", {"path"}}};
        static const QSet<QString> two{"Rotate", "Rotating", "MoveAlongPath", "Transform", "ReplacementTransform"};
        const bool fades = animation.kind == "FadeIn" || animation.kind == "FadeOut";
        if (animation.kind != "animate") {
            for (int i = 1; i < animation.node.children.size(); ++i)
                if (const QString &keyword = animation.node.children[i].keyword; !keyword.isEmpty())
                    unknown |= !usual.contains(keyword) && !more.value(animation.kind).contains(keyword);
            const auto given = animation.node.positional();
            unknown |= fades ? given.size() > 1 && animation.node.argument("scale") : given.size() > (two.contains(animation.kind) ? 2 : 1);
        }

        // Drawn there and back, it is left as nothing at all, but is there.
        static const QSet<QString> comes{"Create", "Uncreate", "FadeIn", "FadeOut", "GrowFromCenter", "ShrinkToCenter", "SpinInFromNothing", "GrowArrow"};
        unknown |= comes.contains(animation.kind) && rate == "there_and_back";

        const auto ease = [&](double at) { return !lambda && rate == "linear" ? at : !lambda && rate == "there_and_back" ? thereAndBack(at) : smooth(at); };

        Object &object = *found;
        const QString &kind = animation.kind;
        auto grow = [&](double factor, double angle = 0, const Node *about = nullptr) {
            const QPointF center = pointOr(about, object.center());
            object.transform(QTransform::fromTranslate(-center.x(), -center.y()) * QTransform::fromScale(factor, factor)
                             * QTransform().rotateRadians(angle) * QTransform::fromTranslate(center.x(), center.y()));
        };
        if (kind == "animate") {
            const Object from = object;
            Object target = object;
            for (const Node *call : chainCalls(animation.node))
                if (call->children[0].text != "animate")
                    early.apply(target, *call);
            unknown |= early.unknown;
            w.show(animation.target);
            object.parts = mixObjects(from, target, t);
            if (t > 0)
                object.coordinates = target.coordinates;
        } else if (appearing().contains(kind)) {
            w.show(animation.target);
            if (kind == "FadeIn") {
                slide(object, animation.node, t - 1, t);
                fade(object.parts, t);
            } else if (kind == "Create") {
                draw(object.parts, raw, ease);
            } else if (kind == "GrowFromCenter") {
                grow(t);
            } else if (kind == "SpinInFromNothing") {
                grow(t, (t - 1) * pi / 2);
            } else if (kind == "GrowArrow") {
                if (object.parts.isEmpty() || object.parts[0].path.isEmpty()) {
                    unknown = true;
                    return;
                }
                const QPointF start = object.parts[0].path.elementAt(0);
                object.transform(QTransform::fromTranslate(-start.x(), -start.y()) * QTransform::fromScale(t, t)
                                 * QTransform::fromTranslate(start.x(), start.y()));
            } else {
                write(object.parts, raw);
            }
        } else if (leaving().contains(kind)) {
            if (done) {
                w.shown.removeAll(animation.target);
                return;
            }
            w.show(animation.target);
            if (kind == "FadeOut") {
                slide(object, animation.node, t, 1 - t);
                fade(object.parts, 1 - t);
            } else if (kind == "ShrinkToCenter") {
                grow(1 - t);
            } else if (kind == "Uncreate") {
                draw(object.parts, raw, ease, true);
            } else {
                write(object.parts, 1 - raw);
            }
        } else if (kind == "Rotate" || kind == "Rotating") {
            const auto given = animation.node.positional();
            const Node *angle = given.size() > 1 ? given[1] : animation.node.argument("angle");
            grow(1, numberOr(angle, kind == "Rotate" ? pi : 2 * pi) * (kind == "Rotating" && rate.isEmpty() ? raw : t), animation.node.argument("about_point"));
            w.show(animation.target);
        } else if (kind == "Indicate") {
            const double there = thereAndBack(raw);
            const QColor given = color(animation.node.argument("color"));
            const QColor flash = given.isValid() ? given : manimColor("PURE_YELLOW");
            grow(1 + (numberOr(animation.node.argument("scale_factor"), 1.2) - 1) * there);
            for (Part &part : object.parts) {
                part.stroke = mix(part.stroke, flash, there);
                part.fill = mix(part.fill, flash, there);
            }
            w.show(animation.target);
        } else if (kind == "Transform" || kind == "ReplacementTransform") {
            const auto given = animation.node.positional();
            const Object *other = early.objectAt(given.value(1));
            // Or a shape made on the spot, as in Transform(a, Square()).
            const auto made = other || given.size() < 2 ? std::nullopt : make(*given[1]);
            if (made && kind == "Transform")
                other = &*made;
            if (!other) {
                unknown = true;
                return;
            }
            // One about to be put elsewhere by its updater is that by the time
            // Manim looks.
            if (w.updaters.contains(other->name)) {
                unknown |= carriedBy(w, other->name).contains(animation.target);
                Object there = *other;
                for (const Node *call : chainCalls(w.updaters[other->name].children[0]))
                    apply(there, *call);
                unknown |= QLineF(there.center(), other->center()).length() > 0.02;
            }
            w.show(animation.target);
            if (kind == "ReplacementTransform" && done) {
                const QString name = other->name;
                object.parts = mixObjects(object, *other, t);
                w.shown.removeAll(animation.target);
                w.show(name);
            } else {
                object.parts = mixObjects(object, *other, t);
            }
        } else if (kind == "MoveAlongPath") {
            const Node *given = animation.node.positional().value(1);
            const Object *path = objectAt(given ? given : animation.node.argument("path"));
            // One still being drawn has nothing yet to be on.
            if (path && (path->parts.isEmpty() || path->parts[0].path.isEmpty()))
                path = early.objectAt(given ? given : animation.node.argument("path"));
            w.show(animation.target);
            // Along what itself goes along, each frame starts from the last.
            if (given && carriedBy(w, given->text).contains(animation.target))
                unknown = true;
            if (!path || !isPath(path->kind) || path->parts.isEmpty() || path->parts[0].path.isEmpty()) {
                unknown = true;
                return;
            }
            // Its own easing may start and stop anywhere along the way.
            double along = t;
            if (lambda) {
                // Manim stops with an error off either end, at any moment.
                for (int i = 0; i <= 60; ++i)
                    if (const auto value = valueAt(*easing, i / 60.0); !value || *value < 0 || *value > 1) {
                        unknown = true;
                        return;
                    }
                along = std::clamp(valueAt(*easing, raw).value_or(0), 0.0, 1.0);
            }
            object.moveTo(pointAlong(path->parts[0].path, along));
        } else {
            // Manim knows it and this doesn't: the object at least shows.
            unknown = true;
            w.show(animation.target);
        }
    }

    void slide(Object &object, const Node &call, double way, double growth) {
        if (const Node *shift = call.argument("shift")) {
            // FadeIn multiplies the shift by -1. A list times -1 is empty, and Manim stops.
            if (shift->kind == Node::List)
                unknown = true;
            else
                object.moveTo(object.center() + pointOr(shift, {}) * way);
        }
        if (const Node *scale = call.argument("scale")) {
            const double factor = 1 + (numberOr(scale, 1) - 1) * (1 - growth);
            const QPointF center = object.center();
            object.transform(QTransform::fromTranslate(-center.x(), -center.y()) * QTransform::fromScale(factor, factor)
                             * QTransform::fromTranslate(center.x(), center.y()));
        }
    }

    // How long an animation runs when its play() doesn't say.
    double length(const Animation &animation) {
        const Node *given = animation.node.argument("run_time");
        for (const Node *call : chainCalls(animation.node))
            if (animation.kind == "animate" && call->children[0].text == "animate" && !given)
                given = call->argument("run_time");
        if (given)
            return std::max(0.0, numberOr(given, 1));
        if (animation.kind == "Rotating")
            return 5;
        if (animation.kind == "DrawBorderThenFill")
            return 2;
        if (animation.kind == "Write" || animation.kind == "Unwrite")
            return w.objects.value(animation.target).parts.size() < 15 ? 1 : 2;
        return 1;
    }

    // Puts what is attached to something back beside it.
    void update(const Step &step, const World &before) {
        // What is followed goes first, or a label of a label would stay behind
        // for all of the step, where Manim has it one frame late.
        QStringList order = w.shown;
        std::stable_sort(order.begin(), order.end(), [this](const QString &a, const QString &b) { return carriedBy(w, a).size() < carriedBy(w, b).size(); });
        for (const QString &name : std::as_const(order)) {
            const auto found = w.updaters.constFind(name);
            if (found == w.updaters.constEnd() || !w.objects.contains(name))
                continue;
            // Manim keeps it beside the other through every animation of its
            // own but a turn, which holds it halfway.
            static const QSet<QString> draws{"Create", "Uncreate", "Write", "Unwrite", "DrawBorderThenFill"};
            bool drawn = false;
            for (const Animation &each : step.animations) {
                unknown |= each.target == name && (each.kind == "Rotate" || each.kind == "Rotating");
                drawn |= each.target == name && draws.contains(each.kind);
            }
            // One being drawn is put there whole, and then drawn in part.
            const Object now = w.objects.value(name);
            Object object = drawn ? before.objects.value(name) : now;
            const QRectF from = object.bounds();
            const bool known = std::exchange(unknown, false);
            for (const Node *call : chainCalls(found->children[0]))
                apply(object, *call);
            stale |= unknown && w.unread.contains(name);
            unknown = known || (unknown && !w.unread.contains(name));
            if (drawn) {
                const QPointF by = object.center() - from.center();
                // Turned as it is drawn, it isn't the picture it was.
                unknown |= std::abs(object.bounds().width() - from.width()) + std::abs(object.bounds().height() - from.height()) > 1e-6;
                object = now;
                for (Part &part : object.parts)
                    part.path.translate(by);
            }
            w.objects.insert(name, object);
        }
    }

    // Runs a step up to `elapsed` seconds in; past its end, all of it.
    void run(const Step &step, double elapsed) {
        // Each step is judged on its own. Check already uses a fresh runner
        // per step; the picture must not let one unread line freeze a later
        // updater that check said was on the canvas.
        unknown = false;
        reason.clear();
        const World before = w;
        perform(step, elapsed);
        // Manim holds one picture through a wait, and moves nothing for it.
        if (!w.updaters.isEmpty() && step.kind == Step::Play)
            update(step, before);
    }

    void perform(const Step &step, double elapsed) {
        switch (step.kind) {
        case Step::Define: {
            if (const auto object = make(step.node)) {
                Object made = *object;
                made.name = step.name;
                w.objects.insert(step.name, made);
                w.updaters.remove(step.name);
                w.unread.remove(step.name);
                w.shown.removeAll(step.name);
                // A keyword that was not read still leaves a shape. Remember
                // that, or a later play of it looks fully on the canvas.
                if (unknown)
                    w.partial.insert(step.name);
                else
                    w.partial.remove(step.name);
            } else if (const auto value = number(&step.node)) {
                w.numbers.insert(step.name, *value);
                w.partial.remove(step.name);
            } else if (const auto place = point(&step.node)) {
                w.points.insert(step.name, *place);
                w.partial.remove(step.name);
            } else if (const QColor color = this->color(&step.node); color.isValid()) {
                w.colors.insert(step.name, color);
                w.partial.remove(step.name);
            } else {
                w.objects.remove(step.name);
                w.shown.removeAll(step.name);
                w.partial.remove(step.name);
                const Node *root = chainRoot(step.node);
                const QString call = root && !root->children.isEmpty() && root->children[0].kind == Node::Name ? root->children[0].text : QString();
                if (reason.isEmpty() && call == "plot")
                    miss("the graph can't be read");
                else if (!call.isEmpty() && !isKnownKind(call))
                    miss("unknown call " + call);
                else
                    miss("the canvas can't read this");
            }
            break;
        }
        case Step::Change:
            if (const auto it = w.objects.find(step.name); it != w.objects.end())
                for (const Node *call : chainCalls(step.node))
                    apply(*it, *call);
            else
                unknown = true;
            break;
        case Step::Add:
        case Step::Remove:
            for (const Node *each : step.node.positional()) {
                if (each->kind != Node::Name || !w.objects.contains(each->text))
                    unknown = true;
                else if (step.kind == Step::Add)
                    w.shown.removeAll(each->text), w.show(each->text);
                else
                    w.shown.removeAll(each->text);
                if (each->kind == Node::Name && w.partial.contains(each->text))
                    miss(each->text + " was built by code the canvas can't read");
            }
            break;
        case Step::Play: {
            const Node *whole = step.node.argument("run_time");
            static const QSet<QString> known{"run_time", "rate_func", "subcaption", "subcaption_duration", "subcaption_offset"};
            for (int i = 1; i < step.node.children.size(); ++i)
                if (!step.node.children[i].keyword.isEmpty() && !known.contains(step.node.children[i].keyword))
                    miss("unknown keyword " + step.node.children[i].keyword);
            for (const Animation &animation : step.animations)
                if (w.partial.contains(animation.target))
                    miss(animation.target + " was built by code the canvas can't read");
            // Which of two would win is Manim's to say.
            QSet<QString> targets;
            for (const Animation &animation : step.animations) {
                unknown |= targets.contains(animation.target);
                targets.insert(animation.target);
            }
            World before = w;
            // Moves along a path go last: they follow it wherever the others
            // have it by then.
            for (const bool rides : {false, true})
                for (const Animation &animation : step.animations)
                    if ((animation.kind == "MoveAlongPath") == rides)
                        animate(animation, elapsed, whole ? step.duration : length(animation), before, step.node.argument("rate_func"));
            break;
        }
        case Step::Background: {
            const QColor color = this->color(&step.node);
            unknown |= !color.isValid();
            if (color.isValid())
                w.background = color;
            break;
        }
        case Step::Code:
            unknown = true;
            break;
        case Step::Wait:
        case Step::Ignored:
            break;
        }
    }

    double duration(const Step &step) {
        if (step.kind == Step::Wait) {
            const auto given = step.node.positional();
            const Node *node = given.isEmpty() ? step.node.argument("duration") : given[0];
            return std::max(0.0, numberOr(node, 1));
        }
        if (step.kind != Step::Play)
            return 0;
        if (const Node *whole = step.node.argument("run_time"))
            return std::max(0.0, numberOr(whole, 1));
        double longest = step.animations.isEmpty() ? 1 : 0;
        for (const Animation &animation : step.animations)
            longest = std::max(longest, length(animation));
        return longest;
    }

private:
    World &w;
    // The parameter of the function being drawn, and its value just now.
    QString m_parameter;
    double m_argument = 0;
    // The function calls one this doesn't know.
    bool m_strange = false;
    QString m_strangeName;
};

Animation readAnimation(const Node &node) {
    Animation animation;
    animation.node = node;
    // name.animate.method(…), or name.animate(run_time=2).method(…)
    const Node *at = &node;
    while (at->kind == Node::Call || at->kind == Node::Attribute) {
        if (at->kind == Node::Attribute && at->text == "animate" && at->children[0].kind == Node::Name) {
            animation.kind = "animate";
            animation.target = at->children[0].text;
            return animation;
        }
        at = &at->children[0];
    }
    if (node.kind == Node::Call && node.children[0].kind == Node::Name) {
        animation.kind = node.children[0].text;
        const auto given = node.positional();
        if (!given.isEmpty() && given[0]->kind == Node::Name)
            animation.target = given[0]->text;
    }
    return animation;
}

// FadeIn(a, b) is a FadeIn of each.
QList<Animation> readAnimations(const Node &node) {
    const Animation first = readAnimation(node);
    if (first.kind != "FadeIn" && first.kind != "FadeOut")
        return {first};
    QList<Animation> all;
    for (const Node *each : node.positional()) {
        Animation one = first;
        one.target = each->kind == Node::Name ? each->text : QString();
        all << one;
    }
    return all.isEmpty() ? QList<Animation>{first} : all;
}

Step readStep(const QString &source, const Py::Statement &statement) {
    Step step;
    step.start = statement.start;
    step.end = statement.end;
    step.line = statement.line;
    if (const int equals = Py::assignment(source, statement.start, statement.end); equals >= 0) {
        const QString target = source.mid(statement.start, equals - statement.start).trimmed();
        step.node = Py::expression(source, equals + 1, statement.end);
        if (target == "self.camera.background_color") {
            step.kind = Step::Background;
        } else if (!target.contains('.') && step.node.kind != Node::Other) {
            step.kind = Step::Define;
            step.name = target;
        }
        return step;
    }
    const QString text = source.mid(statement.start, statement.end - statement.start);
    if (text == "pass") {
        step.kind = Step::Ignored;
        return step;
    }
    step.node = Py::expression(source, statement.start, statement.end);
    if (step.node.kind == Node::String) {
        step.kind = Step::Ignored;
        return step;
    }
    if (!step.node.isMethodCall())
        return step;
    const Node &callee = step.node.children[0];
    if (callee.children[0].kind == Node::Name && callee.children[0].text == "self") {
        if (callee.text == "play") {
            step.kind = Step::Play;
            for (const Node *each : step.node.positional())
                step.animations << readAnimations(*each);
        } else if (callee.text == "wait") {
            step.kind = Step::Wait;
        } else if (callee.text == "add") {
            step.kind = Step::Add;
        } else if (callee.text == "remove") {
            step.kind = Step::Remove;
        }
        return step;
    }
    const Node *root = &step.node;
    while (root->kind == Node::Call || root->kind == Node::Attribute)
        root = &root->children[0];
    if (root->kind == Node::Name && root->text != "self") {
        step.kind = Step::Change;
        step.name = root->text;
    }
    return step;
}

} // namespace

QRectF Object::bounds() const {
    // QRectF::united() drops a rectangle without a size, such as a dot's.
    double left = 0, right = 0, low = 0, high = 0;
    bool any = false;
    for (const Part &part : parts) {
        if (part.path.isEmpty())
            continue;
        const QRectF box = part.path.boundingRect();
        left = any ? std::min(left, box.left()) : box.left();
        right = any ? std::max(right, box.right()) : box.right();
        low = any ? std::min(low, box.top()) : box.top();
        high = any ? std::max(high, box.bottom()) : box.bottom();
        any = true;
    }
    return QRectF(QPointF(left, low), QPointF(right, high));
}

void Object::transform(const QTransform &transform) {
    for (Part &part : parts)
        part.path = transform.map(part.path);
    coordinates *= transform;
}

void Object::moveTo(QPointF point) {
    const QPointF by = point - center();
    transform(QTransform::fromTranslate(by.x(), by.y()));
}

void World::show(const QString &name) {
    if (!shown.contains(name))
        shown << name;
}

QStringList positionalNames(const QString &kind) {
    static const QHash<QString, QStringList> names{
        {"Circle", {"radius"}},
        {"Dot", {"point", "radius"}},
        {"Ellipse", {"width", "height"}},
        {"Square", {"side_length"}},
        {"Rectangle", {"color", "height", "width"}},
        {"Triangle", {}},
        {"Star", {"n"}},
        {"Line", {"start", "end", "buff"}},
        {"Arrow", {"start", "end"}},
        {"Vector", {"direction"}},
        {"Polygon", {}},
        {"Arc", {"radius", "start_angle", "angle"}},
        {"Text", {"text"}},
        {"MathTypst", {"math_expression"}},
        {"Axes", {"x_range", "y_range", "x_length", "y_length"}},
        {"NumberPlane", {"x_range", "y_range", "x_length", "y_length"}},
        {"plot", {"function", "x_range"}},
    };
    return names.value(kind);
}

bool isKnownKind(const QString &kind) {
    static const QSet<QString> kinds{"Circle", "Dot",  "Ellipse", "Square", "Rectangle", "Triangle", "Star",
                                     "Line",   "Arrow", "Vector", "Polygon", "Arc", "Text", "MathTypst", "Axes", "NumberPlane", "plot"};
    return kinds.contains(kind);
}

bool isGrid(const QString &kind) { return kind == "Axes" || kind == "NumberPlane"; }

QStringList followed(const World &world, const QString &name) {
    const auto updater = world.updaters.constFind(name);
    if (updater == world.updaters.constEnd())
        return {};
    QStringList all;
    QList<const Node *> left;
    for (const Node *call : chainCalls(updater->children[0]))
        left << call->positional();
    while (!left.isEmpty()) {
        const Node *node = left.takeFirst();
        if (node->kind == Node::Name && world.objects.contains(node->text) && !all.contains(node->text))
            all << node->text;
        for (const Node &child : node->children)
            left << &child;
    }
    return all;
}

QString attachedTo(const World &world, const QString &name) {
    // Read off the axes or a graph, it still goes where a point goes.
    const QStringList all = followed(world, name);
    for (const QString &each : all)
        if (const QString kind = world.objects.value(each).kind; !isGrid(kind) && kind != "plot")
            return each;
    return all.value(0);
}

QStringList carriedBy(const World &world, const QString &name) {
    QStringList all, left = followed(world, name);
    // Written by hand, they may go round in a ring.
    while (!left.isEmpty()) {
        const QString at = left.takeFirst();
        if (all.contains(at))
            continue;
        all << at;
        left << followed(world, at);
    }
    return all;
}

bool canReturn(const Animation &animation) {
    static const QSet<QString> kinds{"animate", "MoveAlongPath", "Rotate"};
    return kinds.contains(animation.kind);
}

const Node *easingOf(const Animation &animation) {
    const Node *easing = animation.node.argument("rate_func");
    if (animation.kind == "animate") {
        easing = nullptr;
        for (const Node *call : chainCalls(animation.node))
            if (call->children[0].text == "animate")
                easing = call->argument("rate_func");
    }
    if (!easing || easing->kind == Node::Name)
        return easing;
    QList<const Node *> left{easing};
    while (!left.isEmpty()) {
        const Node *node = left.takeFirst();
        if (node->isCall("smooth") || node->isCall("linear") || node->isCall("there_and_back"))
            return &node->children[0];
        for (const Node &child : node->children)
            left << &child;
    }
    return easing;
}

bool returns(const Step &step, const Animation &animation) {
    const Node *whole = step.node.kind == Node::Call ? step.node.argument("rate_func") : nullptr;
    const Node *easing = whole ? whole : easingOf(animation);
    // Along a path it comes back to where that starts, wherever it was before.
    return animation.kind != "MoveAlongPath" && easing && easing->kind == Node::Name && easing->text == "there_and_back";
}

std::optional<QPointF> pointIn(World world, const Node &node) { return Runner(world).point(&node); }

bool isLoop(const QString &kind) {
    static const QSet<QString> kinds{"Circle", "Ellipse", "Square", "Rectangle", "Triangle", "Star", "Polygon"};
    return kinds.contains(kind);
}

bool isPath(const QString &kind) { return isLoop(kind) || kind == "Line" || kind == "Arrow" || kind == "Vector" || kind == "Arc" || kind == "plot"; }

// Where along a path this goes from below zero to above it, or back.
static QList<QPointF> crossings(const QPainterPath &path, const std::function<double(QPointF)> &value) {
    QList<QPointF> all;
    for (const Curve &curve : curvesOf(path))
        for (int i = 0; i < 16; ++i) {
            double low = i / 16.0, high = (i + 1) / 16.0;
            const double from = value(curve.at(low)), to = value(curve.at(high));
            // One that stays there all along crosses nothing.
            if (from * to > 0 || from == to)
                continue;
            for (int k = 0; k < 40; ++k) {
                const double middle = (low + high) / 2;
                (value(curve.at(middle)) * from > 0 ? low : high) = middle;
            }
            all << curve.at((low + high) / 2);
        }
    return all;
}

QPointF pointAlong(const QPainterPath &path, double proportion) {
    const QList<Curve> curves = curvesOf(path);
    if (curves.isEmpty())
        return path.currentPosition();
    if (proportion >= 1)
        return curves.last().points[3];
    double total = 0, passed = 0;
    for (const Curve &curve : curves)
        total += curve.length;
    const double target = proportion * total;
    for (const Curve &curve : curves) {
        if (passed + curve.length >= target)
            return curve.at(curve.length > 0 ? (target - passed) / curve.length : 0);
        passed += curve.length;
    }
    return curves.last().points[3];
}

std::optional<QPointF> pointAcross(const QPainterPath &path, double x, QPointF near) {
    std::optional<QPointF> best;
    for (const QPointF &at : crossings(path, [x](QPointF point) { return point.x() - x; }))
        if (!best || QLineF(at, near).length() < QLineF(*best, near).length())
            best = at;
    return best;
}

QList<QPointF> landmarks(const World &world, const Object &object) {
    if (object.parts.isEmpty() || (object.kind != "Line" && object.kind != "plot"))
        return {};
    const QPainterPath &path = object.parts[0].path;
    QList<QPointF> all{pointAlong(path, 0), pointAlong(path, 1)};
    const Object axes = object.kind == "plot" ? world.objects.value(object.on) : Object();
    if (!isGrid(axes.kind))
        return all;
    const QTransform back = axes.coordinates.inverted();
    all << crossings(path, [&](QPointF point) { return back.map(point).y(); });
    QList<QPointF> points;
    for (const Curve &curve : curvesOf(path))
        for (int i = 0; i < 16; ++i)
            points << curve.at(i / 16.0);
    for (int i = 1; i + 1 < points.size(); ++i) {
        const QPointF a = points[i - 1], b = points[i], c = points[i + 1];
        const double before = b.y() - a.y(), after = c.y() - b.y();
        if (before * after < 0 || (before != 0 && after == 0))
            all << b;
    }
    return all;
}

double nearestAlong(const QPainterPath &path, QPointF point) {
    const QList<Curve> curves = curvesOf(path);
    double total = 0, passed = 0, best = 0;
    double nearest = std::numeric_limits<double>::infinity();
    for (const Curve &curve : curves) {
        constexpr int samples = 8;
        auto away = [&](double t) { return QLineF(curve.at(t), point).length(); };
        int close = 0;
        for (int i = 1; i <= samples; ++i)
            if (away(double(i) / samples) < away(double(close) / samples))
                close = i;
        if (away(double(close) / samples) - curve.length > nearest) {
            passed += curve.length;
            total += curve.length;
            continue;
        }
        double low = std::max(0, close - 1) / double(samples), high = std::min(samples, close + 1) / double(samples);
        for (int i = 0; i < 40; ++i) {
            const double a = low + (high - low) / 3, b = high - (high - low) / 3;
            (away(a) < away(b) ? high : low) = away(a) < away(b) ? b : a;
        }
        const double t = (low + high) / 2;
        if (away(t) < nearest) {
            nearest = away(t);
            best = passed + t * curve.length;
        }
        passed += curve.length;
        total += curve.length;
    }
    return total > 0 ? std::clamp(best / total, 0.0, 1.0) : 0;
}

std::optional<QPointF> stretchOf(const Node &function, const Object &axes) {
    World world;
    Runner runner(world);
    constexpr int samples = 1000;
    const double from = axes.range.x(), size = axes.range.y() - from;
    auto at = [&](int i) { return from + size * i / samples; };
    QList<std::optional<double>> values;
    for (int i = 0; i <= samples; ++i) {
        // Zero is where most of them end, and adding up to it misses it.
        const double x = std::abs(at(i)) < size * 1e-9 ? 0 : at(i);
        values << runner.valueAt(function, x);
    }
    int first = 0, last = -1;
    for (int i = 0; i <= samples; ++i) {
        if (!values[i])
            continue;
        int a = i, b = i;
        while (b < samples && values[b + 1])
            ++b;
        i = b;
        // Beside a gap it may run off to infinity, far from the axes.
        auto off = [&](int k) { return *values[k] < axes.heights.x() || *values[k] > axes.heights.y(); };
        while (a > 0 && a < b && off(a))
            ++a;
        while (b < samples && a < b && off(b))
            --b;
        // Of two as long, the one to the right: 1 / x is drawn above zero.
        if (b - a >= last - first) {
            first = a;
            last = b;
        }
    }
    if (last <= first)
        return {};
    // Rounded inward, so the ends still have values.
    const double left = std::ceil(at(first) * 100 - 1e-6) / 100, right = std::floor(at(last) * 100 + 1e-6) / 100;
    return left < right ? std::optional(QPointF(left, right)) : std::nullopt;
}

// `axes.plot(…)`, by its name.
bool isPlot(const Node &node) {
    return node.isMethodCall() && node.children[0].text == "plot" && node.children[0].children[0].kind == Node::Name;
}

const Node *constructorArgument(const Node &constructor, const QString &name) {
    if (const Node *node = constructor.argument(name))
        return node;
    const int place = int(positionalNames(constructor.children[0].text).indexOf(name));
    return place < 0 ? nullptr : constructor.positional().value(place);
}

const Node *chainRoot(const Node &node) {
    const Node *at = &node;
    while (at->isMethodCall() && !isPlot(*at))
        at = &at->children[0].children[0];
    return at->kind == Node::Call ? at : nullptr;
}

QList<const Node *> chainCalls(const Node &node) {
    QList<const Node *> calls;
    const Node *at = &node;
    while ((at->kind == Node::Call || at->kind == Node::Attribute) && !isPlot(*at)) {
        if (at->isMethodCall()) {
            calls.prepend(at);
            at = &at->children[0].children[0];
        } else {
            at = &at->children[0];
        }
    }
    return calls;
}

Scene Scene::read(const QString &source, const QString &wanted, int place) {
    Scene scene;
    const QList<Py::Statement> all = Py::statements(source, &scene.problem);
    if (!scene.problem.message.isEmpty())
        return scene;

    auto text = [&](const Py::Statement &statement) {
        return QStringView(source).mid(statement.start, statement.end - statement.start);
    };
    // The classes whose bases have Scene in their name, as Manim's all do.
    // One without a construct() is a base for others, unless it is all there is.
    const auto constructs = [&](int at) {
        for (int i = at + 1; i < all.size() && all[i].indent > all[at].indent; ++i)
            if (text(all[i]).startsWith(QLatin1String("def construct(")))
                return true;
        return false;
    };
    int chosen = -1;
    bool found = false;
    for (int i = 0; i < all.size(); ++i) {
        const QStringView line = text(all[i]);
        const qsizetype open = line.indexOf('(');
        if (!line.startsWith(QLatin1String("class ")) || open < 0 || !line.mid(open).contains(QLatin1String("Scene")))
            continue;
        const QString name = line.mid(6, open - 6).trimmed().toString();
        const bool whole = constructs(i);
        if (whole && !found) {
            scene.names.clear();
            scene.name.clear();
            chosen = -1;
            found = true;
        } else if (!whole && found) {
            continue;
        }
        scene.names << name;
        if (chosen < 0 || (name == wanted && (scene.name != wanted || scene.names.size() - 1 == place))) {
            chosen = i;
            scene.name = name;
            scene.which = int(scene.names.size()) - 1;
        }
    }
    if (chosen < 0)
        return scene;

    int i = chosen + 1;
    const int classIndent = all[chosen].indent;
    while (i < all.size() && all[i].indent > classIndent && !text(all[i]).startsWith(QLatin1String("def construct(")))
        ++i;
    if (i >= all.size() || all[i].indent <= classIndent || i + 1 >= all.size() || all[i + 1].indent <= all[i].indent)
        return scene;
    ++i;
    const int indent = all[i].indent;
    scene.bodyStart = all[i].start - 0;
    int lineStart = scene.bodyStart;
    while (lineStart > 0 && source[lineStart - 1] != '\n')
        --lineStart;
    scene.indent = source.mid(lineStart, scene.bodyStart - lineStart);
    scene.bodyStart = lineStart;

    World world;
    double time = 0;
    for (; i < all.size() && all[i].indent >= indent; ++i) {
        Step step = readStep(source, all[i]);
        // A block (for, if, with) and everything in it is one piece of code.
        if (text(all[i]).endsWith(':')) {
            step = Step();
            step.start = all[i].start;
            step.line = all[i].line;
            while (i + 1 < all.size() && all[i + 1].indent > indent)
                ++i;
            step.end = all[i].end;
            const QString body = source.mid(step.start, step.end - step.start);
            if (body.contains(QLatin1String("self.play")) || body.contains(QLatin1String("self.wait"))) {
                step.hidesTime = true;
                step.why = "a block; the plays inside are not timed";
            } else {
                step.why = "a block the canvas doesn't run";
            }
        }
        Runner runner(world);
        step.begin = time;
        step.duration = runner.duration(step);
        const bool durationUnread = runner.unknown;
        time += step.duration;
        runner.run(step, step.duration);
        step.sound = !runner.unknown && !durationUnread;
        step.understood = step.sound && !runner.stale;
        if (step.why.isEmpty() && !step.understood) {
            if (!runner.reason.isEmpty())
                step.why = runner.reason;
            else if (runner.stale && !runner.unknown && !durationUnread)
                step.why = "an updater from before this can't be read";
            else if (durationUnread)
                step.why = "the duration can't be read";
            else
                step.why = "the canvas can't show all of this";
        }
        if (step.hidesTime)
            scene.durationComplete = false;
        scene.steps << step;
    }
    scene.duration = time;
    return scene;
}

void Scene::playAll() const {
    if (!m_played.isEmpty() || steps.isEmpty())
        return;
    World world;
    Runner runner(world);
    m_played.reserve(steps.size());
    for (const Step &step : steps) {
        runner.run(step, step.duration);
        m_played << Played{world, runner.unknown, runner.stale};
    }
}

World Scene::at(double time) const {
    playAll();
    World world;
    bool unknown = false, stale = false;
    for (int i = 0; i < steps.size(); ++i) {
        const Step &step = steps[i];
        // At the very start of a step nothing of it has happened yet.
        if (step.timed() && time <= step.begin + 1e-9)
            break;
        if (!(step.timed() && time < step.finish())) {
            world = m_played[i].world;
            unknown = m_played[i].unknown;
            stale = m_played[i].stale;
            continue;
        }
        Runner runner(world);
        runner.unknown = unknown;
        runner.stale = stale;
        runner.run(step, std::min(time - step.begin, step.duration));
        return world;
    }
    return world;
}

const Step *Scene::definition(const QString &object, double time) const {
    const Step *last = nullptr;
    for (const Step &step : steps) {
        if (step.begin > time + 1e-6 || (step.timed() && step.begin > time - 1e-6))
            break;
        if (step.kind == Step::Define && step.name == object)
            last = &step;
    }
    return last;
}

int Scene::brokenSteps() const {
    return int(std::count_if(steps.begin(), steps.end(), [](const Step &step) { return !step.sound; }));
}

int Scene::understoodSteps() const {
    return int(std::count_if(steps.begin(), steps.end(), [](const Step &step) { return step.understood; }));
}
