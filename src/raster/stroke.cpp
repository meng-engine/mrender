module mrender.raster.api;

import std;
import mlibs.geom;
import mlibs.math;

namespace mrender::raster {

namespace {

namespace dm = mlibs::math::det;

// Lines as the stroker walks them, flat (Polygons: points, where each line starts, whether it is closed) — the
// storage a stroke's scratch keeps, so a stroke drawn again allocates nothing.
using Lines = Polygons;

void begin_line(Lines& lines, bool closed) {
    lines.begin();
    lines.closed.back() = closed;
}
std::size_t last_line_size(const Lines& lines) { return lines.points.size() - lines.starts.back(); }
void drop_last_line(Lines& lines) {
    lines.points.resize(lines.starts.back());
    lines.starts.pop_back();
    lines.closed.pop_back();
}

float dist(Point a, Point b) { return std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)); }

// Signed area ×2 (positive: counter-clockwise in a y-up sense, clockwise on screen).
float area2(std::span<const Point> p) {
    float a = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const Point& u = p[i];
        const Point& v = p[(i + 1) % p.size()];
        a += u.x * v.y - v.x * u.y;
    }
    return a;
}

// A dot, wound the way every stroke's band is: laid over another line it adds to it, and never takes from it.
void emit_dot(Polygons& out, std::vector<Point>& poly) {
    if (poly.size() < 3) return;
    if (area2(poly) > 0) std::ranges::reverse(poly);
    out.begin();
    out.points.insert(out.points.end(), poly.begin(), poly.end());
    out.closed.back() = true;
}

// A loop as it was walked: its orientation is what makes a band (stroke_outline).
void close_into(Polygons& out, const std::vector<Point>& poly) {
    if (poly.size() < 3) return;
    out.begin();
    out.points.insert(out.points.end(), poly.begin(), poly.end());
    out.closed.back() = true;
}

// The angle an arc of radius h may turn per chord within `tolerance`:
// 2·acos(1 − tolerance / h) — the same for every arc of one stroke.
double arc_step(float h, float tolerance) {
    double ratio = std::clamp(1.0 - tolerance / std::max(h, 1e-3f), -1.0, 1.0);
    return 2.0 * dm::atan2(std::sqrt(1.0 - ratio * ratio), ratio);
}

// Points of an arc of radius h around c from angle a0 sweeping `sweep`, a
// chord at most `step` (arc_step) of turn.
void arc(std::vector<Point>& out, Point c, float h, double a0, double sweep, double step) {
    int n = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / std::max(step, 1e-3))));
    n = std::min(n, 256);
    for (int i = 0; i <= n; ++i) {
        double a = a0 + sweep * static_cast<double>(i) / n;
        out.push_back({static_cast<float>(c.x + h * dm::cos(a)), static_cast<float>(c.y + h * dm::sin(a))});
    }
}

// A point put at the end of the line being made; one that falls on the last of it adds nothing (a dash too short
// for its coordinates to tell its ends apart is a dot, not a segment without a direction).
void continue_line(Lines& lines, Point point) {
    if (lines.points.back() == point) return;
    lines.points.push_back(point);
}

// What a stroke is made for: the part of its own plane that is seen, and how a length there comes out in pixels.
struct Seen {
    double left = 0, top = 0, right = 0, bottom = 0;  // in path units, as far out as the stroke reaches
    Affine to_pixels;
    std::size_t points_a_dash = 4;  // what one dash's outline is made of
};

// The part of the segment from `a` along (dx, dy) inside `seen`, as fractions of it; false: none.
bool seen_part(const Seen& seen, Point a, double dx, double dy, double& first, double& last) {
    first = 0, last = 1;
    const auto within = [&](double from, double along, double low, double high) {
        if (along == 0) return from >= low && from <= high;
        double enter = (low - from) / along, leave = (high - from) / along;
        if (enter > leave) std::swap(enter, leave);
        first = std::max(first, enter), last = std::min(last, leave);
        return first <= last;
    };
    return within(a.x, dx, seen.left, seen.right) && within(a.y, dy, seen.top, seen.bottom);
}

