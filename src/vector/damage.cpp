module mrender.vector.api;

import std;
import mlibs.hash;
import mlibs.geom;
import mrender.raster;
import :effects;
import :shared;

namespace mrender {

namespace {

constexpr std::uint64_t fnv_basis = mlibs::hash::Fnv1a::offset;

std::uint64_t mix(std::uint64_t h, std::uint64_t v) noexcept { return mlibs::hash::Fnv1a(h).u64(v).value(); }

// A part of a node by what names it: its role and its id (never 0, the node itself).
std::uint64_t part_key(const PartFrame& part) noexcept {
    return mlibs::hash::Fnv1a().text(part.role).u64(part.role.size()).text(part.id).value() | 1;
}

Rect points_bounds(std::span<const Point> points) noexcept {
    if (points.empty()) return {};
    float l = points[0].x, t = points[0].y, r = l, b = t;
    for (const Point& p : points) {
        l = std::min(l, p.x);
        t = std::min(t, p.y);
        r = std::max(r, p.x);
        b = std::max(b, p.y);
    }
    return Rect::ltrb(l, t, r, b);
}

Rect grow(const Rect& r, float by) noexcept { return {r.x - by, r.y - by, r.width + 2 * by, r.height + 2 * by}; }

// A rectangle mapped by `m`: the box around its four corners.
Rect mapped(const Affine& m, const Rect& r) noexcept {
    if (m.b == 0 && m.c == 0) return m.map(r);
    const std::array<Point, 4> corners{m.apply({r.x, r.y}), m.apply({r.right(), r.y}), m.apply({r.x, r.bottom()}),
                                       m.apply({r.right(), r.bottom()})};
    return points_bounds(corners);
}

using mlibs::geom::PixelRect;

// The pixels of `within` that a rectangle reaches any of (none of a rectangle that is no number).
PixelRect reached(const Rect& r, const PixelRect& within) noexcept {
    const auto edge = [](float v, std::int32_t from, std::int32_t to, bool up) {
        if (!(v > static_cast<float>(from))) return from;
        if (!(v < static_cast<float>(to))) return to;
        return static_cast<std::int32_t>(up ? std::ceil(v) : std::floor(v));
    };
    const std::int32_t right = within.x + within.width, bottom = within.y + within.height;
    const std::int32_t x = edge(r.x, within.x, right, false), y = edge(r.y, within.y, bottom, false);
    return {x, y, std::max(0, edge(r.right(), within.x, right, true) - x), std::max(0, edge(r.bottom(), within.y, bottom, true) - y)};
}
Rect as_rect(const PixelRect& r) noexcept {
    return {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.width), static_cast<float>(r.height)};
}
PixelRect down_by(PixelRect r, std::int32_t down) noexcept { return r.y += down, r; }

// The rows within which each pixel of a shape is as the one in the next row: between its corners. Of a shape on the axes, in
// one colour; of the others, none.
struct Even {
    float top = 0, bottom = 0;
};
Even between_corners(const Rect& device, const CornerRadii& radii, float scale, float more = 0) noexcept {
    // A corner's curve begins as far along the edge as its smoothing takes it (mlibs.geom :rounded).
    const float along = scale * (1 + std::clamp(radii.smoothing, 0.0f, 1.0f));
    return {device.y + std::max(radii.top_left, radii.top_right) * along + more, device.bottom() - std::max(radii.bottom_left, radii.bottom_right) * along - more};
}
Even even_rows(const Command& command, const Affine& m) noexcept {
    if (m.b != 0 || m.c != 0) return {};
    const float scale = std::abs(m.d);
    const auto  plain = [](const Paint& paint) { return paint.kind == Paint::Kind::solid; };
    return std::visit(
        [&](const auto& c) -> Even {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::same_as<T, FillRect>) {
                return plain(c.paint) ? between_corners(mapped(m, placed(c, m).rect), {}, scale) : Even{};
            } else if constexpr (std::same_as<T, FillRoundRect>) {
                return plain(c.paint) ? between_corners(mapped(m, c.rect), c.radii, scale) : Even{};
            } else if constexpr (std::same_as<T, StrokeRoundRect>) {
                // From the line's inner edge, the corner's curve about its middle.
                const StrokeRoundRect stroke = placed(c, m);
                return plain(c.paint) ? between_corners(mapped(m, stroke.rect), stroke.radii, scale, stroke.width * scale) : Even{};
            } else if constexpr (std::same_as<T, BoxShadow>) {
                const float sigma = c.blur / 2 * scale;
                if (!(sigma <= raster::widest_shadow)) return Even{};
                const float spread = c.inset ? -c.spread : c.spread;
                CornerRadii radii = c.radii;
                for (float* corner : {&radii.top_left, &radii.top_right, &radii.bottom_right, &radii.bottom_left}) *corner += std::max(0.0f, spread);
                const Even shadow = between_corners(mapped(m, grow(c.rect.offset(c.offset), spread)), radii, scale, 3 * sigma + 6);
                const Even box = between_corners(mapped(m, c.rect), c.radii, scale);
                return {std::max(shadow.top, box.top), std::min(shadow.bottom, box.bottom)};
            } else {
                return Even{};
            }
        },
        command);
}

