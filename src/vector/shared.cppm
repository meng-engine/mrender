// mrender.vector:shared — what the CPU and GPU renderers read a display list
// with, written once: its paths as the rasteriser's, and where a glyph is
// drawn from (one placement for the CPU renderer, its glyph pass and the GPU
// renderer, so all ask the glyph source the same questions and put the
// answers in the same place).
module mrender.vector.api:shared;

import std;
import mlibs.geom;
import mrender.raster;
import mrender.display;
import :resources;
import :damage;

namespace mrender {

// Rows of a picture of whatever a pixel is, taken where `moved` has them: from the end they go to, so that none is written before it is read.
template <class Pixel>
void move_rows(Pixel* pixels, std::size_t stride, const Moved& moved) {
    if (!moved) return;
    const mlibs::geom::PixelRect to = moved.to;
    for (std::int32_t at = 0; at < to.height; ++at) {
        const std::int32_t y = moved.down > 0 ? to.y + to.height - 1 - at : to.y + at;
        const auto         row = [&](std::int32_t of) { return pixels + static_cast<std::size_t>(of) * stride + to.x; };
        std::memmove(row(y), row(y - moved.down), static_cast<std::size_t>(to.width) * sizeof(Pixel));
    }
}

// Where a glyph's mask is asked for and placed: one function for the bands
// and for the pass that resolves their glyphs first, so both ask the same.
inline bool simple_glyphs(const Affine& m) noexcept { return m.b == 0 && m.c == 0 && m.a == m.d && m.a > 0; }

// The largest picture made of a glyph, in pixels an em. Past it a glyph is filled from its outline (a mask would hold
// its inside, pixel by pixel, for nothing), and a glyph with colours of its own is drawn from an image of this size.
inline constexpr float largest_glyph = 2048;

// Whether a glyph has colours of its own: its layers' image, whatever outline it has besides.
inline bool coloured(GlyphSource& glyphs, FontRef font, std::uint32_t glyph) { return glyphs.mask(font, glyph, 16, {0, 0}).color != nullptr; }

// The scale such an image is made at where the list's transform is `m`.
inline float image_scale(float size, const Affine& m) noexcept {
    const float scale = m.max_scale();
    return size > 0 && size * scale > largest_glyph ? largest_glyph / size : scale;
}

struct MaskCall {
    float ix, iy;
    float size;
    Point fraction;
};

inline MaskCall mask_call(Point pen, float size, const Affine& m) noexcept {
    const auto  at = mrender::raster::apart(m);
    const Point d = at.near.apply(pen);
    const float ix = std::floor(d.x), iy = std::floor(d.y);
    return {ix + static_cast<float>(at.x), iy + static_cast<float>(at.y), size * m.a, {d.x - ix, d.y - iy}};
}

// How glyph i of a command is drawn under the list's transform m (D-68):
// through the glyph cache's masks at an exact pixel placement when nothing
// but a translation applies (the glyph's own style may move it) and it is not
// larger than masks are made, else as an
// outline (or, for a colour glyph, its image) under `outline`.
struct Placed {
    bool              mask = true;
    Point             pen;          // the glyph's origin, list coordinates
    Affine            outline;      // glyph space (ems) to device, when not a mask
    const GlyphStyle* style = nullptr;
};

inline Placed place(const DrawGlyphs& c, std::size_t i, const Affine& m) noexcept {
    const Glyph& g = c.glyphs[i];
    Placed p;
    p.pen = {c.origin.x + g.position.x, c.origin.y + g.position.y};
    if (!c.styles.empty() && !c.styles[i].plain()) p.style = &c.styles[i];
    if (!p.style || p.style->translation_only()) {
        if (p.style) p.pen = {p.pen.x + p.style->transform.e, p.pen.y + p.style->transform.f};
        p.mask = simple_glyphs(m) && c.size * m.a <= largest_glyph;
        p.outline = m * Affine::translate(p.pen.x, p.pen.y) * Affine::scale(c.size, c.size);
        return p;
    }
    p.mask = false;
    p.outline = m * Affine::translate(p.pen.x, p.pen.y) * p.style->transform * Affine::scale(c.size, c.size);
    return p;
}

// A layer's area as its effect is given it: no edge so far out that single precision cannot tell its pixels apart.
inline Rect effect_area(const Rect& layer) noexcept {
    constexpr float furthest = 1 << 22;
    if (std::abs(layer.x) <= furthest && std::abs(layer.y) <= furthest && std::abs(layer.right()) <= furthest && std::abs(layer.bottom()) <= furthest) return layer;
    const auto held = [&](float edge) { return edge == edge ? std::clamp(edge, -furthest, furthest) : 0.0f; };
    return Rect::ltrb(held(layer.x), held(layer.y), held(layer.right()), held(layer.bottom()));
}

}  // namespace mrender