// Dashes past counting — a line far longer than its pattern, most of it out of sight or far finer than a pixel.
// They are found where they are, not walked to: `dash` below makes every dash of the whole length, one after another.
//   - Only the part seen is dashed.
//   - A pattern finer than `finest` pixels is drawn as many of its cycles as reach that length, in one: the same
//     share of every pixel. (Coarser where a stroke's dashes would still be too many, up to a pixel.)
//   - Where a position along the line can no longer be told to a part of a pixel, the line is drawn whole.
// False: too many even so, and the pattern draws the lines whole.
class FarDashes {
public:
    FarDashes(const Lines& lines, std::span<const float> pattern, std::size_t cycle, double total, double start, const Seen& seen)
        : lines_(lines), pattern_(pattern), cycle_(cycle), total_(total), start_(start), seen_(seen) {}

    bool into(Lines& out) const {
        constexpr double most_points = 1 << 20;
        for (double finest = 1.0 / 8; finest <= 1; finest *= 2) {
            double dashes = 0;
            each_segment(finest, [&](const Segment& segment) {
                dashes += segment.whole ? 1 : ((segment.last - segment.first) / segment.period + 2) * static_cast<double>(cycle_) / 2;
            });
            if (dashes * static_cast<double>(seen_.points_a_dash) > most_points) continue;
            out.clear();
            bool open = false;  // the last dash reached the end of its segment: the next may carry it on
            each_segment(finest, [&](const Segment& segment) { cut(segment, open, out); });
            return true;
        }
        return false;
    }

private:
    struct Segment {
        Point from, to;
        double length = 0;
        double first = 0, last = 0;  // the part seen, from `from`
        double before = 0;           // where the segment starts in the pattern, from the line's own start
        double period = 0, times = 1;  // the pattern's length as drawn, and how many times its own that is
        bool whole = false;          // drawn without the pattern
        bool starts = false;         // the first of its line
    };

    template <class Visit>
    void each_segment(double finest, Visit&& visit) const {
        for (std::size_t line = 0; line < lines_.count(); ++line) {
            const std::span<const Point> points = lines_.polygon(line);
            if (points.size() < 2) continue;
            const std::size_t segments = lines_.closed[line] ? points.size() : points.size() - 1;
            double before = start_;
            for (std::size_t index = 0; index < segments; ++index) {
                Segment segment{.from = points[index], .to = points[(index + 1) % points.size()]};
                const double dx = static_cast<double>(segment.to.x) - segment.from.x, dy = static_cast<double>(segment.to.y) - segment.from.y;
                segment.length = std::sqrt(dx * dx + dy * dy);
                segment.before = before;
                segment.starts = index == 0;
                before += segment.length;
                double first = 0, last = 0;
                if (!(segment.length > 0) || !std::isfinite(segment.length) || !seen_part(seen_, segment.from, dx, dy, first, last)) continue;
                segment.first = first * segment.length, segment.last = last * segment.length;
                const Affine& map = seen_.to_pixels;
                const double across = map.a * dx + map.c * dy, down = map.b * dx + map.d * dy;
                const double pixels = std::sqrt(across * across + down * down) / segment.length;  // of a unit along it
                segment.times = std::max(1.0, std::floor(finest / (total_ * pixels)));
                segment.period = segment.times * total_;
                // 2^-52 of a position is what it can be told to: here, a sixty-fourth of a pixel and of the pattern.
                segment.whole = !(before < 0x1p46 * std::min(segment.period, 1 / pixels));
                visit(segment);
            }
        }
    }