// Where a shadow draws nothing: in its box, between the corners (:raster, box_shadow_coverage). None of any other.
Rect hollow(const Command& command, const Affine& m) noexcept {
    const auto* shadow = std::get_if<BoxShadow>(&command);
    if (!shadow || shadow->inset || m.b != 0 || m.c != 0) return {};
    const Rect device = mapped(m, shadow->rect);
    const Even rows = between_corners(device, shadow->radii, std::abs(m.d));
    return rows.bottom > rows.top && device.width > 2 ? Rect::ltrb(std::ceil(device.x), rows.top, std::floor(device.right()), rows.bottom) : Rect{};
}

// Whether whole pixels take what a command draws, byte for byte.
bool taken_whole(const Command& command, const Affine& m) noexcept {
    if (const auto* text = std::get_if<DrawGlyphs>(&command))  // by its glyphs' masks; an outline is put in its place first
        return simple_glyphs(m) && text->size * m.a <= largest_glyph && std::ranges::all_of(text->styles, [](const GlyphStyle& style) { return style.plain() || style.translation_only(); });
    if (const auto* shadow = std::get_if<BoxShadow>(&command)) return shadow->blur / 2 * m.max_scale() <= raster::widest_shadow;
    return !std::holds_alternative<ExternalTexture>(command);  // a picture of someone else's, which may be another by now
}

// A transform's part that is less than a pixel.
std::uint64_t near_hash(const Affine& near) noexcept {
    const auto two = [](float a, float b) { return std::uint64_t{std::bit_cast<std::uint32_t>(a)} << 32 | std::bit_cast<std::uint32_t>(b); };
    return mix(mix(mix(fnv_basis, two(near.a, near.b)), two(near.c, near.d)), two(near.e, near.f));
}
std::uint64_t whole_hash(std::int32_t x, std::int32_t y) noexcept { return std::uint64_t{static_cast<std::uint32_t>(x)} << 32 | static_cast<std::uint32_t>(y); }

}  // namespace

void move(raster::Surface& picture, const Moved& moved) {
    if (moved) move_rows(picture.row(0), static_cast<std::size_t>(picture.width()), moved);
}

void changed_rows(std::span<const RowSpan> drawn, const Moved& moved, std::vector<RowSpan>& out) {
    out.assign(drawn.begin(), drawn.end());
    if (!moved) return;
    const RowSpan taken{moved.to.y, moved.to.y + moved.to.height};
    out.insert(std::ranges::upper_bound(out, taken.top, {}, &RowSpan::top), taken);
    std::size_t count = 0;
    for (const RowSpan band : out) {
        if (count > 0 && band.top <= out[count - 1].bottom) out[count - 1].bottom = std::max(out[count - 1].bottom, band.bottom);
        else out[count++] = band;
    }
    out.resize(count);
}

std::optional<Rect> device_bounds(const Command& command, const Affine& m, GlyphSource* glyphs) {
    // One device pixel around everything: anti-aliased edges and the rounding
    // of fractional positions.
    constexpr float aa = 1.0f;
    return std::visit(
        [&](const auto& c) -> std::optional<Rect> {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::same_as<T, FillRect>) {
                return grow(mapped(m, placed(c, m).rect), aa);
            } else if constexpr (std::same_as<T, FillRoundRect>) {
                return grow(mapped(m, c.rect), aa);
            } else if constexpr (std::same_as<T, StrokeRoundRect>) {
                const StrokeRoundRect stroke = placed(c, m);
                return grow(mapped(m, grow(stroke.rect, stroke.width / 2)), aa);
            } else if constexpr (std::same_as<T, BoxShadow>) {
                if (c.inset) return grow(mapped(m, c.rect), aa);
                // The blur reaches three standard deviations (σ = blur / 2) and the
                // box-blur approximation a few pixels more.
                const Rect shadow = grow(c.rect.offset(c.offset), std::max(0.0f, c.spread) + 1.5f * c.blur);
                return grow(mapped(m, shadow.united(c.rect)), 4 + aa);
            } else if constexpr (std::same_as<T, FillPath>) {
                return grow(mapped(m, points_bounds(c.path.points)), aa);
            } else if constexpr (std::same_as<T, StrokePath>) {
                // Miter joins reach miter_limit · width / 2; square caps √2 · width / 2.
                const float reach = c.style.width / 2 * std::max({c.style.miter_limit, 1.5f, 1.0f});
                return grow(mapped(m, grow(points_bounds(c.path.points), reach)), aa);
            } else if constexpr (std::same_as<T, DrawImage>) {
                return grow(mapped(m, c.dest), aa);
            } else if constexpr (std::same_as<T, ExternalTexture>) {
                return grow(mapped(m, c.dest), aa);
            } else if constexpr (std::same_as<T, DrawGlyphs>) {
                if (c.glyphs.empty()) return std::nullopt;
                const bool simple = simple_glyphs(m);
                if (!c.styles.empty()) {
                    // Styled glyphs (D-68): each glyph's generous em box, moved by its
                    // style about its origin, then by the list's transform.
                    Rect box;
                    for (std::size_t i = 0; i < c.glyphs.size(); ++i) {
                        const GlyphStyle& st = c.styles[i];
                        if (st.opacity <= 0) continue;
                        const Point pen{c.origin.x + c.glyphs[i].position.x, c.origin.y + c.glyphs[i].position.y};
                        const Rect em{-c.size, -1.5f * c.size, 3 * c.size, 2.25f * c.size};
                        const Affine to = m * Affine::translate(pen.x, pen.y) * st.transform;
                        box = box.empty() ? mapped(to, em) : box.united(mapped(to, em));
                    }
                    if (box.empty()) return std::nullopt;
                    return grow(box, aa);
                }
                if (glyphs && simple && c.size * m.a <= largest_glyph) {
                    // Exactly where the renderer places each glyph's mask.
                    Rect box;
                    for (const Glyph& g : c.glyphs) {
                        const MaskCall at = mask_call({c.origin.x + g.position.x, c.origin.y + g.position.y}, c.size, m);
                        const float ix = at.ix, iy = at.iy;
                        const GlyphMask gm = glyphs->mask(c.font, g.id, at.size, at.fraction);
                        mlibs::geom::PixelRect pr;
                        if (gm.color) pr = gm.color_bounds;
                        else if (gm.coverage) pr = gm.coverage->bounds;
                        else continue;
                        if (pr.empty()) continue;
                        box = box.united({ix + static_cast<float>(pr.x), iy + static_cast<float>(pr.y), static_cast<float>(pr.width),
                                          static_cast<float>(pr.height)});
                    }
                    if (box.empty()) return std::nullopt;
                    return grow(box, aa);
                }
                // Without masks: an em box generous on every side of each origin.
                float l = c.glyphs[0].position.x, t = c.glyphs[0].position.y, r = l, b = t;
                for (const Glyph& g : c.glyphs) {
                    l = std::min(l, g.position.x);
                    r = std::max(r, g.position.x);
                    t = std::min(t, g.position.y);
                    b = std::max(b, g.position.y);
                }
                const Rect em = Rect::ltrb(c.origin.x + l - c.size, c.origin.y + t - 1.5f * c.size, c.origin.x + r + 2 * c.size,
                                           c.origin.y + b + 0.75f * c.size);
                return grow(mapped(m, em), aa);
            } else {
                return std::nullopt;
            }
        },
        command);
}

// ── reading a list ──────────────────────────────────────────────────────────