    void cut(const Segment& segment, bool& open, Lines& out) const {
        const auto at = [&](double along) {
            if (along <= 0) return segment.from;
            if (along >= segment.length) return segment.to;
            const double part = along / segment.length;
            return Point{static_cast<float>(segment.from.x + (static_cast<double>(segment.to.x) - segment.from.x) * part),
                         static_cast<float>(segment.from.y + (static_cast<double>(segment.to.y) - segment.from.y) * part)};
        };
        // The dash that came to the end of the segment before, carried on over the corner.
        bool carried = open && !segment.starts && segment.first == 0;
        open = false;
        const auto draw = [&](double from, double to) {
            const double begin = std::max(from, segment.first), end = std::min(to, segment.last);
            if (carried && from <= 0) {
                carried = false;
            } else {
                begin_line(out, false);
                out.points.push_back(at(begin));
            }
            continue_line(out, at(end));
            open = to >= segment.length;
        };
        if (segment.whole) {
            draw(0, segment.length);
            return;
        }
        // Where the cycle the seen part starts in began, from the segment's start (rarely exactly 0).
        double cycle = std::floor((segment.before + segment.first) / segment.period) * segment.period - segment.before;
        for (; cycle <= segment.last; cycle += segment.period) {
            double from = cycle;
            for (std::size_t index = 0; index < cycle_ && from <= segment.last; ++index) {
                const double length = pattern_[index % pattern_.size()] * segment.times;
                const double to = from + length;
                if (index % 2 == 0) {
                    if (length > 0 ? to > segment.first && from < segment.last : from >= segment.first && from < segment.last)
                        draw(from, std::max(to, from + 1e-4));
                }
                from = to;
            }
        }
    }

    const Lines& lines_;
    std::span<const float> pattern_;
    std::size_t cycle_;
    double total_, start_;
    const Seen& seen_;
};

// Whether `lines` are cut into so many dashes that they are to be looked for where they are seen (FarDashes): from
// the lines alone, so a view that moves or grows never changes which of the two makes them.
bool past_counting(const Lines& lines, double total, std::size_t cycle) {
    constexpr double most_dashes = 1 << 14;
    double length = 0;
    for (std::size_t line = 0; line < lines.count(); ++line) {
        const std::span<const Point> points = lines.polygon(line);
        if (points.size() < 2) continue;
        for (std::size_t index = lines.closed[line] ? 0 : 1; index < points.size(); ++index) {
            const Point& from = points[index == 0 ? points.size() - 1 : index - 1];
            const float along = dist(from, points[index]);
            if (!std::isfinite(along)) return true;
            length += along;
        }
    }
    return length / total * static_cast<double>(cycle) > most_dashes;
}

// The dashes of `lines` into `out`; false (and `out` untouched): the pattern draws the lines whole.
bool dash(const Lines& lines, std::span<const float> pattern, float offset, const Seen& seen, Lines& out) {
    double total = 0;
    for (float d : pattern) {
        // This low-level API has no CSS declaration to reject. Ignore invalid
        // dashing as a whole, retaining the solid stroke, rather than walking
        // negative/NaN lengths indefinitely or emitting nonfinite geometry.
        if (!std::isfinite(d) || d < 0) return false;
        total += d;
    }
    if (pattern.empty() || total <= 0) return false;
    // Odd lists repeat twice before the on/off state repeats. Keep a logical
    // even cycle; no extra allocation or copied dash pattern is needed.
    const std::size_t cycle = pattern.size() + (pattern.size() % 2 ? pattern.size() : 0);
    if (pattern.size() % 2) total *= 2;
    double phase = std::isfinite(offset) ? dm::fmod(static_cast<double>(offset), total) : 0;
    if (phase < 0) phase += total;
    if (phase >= total) phase = 0; // rounding when a tiny negative phase is added to a large total
    if (past_counting(lines, total, cycle)) return FarDashes(lines, pattern, cycle, total, phase, seen).into(out);
    std::size_t first = 0;
    while (first < cycle && phase >= pattern[first % pattern.size()]) {
        phase -= pattern[first % pattern.size()];
        ++first;
    }
    if (first == cycle) first = 0, phase = 0;
    out.clear();
    for (std::size_t line = 0; line < lines.count(); ++line) {
        // A closed line walked back to its first point.
        const std::span<const Point> pts = lines.polygon(line);
        const std::size_t corners = pts.size();
        const std::size_t segments = corners == 0 ? 0 : lines.closed[line] ? corners : corners - 1;
        const auto at = [&](std::size_t index) { return index < corners ? pts[index] : pts[0]; };
        // Position in the pattern at the start.
        std::size_t k = first;
        float left = static_cast<float>(pattern[k % pattern.size()] - phase);
        bool on = k % 2 == 0;
        // The dash being drawn is the last line of `out` (begun where it starts, ended where it ends).
        if (on && corners > 0) {
            begin_line(out, false);
            out.points.push_back(pts[0]);
        }
        for (std::size_t i = 0; i < segments; ++i) {
            Point a = at(i), b = at(i + 1);
            float len = dist(a, b), pos = 0;
            while (len - pos > left) {
                pos += left;
                float t = len > 0 ? pos / len : 0;
                Point p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
                if (on) {
                    continue_line(out, p);
                } else {
                    begin_line(out, false);
                    out.points.push_back(p);
                }
                on = !on;
                k = (k + 1) % cycle;
                left = std::max(pattern[k % pattern.size()], 1e-4f);
            }
            left -= len - pos;
            if (on) continue_line(out, b);
        }
        if (on && corners > 0 && last_line_size(out) < 2) drop_last_line(out);
    }
    return true;
}