void DamageTracker::build(const DisplayList& list, float scale, std::int32_t width, std::int32_t height, const Resources& resources) {
    segments_.clear(), scopes_.clear(), drawn_.clear(), draws_.clear(), open_.clear(), places_.clear();
    // Changed by every transform, clip and layer that begins or ends: a draw under the same ones as its segment's last says no more.
    std::uint64_t state = 1;
    const auto    place = [&](const Affine& m) {
        const raster::Apart at = raster::apart(m);
        places_.push_back({m, near_hash(at.near), at.x, at.y});
    };
    place(Affine::scale(scale, scale));
    const PixelRect surface{0, 0, width, height};
    scopes_.push_back({.whole = fnv_basis, .reach = surface, .even = 0, .even_end = height});
    std::uint32_t scope = 0;
    // The root: whatever is drawn outside every node.
    segments_.push_back({.x = places_.back().x, .y = places_.back().y, .outside = true});
    open_.push_back({.hash = fnv_basis});
    std::uint32_t order = 0;
    // The layers open with an effect: what is drawn in one may show anywhere in its reach.
    std::uint32_t effected = 0;
    layer_effects_.clear();
    bool bounds_measured = false;
    // Of the runs given with an id and a revision: the next one, where the one read now ends, and what stands for its commands.
    const auto    runs = list.kept_runs();
    const auto    commands = list.commands();
    std::size_t   next_run = 0, run_begins = 0, run_ends = 0, index = 0;
    std::uint64_t run_is = 0;
    const auto hash_of = [&](std::uint64_t from) { return index < run_ends ? mix(mix(from, run_is), index - run_begins) : hash_command(commands[index], from); };

    // A clip or a layer begins.
    const auto enter = [&](std::uint64_t shape, bool layer) -> Scope& {
        const Scope& in = scopes_[scope];
        const Place& at = places_.back();
        Scope next = in;
        next.parent = scope, next.content = false;
        next.shape = layer ? shape : mix(shape, at.near);
        next.x = layer ? 0 : at.x, next.y = layer ? 0 : at.y;
        next.whole = mix(mix(in.whole, next.shape), whole_hash(next.x, next.y));
        scope = static_cast<std::uint32_t>(scopes_.size());
        if (layer) next.layer = scope;
        ++state;
        return scopes_.emplace_back(next);
    };
    const auto leave = [&] {
        if (scope == 0) return;
        scope = scopes_[scope].parent;
        ++state;
    };
    const auto open = [&](std::uint32_t node, std::uint64_t part) {
        const auto at = static_cast<std::uint32_t>(segments_.size());
        segments_.push_back({.part = part, .node = node, .parent = open_.back().segment, .scope = scope, .x = places_.back().x, .y = places_.back().y});
        open_.push_back({.segment = at, .first = at, .hash = fnv_basis});
    };
    const auto close = [&] {
        const Opened ends = open_.back();
        open_.pop_back();
        Segment& closed = segments_[ends.segment];
        closed.hash = ends.hash;
        open_.back().left = true;
        // What changed under an effect shows wherever the effect takes it, which is the drawing of the node the effect is on.
        if (effected > 0) open_.back().hash = mix(mix(mix(open_.back().hash, ends.hash), whole_hash(closed.x, closed.y)), scopes_[closed.scope].whole);
    };
    // The segment of what is drawn now, its hash with what this is drawn under.
    const auto drawing = [&]() -> Opened& {
        Opened* now = &open_.back();
        if (std::exchange(now->left, false) && effected == 0 && segments_[now->segment].order != 0) {
            // Above what was drawn in it meanwhile: a run of its own.
            segments_[now->segment].hash = now->hash;
            const Segment& first = segments_[now->first];
            const Segment  next{.part = first.part, .node = first.node, .run = segments_[now->segment].run + 1, .parent = now->first, .scope = first.scope, .x = first.x, .y = first.y, .outside = first.outside};
            now->segment = static_cast<std::uint32_t>(segments_.size()), now->hash = fnv_basis, now->state = 0;
            segments_.push_back(next);
        }
        Segment& of = segments_[now->segment];
        if (of.order == 0) of.order = ++order, drawn_.push_back(now->segment);
        if (now->state != state) {
            const Place& at = places_.back();
            now->state = state;
            now->hash = mix(mix(now->hash, at.near), whole_hash(at.x - of.x, at.y - of.y));
            std::uint32_t inner = scope;
            for (; inner > of.scope; inner = scopes_[inner].parent)
                now->hash = mix(mix(now->hash, scopes_[inner].shape), scopes_[inner].layer == inner ? 0 : whole_hash(scopes_[inner].x - of.x, scopes_[inner].y - of.y));
            if (inner != of.scope) now->hash = mix(now->hash, scopes_[inner].whole);  // one that began outside it has ended in it
        }
        return *now;
    };

    for (; index < commands.size(); ++index) {
        const Command& command = commands[index];
        if (next_run < runs.size() && runs[next_run].first == index) {
            const DisplayList::KeptRun& run = runs[next_run++];
            run_is = mix(mix(fnv_basis, run.id), run.revision);
            run_begins = run.first, run_ends = run.first + run.count;
        }
        if (const auto* begin = std::get_if<BeginNode>(&command)) {
            open(begin->node, 0);
        } else if (std::holds_alternative<EndNode>(command)) {
            while (open_.size() > 1 && segments_[open_.back().segment].part != 0) close();  // a part its node left open
            if (open_.size() > 1) close();  // unbalanced: the root never ends
        } else if (const auto* part = std::get_if<BeginPart>(&command)) {
            // Under an effect a part is its node's own drawing: what of it changed shows wherever the effect takes it.
            if (part->frame && effected == 0) open(segments_[open_.back().segment].node, part_key(*part->frame));
        } else if (std::holds_alternative<EndPart>(command)) {
            if (effected == 0 && segments_[open_.back().segment].part != 0) close();
        } else if (const auto* t = std::get_if<PushTransform>(&command)) {
            place(places_.back().transform * t->transform), ++state;
        } else if (std::holds_alternative<PopTransform>(command)) {
            if (places_.size() > 1) places_.pop_back(), ++state;
        } else if (const auto* clip = std::get_if<PushClipRect>(&command)) {
            const Affine& m = places_.back().transform;
            const Rect    device = mapped(m, clip->rect);
            Scope&        is = enter(hash_of(fnv_basis), false);
            if (m.b == 0 && m.c == 0) {
                is.reach = reached(device, is.reach);
                const Even even = between_corners(device, clip->radii, std::abs(m.d));
                const PixelRect rows = reached(Rect::ltrb(0, std::ceil(even.top), 1, std::floor(even.bottom)), {0, is.even, 1, std::max(0, is.even_end - is.even)});
                is.even = rows.y, is.even_end = rows.y + rows.height;
            } else {
                is.reach = reached(grow(device, 1), is.reach), is.even_end = is.even;
            }
        } else if (const auto* shape = std::get_if<PushClipPath>(&command)) {
            const Rect device = grow(mapped(places_.back().transform, points_bounds(shape->path.points)), 1);
            Scope&     is = enter(hash_of(fnv_basis), false);
            is.reach = reached(device, is.reach), is.even_end = is.even;
        } else if (std::holds_alternative<PopClip>(command)) {
            leave();
        } else if (std::holds_alternative<PushMatte>(command)) {
            enter(hash_of(fnv_basis), true);
        } else if (std::holds_alternative<MatteContent>(command)) {
            enter(hash_of(fnv_basis), true).content = true;  // in the matte that shows it
        } else if (std::holds_alternative<PopMatte>(command)) {
            const bool content = scopes_[scope].content;
            leave();
            if (content) leave();
        } else if (std::holds_alternative<PopLayer>(command)) {
            leave();
            if (!layer_effects_.empty()) {
                effected -= layer_effects_.back();
                layer_effects_.pop_back();
            }
        } else if (const auto* layer = std::get_if<PushLayer>(&command)) {
            const bool effect = layer->effect.id != 0;
            if (effect) {
                // An effect may move pixels up to its reach outside the layer (D-68): all of that is the node's own drawing.
                const Affine& m = places_.back().transform;
                Opened&       now = drawing();
                now.hash = hash_of(now.hash);
                std::vector<float>& params = params_;
                effects().params(layer->effect, layer->params, params);
                const float reach = effects().reach(layer->effect, params) * scale + 2;
                Rect generated = grow(mapped(m, layer->bounds), reach);
                if (layer->bounds_mode == LayerBoundsMode::content) {
                    if (!bounds_measured) (void)layer_bounds_.measure(list, Affine::scale(scale, scale), scale, resources), bounds_measured = true;
                    const auto* measured = layer_bounds_.at(index);
                    generated = measured ? measured->output : as_rect(surface);
                }
                Segment&   of = segments_[now.segment];
                const Rect visible = generated.intersection(as_rect(scopes_[scope].reach));
                of.effect = true, of.exact = of.alike = false;
                if (!visible.empty()) {
                    of.own = of.own.united(visible);
                    effects_on_.push_back(visible);
                    // An effect that reads its backdrop changes when anything under it does.
                    if (const EffectInfo* info = effects().info(layer->effect); info && info->backdrop) backdrops_.push_back(visible);
                }
            }
            enter(hash_of(fnv_basis), true);
            layer_effects_.push_back(effect);
            effected += effect;
        } else if (!std::holds_alternative<NodeFrame>(command) && !std::holds_alternative<ReferenceBox>(command)) {
            const Affine& m = places_.back().transform;
            Opened&       now = drawing();
            now.hash = hash_of(now.hash);
            Segment& of = segments_[now.segment];
            of.alike = of.alike && scope == of.scope;
            of.exact = of.exact && effected == 0 && taken_whole(command, m);
            draws_.push_back({now.segment, scope, index, m});
            // An image updated in place since the last list: its command is the same, its pixels are not —
            // what changed of it, mapped from its source to where it is drawn.
            const auto* image = std::get_if<DrawImage>(&command);
            if (!image || !resources.images) continue;
            const Rect                clip = as_rect(scopes_[scope].reach);
            const std::optional<Rect> bounds = device_bounds(command, m, resources.glyphs);
            const Rect visible = bounds ? bounds->intersection(clip) : Rect{};
            if (visible.empty()) continue;
            const std::uint64_t revision = resources.images->revision(image->image);
            next_image_revisions_.emplace_back(image->image.id, revision);
            const auto seen = std::ranges::lower_bound(image_revisions_, image->image.id, {}, &std::pair<std::uint32_t, std::uint64_t>::first);
            if (seen == image_revisions_.end() || seen->first != image->image.id || seen->second == revision) continue;
            image_changes_.clear();
            if (revision < seen->second || !resources.images->changed_since(image->image, seen->second, image_changes_)) {
                image_damage_.push_back(visible);
            } else if (image->source.width > 0 && image->source.height > 0) {
                const float sx = image->dest.width / image->source.width, sy = image->dest.height / image->source.height;
                for (const auto& r : image_changes_) {
                    const Rect texels = as_rect(r).intersection(image->source);
                    if (texels.empty()) continue;
                    // A texel's neighbours are sampled with it (linear filtering): one more on each side.
                    const Rect drawn = grow(Rect{image->dest.x + (texels.x - image->source.x) * sx, image->dest.y + (texels.y - image->source.y) * sy,
                                                 texels.width * sx, texels.height * sy},
                                            std::max(sx, sy));
                    const Rect device = grow(mapped(m, drawn.intersection(image->dest)), 1).intersection(clip);
                    if (!device.empty()) image_damage_.push_back(device);
                }
            }
        }
    }
    // Close what the list left open, the root last.
    while (open_.size() > 1) close();
    segments_[open_.back().segment].hash = open_.back().hash;
    // Each node and part, its runs, and which of its occurrences (in list order).
    by_key_.resize(segments_.size());
    std::iota(by_key_.begin(), by_key_.end(), 0u);
    std::ranges::sort(by_key_, {}, [&](std::uint32_t at) { return std::tuple_cat(segments_[at].key(), std::tuple(at)); });
    for (std::size_t i = 1; i < by_key_.size(); ++i) {
        const Segment& before = segments_[by_key_[i - 1]];
        Segment&       here = segments_[by_key_[i]];
        if (before.outside == here.outside && before.node == here.node && before.part == here.part && before.run == here.run) here.occurrence = before.occurrence + 1;
    }
}

// ── against the last ────────────────────────────────────────────────────────

// Whether whole rows, `down` of them, take what is drawn in the scope `was` of the last list to where the scope `is` has it: each
// clip and layer is the same, taken with it or in its place, and from one that is in its place outward all are (`anchor`).
bool DamageTracker::moves_from(const Scope* before, std::uint32_t was, std::uint32_t is, std::int32_t down, std::uint32_t& anchor) const {
    for (;; was = before[was].parent, is = scopes_[is].parent) {
        const Scope &a = before[was], &b = scopes_[is];
        if (a.whole == b.whole) return anchor = is, true;
        if (was == 0 || is == 0 || a.shape != b.shape) return false;
        if (a.x != b.x || (b.layer != is && a.y + down != b.y)) return false;
    }
}

void DamageTracker::match() {
    gone_.clear();
    std::size_t i = 0, j = 0;
    while (i < previous_by_key_.size() || j < by_key_.size()) {
        const Segment* before = i < previous_by_key_.size() ? &previous_[previous_by_key_[i]] : nullptr;
        Segment*       here = j < by_key_.size() ? &segments_[by_key_[j]] : nullptr;
        if (!here || (before && before->key() < here->key())) {
            if (before->order != 0) gone_.push_back(previous_by_key_[i]);
            ++i;
            continue;
        }
        ++j;
        if (!before || here->key() < before->key()) continue;
        here->before = previous_by_key_[i++];
        if (here->order == 0 || before->order == 0 || here->hash != before->hash) continue;
        if (here->x == before->x && here->y == before->y && scopes_[here->scope].whole == previous_scopes_[before->scope].whole) {
            here->stands = Stands::still;
            here->own = before->own, here->unclipped = before->unclipped;
        } else if (here->exact && here->x == before->x && here->y != before->y &&
                   moves_from(previous_scopes_.data(), before->scope, here->scope, here->y - before->y, here->anchor)) {
            here->stands = Stands::moves, here->down = here->y - before->y;
            // Where its clips stay, it is where it was and `down`.
            if (here->alike && here->anchor == here->scope) {
                here->unclipped = before->unclipped;
                here->unclipped.y += static_cast<float>(here->down);
                here->own = here->unclipped.intersection(as_rect(scopes_[here->scope].reach));
            }
        }
    }
}