// The stretch of `line` from distance `from` to `to` along it, `to` past
// its length wrapping round a closed line.
void stretch(std::span<const Point> points, bool closed, double from, double to, Lines& out) {
    const std::size_t corners = points.size();
    const std::size_t segments = closed ? corners : corners - 1;
    bool begun = false;  // the piece: the last line of `out`
    double walked = 0;
    // Twice round a closed line covers any wrapped stretch.
    const std::size_t steps = closed ? 2 * segments : segments;
    for (std::size_t step = 0; step < steps && walked < to; ++step) {
        const Point& head = points[step % corners];
        const Point& tail = points[(step + 1) % corners];
        const double length = dist(head, tail);
        const double next = walked + length;
        if (next > from && length > 0) {
            const auto at = [&](double distance) {
                const float along = static_cast<float>(std::clamp((distance - walked) / length, 0.0, 1.0));
                return Point{head.x + (tail.x - head.x) * along, head.y + (tail.y - head.y) * along};
            };
            if (!begun) {
                begin_line(out, false);
                out.points.push_back(at(std::max(from, walked)));
                begun = true;
            }
            out.points.push_back(next <= to ? tail : at(to));
        }
        walked = next;
    }
}

// The trimmed part of `lines` into `out`; false (and `out` untouched): the trim keeps them whole.
bool trim(const Lines& lines, float start, float end, float offset, Lines& out) {
    const auto finite_or = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
    double first = std::clamp(finite_or(start, 0), 0.0f, 1.0f);
    double last = std::clamp(finite_or(end, 1), 0.0f, 1.0f);
    if (first > last) std::swap(first, last);
    const double shift = finite_or(offset, 0);
    if (last - first >= 1) return false;
    out.clear();
    if (last - first <= 0) return true;
    for (std::size_t index = 0; index < lines.count(); ++index) {
        const std::span<const Point> points = lines.polygon(index);
        const bool closed = lines.closed[index];
        if (points.size() < 2) continue;
        double length = 0;
        const std::size_t corners = points.size();
        const std::size_t segments = closed ? corners : corners - 1;
        for (std::size_t at = 0; at < segments; ++at) length += dist(points[at], points[(at + 1) % corners]);
        if (!(length > 0) || !std::isfinite(length)) continue;
        double from = first + shift;
        from -= std::floor(from);
        const double to = from + (last - first);
        if (closed || to <= 1) stretch(points, closed, from * length, to * length, out);
        else {  // an open line splits where the stretch passes its end
            stretch(points, closed, from * length, length, out);
            stretch(points, closed, 0, (to - 1) * length, out);
        }
    }
    return true;
}

// The part of the path's plane that `view` shows some of the stroke of: the view taken back through `m`, wider by as
// much as a stroke reaches past its line (a cap's corner, a miter's point) and a pixel for the edge's own softness.
Seen seen_of(const std::optional<PixelRect>& view, const Affine& m, const Stroke& stroke, double step) {
    constexpr double everything = std::numeric_limits<double>::infinity();
    Seen seen{-everything, -everything, everything, everything, m};
    if (stroke.cap == Cap::round) seen.points_a_dash = 2 * (std::min<std::size_t>(256, static_cast<std::size_t>(dm::pi / std::max(step, 1e-3)) + 1) + 1);
    if (!view) return seen;
    const auto back = mlibs::geom::AffineD{m.a, m.b, m.c, m.d, m.e, m.f}.inverse();
    if (!back) {  // a plane seen edge on: no part of it covers anything
        seen.left = seen.top = everything, seen.right = seen.bottom = -everything;
        return seen;
    }
    const double left = view->x - 1.0, top = view->y - 1.0;
    const double right = static_cast<double>(view->x) + view->width + 1, bottom = static_cast<double>(view->y) + view->height + 1;
    seen.left = seen.top = everything, seen.right = seen.bottom = -everything;
    for (const auto& corner : {back->apply(left, top), back->apply(right, top), back->apply(left, bottom), back->apply(right, bottom)}) {
        seen.left = std::min(seen.left, corner[0]), seen.right = std::max(seen.right, corner[0]);
        seen.top = std::min(seen.top, corner[1]), seen.bottom = std::max(seen.bottom, corner[1]);
    }
    const double reach = static_cast<double>(stroke.width) / 2 * std::max(1.5, stroke.join == Join::miter ? static_cast<double>(stroke.miter_limit) : 0.0);
    seen.left -= reach, seen.top -= reach, seen.right += reach, seen.bottom += reach;
    return seen;
}

}  // namespace

void stroke_outline(PathData path, const Affine& m, const Stroke& stroke, Polygons& out) {
    StrokeScratch scratch;
    stroke_outline(path, m, stroke, out, scratch);
}