void DamageTracker::measure(const DisplayList& list, const Resources& resources) {
    const auto commands = list.commands();
    for (const Draw& draw : draws_) {
        Segment& of = segments_[draw.segment];
        if (of.stands == Stands::still || (of.stands == Stands::moves && of.alike && of.anchor == of.scope)) continue;
        const auto bounds = device_bounds(commands[draw.command], draw.transform, resources.glyphs);
        if (!bounds) continue;
        of.unclipped = of.unclipped.united(*bounds);
        if (const Rect visible = bounds->intersection(as_rect(scopes_[draw.scope].reach)); !visible.empty()) of.own = of.own.united(visible);
    }
    // A segment after the one it is in: each one's whole into that, from the last.
    for (std::size_t at = segments_.size(); at-- > 0;) {
        segments_[at].subtree = segments_[at].subtree.united(segments_[at].own);
        if (at > 0) segments_[segments_[at].parent].subtree = segments_[segments_[at].parent].subtree.united(segments_[at].subtree);
    }
}

Rect DamageTracker::drawn(std::uint32_t node) const noexcept {
    Rect all;
    for (const Segment& segment : previous_)
        if (!segment.outside && segment.node == node) all = all.united(segment.subtree);
    return all;
}

// ── what moved ──────────────────────────────────────────────────────────────

DamageTracker::Group DamageTracker::mostly() {
    groups_.clear();
    for (const std::uint32_t at : drawn_) {
        const Segment& here = segments_[at];
        if (here.stands != Stands::moves || here.own.empty()) continue;
        auto group = std::ranges::find_if(groups_, [&](const Group& g) { return g.anchor == here.anchor && g.down == here.down; });
        if (group == groups_.end()) {
            if (groups_.size() == 8) continue;  // a picture that goes so many ways is drawn
            group = groups_.insert(group, {here.anchor, here.down});
        }
        group->area += here.own.width * here.own.height;
    }
    const auto most = std::ranges::max_element(groups_, {}, &Group::area);
    return most == groups_.end() ? Group{} : *most;
}