void stroke_outline(PathData path, const Affine& m, const Stroke& stroke, Polygons& out, StrokeScratch& scratch,
                    const std::optional<PixelRect>& view) {
    float h = stroke.width / 2;
    if (!(h > 0)) return;
    float scale = m.max_scale();
    float tolerance = (1.0f / 32.0f) / (scale > 0 ? scale : 1.0f);

    Polygons& flat = scratch.flat;
    flat.clear();
    flatten(path, Affine{}, flat, tolerance);
    // Each line without its repeated points (a closed one without a last point on its first).
    Lines& cleaned = scratch.lines;
    cleaned.clear();
    for (std::size_t i = 0; i < flat.count(); ++i) {
        begin_line(cleaned, flat.closed[i]);
        const std::size_t first = cleaned.points.size();
        for (const Point& p : flat.polygon(i))
            if (cleaned.points.size() == first || dist(cleaned.points.back(), p) > 1e-6f) cleaned.points.push_back(p);
        if (flat.closed[i] && cleaned.points.size() - first > 1 && dist(cleaned.points[first], cleaned.points.back()) <= 1e-6f) cleaned.points.pop_back();
    }
    // Trimmed, then dashed: each into the other buffer.
    Lines* lines = &cleaned;
    Lines* other = &scratch.cut;
    if ((stroke.trim_start != 0 || stroke.trim_end != 1 || stroke.trim_offset != 0) &&
        trim(*lines, stroke.trim_start, stroke.trim_end, stroke.trim_offset, *other))
        std::swap(lines, other);
    const double step = arc_step(h, tolerance);
    if (!stroke.dashes.empty()) {
        const Seen seen = seen_of(view, m, stroke, step);
        if (dash(*lines, stroke.dashes, stroke.dash_offset, seen, *other)) std::swap(lines, other);
    }

    Polygons& local = scratch.local;
    local.clear();
    std::vector<Point>& poly = scratch.poly;
    std::array<std::vector<double>, 2>& angles = scratch.angles;
    for (std::size_t line = 0; line < lines->count(); ++line) {
        const std::span<const Point> p = lines->polygon(line);
        const bool closed = lines->closed[line];
        if (p.empty()) continue;
        if (p.size() == 1) {  // a dot: only round and square caps draw it
            poly.clear();
            if (stroke.cap == Cap::round) arc(poly, p[0], h, 0, dm::two_pi, step);
            else if (stroke.cap == Cap::square)
                poly = {{p[0].x - h, p[0].y - h}, {p[0].x + h, p[0].y - h}, {p[0].x + h, p[0].y + h}, {p[0].x - h, p[0].y + h}};
            emit_dot(local, poly);
            continue;
        }
        const std::size_t n = p.size();
        const std::size_t segments = closed ? n : n - 1;
        // The left normal of each segment, h long.
        std::vector<Point>& normals = scratch.normals;
        normals.clear();
        std::vector<float>& lengths = scratch.lengths;
        lengths.clear();
        for (std::size_t i = 0; i < segments; ++i) {
            const Point a = p[i], b = p[(i + 1) % n];
            const float length = dist(a, b);
            lengths.push_back(length);
            normals.push_back({-(b.y - a.y) / length * h, (b.x - a.x) / length * h});
        }
        // A segment's normal's angle on either side, each found once: a round
        // join at either end of a segment asks it with the same numbers.
        angles[0].assign(segments, std::numeric_limits<double>::quiet_NaN());
        angles[1].assign(segments, std::numeric_limits<double>::quiet_NaN());
        const auto angle = [&](std::size_t segment, float sign) {
            double& known = angles[sign > 0 ? 0 : 1][segment];
            if (known != known) known = dm::atan2(sign * normals[segment].y, sign * normals[segment].x);
            return known;
        };
        // One side's offset at the vertex between segments `in` and `out`
        // (side +1: the left normals', −1: the right), in the order the
        // side is walked: the outer side of a turn gets the join, the inner
        // side the point where its offset lines meet — or, where the
        // segments are too short for that, the vertex itself between them
        // (a pivot, as Skia's stroker does), which keeps the winding whole.
        const auto corner = [&](std::vector<Point>& side, std::size_t vertex, std::size_t in, std::size_t out_segment, float sign) {
            const Point c = p[vertex];
            const Point n0{sign * normals[in].x, sign * normals[in].y}, n1{sign * normals[out_segment].x, sign * normals[out_segment].y};
            const Point a{c.x + n0.x, c.y + n0.y}, b{c.x + n1.x, c.y + n1.y};
            const float cross = normals[in].x * normals[out_segment].y - normals[in].y * normals[out_segment].x;
            const float dot = n0.x * n1.x + n0.y * n1.y;
            if (std::abs(cross) <= 1e-6f * h * h && dot > 0) {  // straight on
                side.push_back(a);
                return;
            }
            // The left side is outer where the path turns right (cross < 0);
            // where it turns back on itself, the left side takes the join.
            const bool reversal = std::abs(cross) <= 1e-6f * h * h;
            const bool outer = reversal ? sign > 0 : sign * cross < 0;
            const float k = h * h + dot;
            if (!outer) {
                // The inner offset lines meet h·tan(θ/2) along both segments
                // from the vertex; within half of each, no two corners cross.
                const float along = k > 1e-6f ? h * std::abs(cross) / k : std::numeric_limits<float>::infinity();
                if (along <= 0.5f * std::min(lengths[in], lengths[out_segment])) {
                    side.push_back({c.x + (n0.x + n1.x) * h * h / k, c.y + (n0.y + n1.y) * h * h / k});
                } else {
                    side.push_back(a);
                    side.push_back(c);
                    side.push_back(b);
                }
                return;
            }
            // A turn so slight that the miter point lies within the tolerance
            // of the arc and of the bevel (a curve's flattened vertices, mostly):
            // every join draws it as that one point.
            if (k > 0) {
                const float cos_half = std::sqrt(k / (2 * h * h));
                if (h * (1 - cos_half * cos_half) <= tolerance * cos_half) {
                    side.push_back({c.x + (n0.x + n1.x) * h * h / k, c.y + (n0.y + n1.y) * h * h / k});
                    return;
                }
            }
            switch (stroke.join) {
            case Join::round: {
                const double a0 = angle(in, sign), a1 = angle(out_segment, sign);
                double sweep = a1 - a0;
                while (sweep > dm::pi) sweep -= dm::two_pi;
                while (sweep < -dm::pi) sweep += dm::two_pi;
                if (reversal) {  // half a turn, round the far side of the vertex
                    const Point travel{normals[in].y, -normals[in].x};
                    sweep = n0.x * travel.y - n0.y * travel.x > 0 ? dm::pi : -dm::pi;
                }
                arc(side, c, h, a0, sweep, step);
                break;
            }
            case Join::miter:
                if (k > 1e-6f) {
                    const Point miter{c.x + (n0.x + n1.x) * h * h / k, c.y + (n0.y + n1.y) * h * h / k};
                    if (dist(c, miter) <= stroke.miter_limit * h) {
                        side.push_back(miter);
                        break;
                    }
                }
                [[fallthrough]];
            case Join::bevel:
                side.push_back(a);
                side.push_back(b);
                break;
            }
        };
        if (closed) {
            // Two loops: the left side forward and the right side back, so
            // the band between them winds once and the inside not at all.
            poly.clear();
            for (std::size_t v = 0; v < n; ++v) corner(poly, v, (v + n - 1) % n, v, 1);
            close_into(local, poly);
            poly.clear();
            for (std::size_t v = n; v-- > 0;) {
                const std::size_t before = poly.size();
                corner(poly, v, (v + n - 1) % n, v, -1);
                std::reverse(poly.begin() + static_cast<std::ptrdiff_t>(before), poly.end());
            }
            close_into(local, poly);
            continue;
        }
        // One loop: the left side forward, the end cap, the right side back,
        // the start cap.
        const auto cap = [&](Point c, Point normal, Point outward) {
            switch (stroke.cap) {
            case Cap::butt:
                poly.push_back({c.x + normal.x, c.y + normal.y});
                poly.push_back({c.x - normal.x, c.y - normal.y});
                break;
            case Cap::square:
                poly.push_back({c.x + normal.x, c.y + normal.y});
                poly.push_back({c.x + normal.x + outward.x, c.y + normal.y + outward.y});
                poly.push_back({c.x - normal.x + outward.x, c.y - normal.y + outward.y});
                poly.push_back({c.x - normal.x, c.y - normal.y});
                break;
            case Cap::round: {
                // From +normal to −normal through the outward direction.
                const double a0 = dm::atan2(normal.y, normal.x);
                const float turn = normal.x * outward.y - normal.y * outward.x;
                arc(poly, c, h, a0, turn > 0 ? dm::pi : -dm::pi, step);
                break;
            }
            }
        };
        const auto direction = [&](std::size_t segment) {  // h long, along the segment
            return Point{normals[segment].y, -normals[segment].x};
        };
        poly.clear();
        poly.push_back({p[0].x + normals[0].x, p[0].y + normals[0].y});
        for (std::size_t v = 1; v + 1 < n; ++v) corner(poly, v, v - 1, v, 1);
        const Point forward = direction(segments - 1);
        cap(p[n - 1], normals[segments - 1], forward);
        for (std::size_t v = n - 1; v-- > 1;) {
            const std::size_t before = poly.size();
            corner(poly, v, v - 1, v, -1);
            std::reverse(poly.begin() + static_cast<std::ptrdiff_t>(before), poly.end());
        }
        const Point backward = direction(0);
        cap(p[0], Point{-normals[0].x, -normals[0].y}, Point{-backward.x, -backward.y});
        close_into(local, poly);
    }
    for (std::size_t i = 0; i < local.count(); ++i) {
        out.begin();
        for (const Point& q : local.polygon(i)) out.points.push_back(m.apply(q));
        out.closed.back() = true;
    }
}

void stroke_coverage(PathData path, const Stroke& stroke, const Affine& m, PixelRect clip, Coverage& out,
                     const std::optional<PixelRect>& view) {
    Polygons polygons;
    StrokeScratch scratch;
    stroke_outline(path, m, stroke, polygons, scratch, view.value_or(clip));
    Rasterizer r;
    r.rasterize(polygons, FillRule::nonzero, clip, out);
}

}  // namespace mrender::raster