// The pixels such a move takes: within the rows its clips leave alike, as many as stay in them.
Moved DamageTracker::taken_by(const Group& group) const {
    if (!(group.area > 0)) return {};
    const Scope&       in = scopes_[group.anchor];
    const std::int32_t top = std::max(in.even, in.even + group.down), bottom = std::min(in.even_end, in.even_end + group.down);
    constexpr std::int32_t worth = 32;  // rows: fewer are drawn as soon
    if (bottom - top < worth || in.reach.width <= 0) return {};
    const Moved moved{{in.reach.x, top, in.reach.width, bottom - top}, group.down};
    // An effect has its pixels from more places than one.
    const Rect to = as_rect(moved.to), from = as_rect(down_by(moved.to, -moved.down));
    const auto apart = [&](const std::vector<Rect>& on) { return std::ranges::none_of(on, [&](const Rect& r) { return !r.intersection(to).empty() || !r.intersection(from).empty(); }); };
    return apart(effects_on_) && apart(previous_effects_on_) ? moved : Moved{};
}

// Whether two scopes' layers are each other's in every pair so far: what is blended together stays together.
bool DamageTracker::layers_agree(std::uint32_t was, std::uint32_t is) {
    const auto walk = [&](auto each) {
        std::uint32_t a = previous_scopes_[was].layer, b = scopes_[is].layer;
        for (; a != none && b != none; a = previous_scopes_[previous_scopes_[a].parent].layer, b = scopes_[scopes_[b].parent].layer)
            if (!each(a, b)) return false;
        return a == b;
    };
    if (!walk([&](std::uint32_t a, std::uint32_t b) { return (layer_is_[a] == none || layer_is_[a] == b) && (layer_was_[b] == none || layer_was_[b] == a); })) return false;
    return walk([&](std::uint32_t a, std::uint32_t b) { return layer_is_[a] = b, layer_was_[b] = a, true; });
}

void DamageTracker::add(const Rect& r) {
    if (!r.empty()) rects_.push_back(r);
}

void DamageTracker::add_outside(const Rect& r, const PixelRect& of) {
    const Rect within = as_rect(of);
    if (r.intersection(within).empty()) return add(r);
    add(Rect::ltrb(r.x, r.y, r.right(), within.y));
    add(Rect::ltrb(r.x, within.bottom(), r.right(), r.bottom()));
    const float top = std::max(r.y, within.y), bottom = std::min(r.bottom(), within.bottom());
    add(Rect::ltrb(r.x, top, within.x, bottom));
    add(Rect::ltrb(within.right(), top, r.right(), bottom));
}

// The rectangles that differ from the last picture once `moved` is taken to its place.
void DamageTracker::damages(const DisplayList& list, const Resources& resources, const Group& group, const Moved& moved) {
    rects_.clear();
    for (const Rect& r : image_damage_) add(r);
    const PixelRect& to = moved.to;
    const PixelRect  from = down_by(to, -moved.down);
    const Rect       both = as_rect(to).united(as_rect(from));
    // What was drawn in the last picture: where it was, and where its rows were taken.
    const auto had = [&](const Rect& r) {
        if (!moved) return add(r);
        add_outside(r, to);
        add(r.offset({0, static_cast<float>(moved.down)}).intersection(as_rect(to)));
    };
    layer_is_.assign(previous_scopes_.size(), none), layer_was_.assign(scopes_.size(), none);
    std::uint32_t last = 0;
    bool          stays = false;  // over or under what is taken
    for (const std::uint32_t at : drawn_) {
        Segment&       here = segments_[at];
        const Segment* before = here.before == none ? nullptr : &previous_[here.before];
        const bool     taken = moved && here.stands == Stands::moves && here.down == group.down && here.anchor == group.anchor;
        here.same = before && (here.stands == Stands::still || taken) && before->order > last && layers_agree(before->scope, here.scope);
        if (!here.same) {
            add(here.effect ? here.subtree : here.own);
            if (before) had(before->effect ? before->subtree : before->own);
            continue;
        }
        last = before->order;
        if (taken) {
            // All of it but what its clips let through of it in their first and last rows.
            add_outside(here.own, to);
            add_outside(before->own, to);
        } else if (moved && !here.own.intersection(both).empty()) {
            stays = true;
        } else {
            here.same = false;  // not looked at below
        }
    }
    for (const Segment& here : segments_)
        if (here.order == 0 && here.before != none && previous_[here.before].order != 0) had(previous_[here.before].effect ? previous_[here.before].subtree : previous_[here.before].own);
    for (const std::uint32_t at : gone_) had(previous_[at].effect ? previous_[at].subtree : previous_[at].own);
    if (!stays) return;
    // What stays in its place where rows were taken is there twice: where it is, and where they took it. A shape that is the
    // same from row to row is nothing of either but at its ends.
    const auto commands = list.commands();
    for (const Draw& draw : draws_) {
        const Segment& of = segments_[draw.segment];
        if (!of.same || of.stands != Stands::still) continue;
        const auto bounds = device_bounds(commands[draw.command], draw.transform, resources.glyphs);
        if (!bounds) continue;
        const Scope&    in = scopes_[draw.scope];
        const PixelRect reach = reached(*bounds, in.reach);
        if (reach.empty() || as_rect(reach).intersection(both).empty() || hollow(commands[draw.command], draw.transform).intersection(both) == both) continue;
        const Even         even = even_rows(commands[draw.command], draw.transform);
        const std::int32_t end = reach.y + reach.height;
        const PixelRect    alike = reached(Rect::ltrb(0, std::ceil(even.top), 1, std::floor(even.bottom)), {0, std::max(reach.y, in.even), 1, std::max(0, std::min(end, in.even_end) - std::max(reach.y, in.even))});
        const auto         ends = [&](std::int32_t first, std::int32_t past) {
            first += std::min(0, moved.down), past += std::max(0, moved.down);
            if (past > first) add(as_rect({reach.x, first, reach.width, past - first}).intersection(as_rect(to)));
        };
        if (alike.height <= 0) ends(reach.y, end);
        else ends(reach.y, alike.y), ends(alike.y + alike.height, end);
    }
}

void DamageTracker::bands(std::int32_t height) {
    // A backdrop effect any damage reaches is damaged whole (D-64), and so
    // may reach another.
    backdrops_left_ = backdrops_;
    for (bool grew = !full_; grew;) {
        grew = false;
        for (Rect& b : backdrops_left_) {
            if (b.empty()) continue;
            if (std::ranges::any_of(rects_, [&](const Rect& r) { return !r.intersection(b).empty(); })) {
                add(b);
                b = {};
                grew = true;
            }
        }
    }
    // Rectangles to bands of whole rows, merged when they touch or nearly do.
    rows_.clear();
    for (const Rect& r : rects_) {
        const auto top = static_cast<std::int32_t>(std::clamp(std::floor(r.y), 0.0f, static_cast<float>(height)));
        const auto bottom = static_cast<std::int32_t>(std::clamp(std::ceil(r.bottom()), 0.0f, static_cast<float>(height)));
        if (bottom > top) rows_.push_back({top, bottom});
    }
    std::ranges::sort(rows_, {}, &RowSpan::top);
    std::size_t n = 0;
    for (const RowSpan& r : rows_) {
        if (n > 0 && r.top <= rows_[n - 1].bottom + merge_gap) rows_[n - 1].bottom = std::max(rows_[n - 1].bottom, r.bottom);
        else rows_[n++] = r;
    }
    rows_.resize(n);
}

std::span<const RowSpan> DamageTracker::update(const DisplayList& list, std::int32_t width, std::int32_t height, float scale,
                                               const Resources& resources, bool moves) {
    rects_.clear(), backdrops_.clear(), image_damage_.clear(), next_image_revisions_.clear();
    std::swap(effects_on_, previous_effects_on_), effects_on_.clear();
    moved_ = {};
    full_ = !valid_ || width != width_ || height != height_ || scale != scale_;
    build(list, scale, width, height, resources);
    std::ranges::sort(next_image_revisions_);  // by id (an image drawn twice has one revision a frame)
    image_revisions_.swap(next_image_revisions_);
    if (!full_) match();
    measure(list, resources);
    if (full_) {
        add({0, 0, static_cast<float>(width), static_cast<float>(height)});
        bands(height);
    } else {
        const Group group = moves ? mostly() : Group{};
        moved_ = taken_by(group);
        damages(list, resources, group, moved_);
        bands(height);
        if (moved_) {
            // Worth it where most of the rows that are taken stay as they came.
            std::int32_t drawn = 0;
            for (const RowSpan& band : rows_) drawn += std::max(0, std::min(band.bottom, moved_.to.y + moved_.to.height) - std::max(band.top, moved_.to.y));
            if (drawn * 4 > moved_.to.height * 3) {
                moved_ = {};
                damages(list, resources, {}, {});
                bands(height);
            } else if (rows_.empty()) {  // nothing came into view: the row that could have
                const std::int32_t came = moved_.down > 0 ? moved_.to.y - 1 : moved_.to.y + moved_.to.height;
                rows_.push_back({came, came + 1});
            }
        }
    }
    previous_.swap(segments_), previous_by_key_.swap(by_key_), previous_scopes_.swap(scopes_);
    width_ = width;
    height_ = height;
    scale_ = scale;
    valid_ = true;
    return rows_;
}

}  // namespace mrender
