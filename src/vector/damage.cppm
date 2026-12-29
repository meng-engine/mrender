// mrender.vector:damage — which rows of a surface a new display list changes.
//
// A renderer that keeps its surface between frames only needs to draw where
// the new list can differ from the last one. The tracker splits a list into
// segments by its node markers (`begin_node` … `end_node`; what lies outside
// every node is the root's) and, within a node, by its part markers
// (`begin_part` … `end_part`: a node that draws many things names each), and
// records for each segment a hash of its own commands — draws, clips,
// transforms, layers, and which children it has, in order — and the device
// bounds of its own draws and of its whole subtree. Compared with the last
// list:
//
//   - a segment whose own hash changed damages its old and new subtree (its
//     clip, transform or layer may reach everything it contains);
//   - a segment that appeared or disappeared damages its subtree;
//   - what changed under an effect damages all the effect is on (it shows
//     wherever the effect takes it);
//   - a segment whose hash is the same but whose own bounds moved (its
//     context moved it) damages its old and new own bounds.
//
// Where a segment's draws are is worked out only for one whose commands or
// place are other than last time: what stays as it was costs its hash, and a
// run the list was given with an id and a revision (DisplayList::append)
// costs those two.
//
// The damage is returned as bands of whole rows: the CPU raster renders a
// band byte-for-byte as it renders the same rows of the whole surface
// (mrender::raster::Canvas::restrict_rows), so an incremental frame is exactly the
// frame a full render would give. Tests hold every backend to that.
export module mrender.vector.api:damage;

import std;
import mlibs.geom;
import mrender.display;
import :resources;

export namespace mrender {

// Rows [top, bottom) of a surface, in device pixels.
struct RowSpan {
    std::int32_t top = 0;
    std::int32_t bottom = 0;
    friend constexpr bool operator==(RowSpan a, RowSpan b) noexcept { return a.top == b.top && a.bottom == b.bottom; }
};

// The device-space bounds of a draw command under the transform `m`, generous
// enough to hold every pixel it can touch (anti-aliasing, stroke joins,
// shadow blur); nullopt for commands that draw nothing themselves (clips,
// transforms, layers, node markers). Glyph runs use the glyph source's masks
// when one is given, and a generous em box otherwise.
[[nodiscard]] std::optional<Rect> device_bounds(const Command& command, const Affine& m, GlyphSource* glyphs = nullptr);

struct LayerExtent {
    std::size_t begin=0, end=0;
    Rect content, area, output; // device coordinates under the initial transform
};
// Shared CPU/GPU/damage measurement for opt-in content-sized effect scopes.
// Transforms, actual glyph resources and nested output reach are measured
// once. A clip outside a scope constrains composition, not its source capture.
// The supplied effect scale is the output DPI, independent of object scale.
class LayerBoundsMap {
public:
    [[nodiscard]] bool measure(const DisplayList&,const Affine& initial,float effect_scale,const Resources& = {});
    [[nodiscard]] const LayerExtent* at(std::size_t push_command) const noexcept;
    [[nodiscard]] std::span<const LayerExtent> entries() const & noexcept {return entries_;}
    std::span<const LayerExtent> entries() const && = delete;
private:
    std::vector<LayerExtent> entries_;
    std::vector<std::size_t> indices_,stack_,clip_starts_;
    std::vector<Affine> transforms_;
    std::vector<Rect> clips_;
    std::vector<float> parameters_;
    bool valid_=false;
};

class DamageTracker {
public:
    // The bands of rows of a `width` × `height` surface where `list`, drawn at
    // `scale`, can differ from the list given last time: every row the first
    // time, after invalidate(), and when the size or the scale changes; none
    // when nothing changed. The span is valid until the next call.
    std::span<const RowSpan> update(const DisplayList& list, std::int32_t width, std::int32_t height, float scale,
                                    const Resources& resources = {});

    // The next update damages every row (the pixels were lost, or a resource
    // a list refers to by id changed underneath it).
    void invalidate() noexcept { valid_ = false; }

    // What the last update found: whether it was every row, and the damaged
    // rectangles before they became rows (for the repaint overlay and devtools).
    [[nodiscard]] bool full() const noexcept { return full_; }
    [[nodiscard]] std::span<const Rect> rects() const noexcept { return rects_; }
    // After an update: the device bounds of what `node` and the nodes in it drew in that list, clipped as they are
    // drawn, every time it is drawn (empty: nothing).
    [[nodiscard]] Rect drawn(std::uint32_t node) const noexcept;

    // Bands closer than this many rows are merged (one pass over the list
    // costs more than drawing a few extra rows).
    std::int32_t merge_gap = 16;

private:
    struct Segment {
        std::uint64_t part = 0;    // of a node's part: its role and id (0: the node itself)
        std::uint32_t node = 0;
        std::uint32_t occurrence = 0;  // which of the same node or part it is (one drawn twice)
        std::uint32_t order = 0;   // in the list, for telling occurrences apart
        std::uint64_t hash = 0;
        Rect          own;         // device bounds of its own draws (empty: none)
        Rect          subtree;     // and of everything it contains
        std::uint32_t parent = 0;
        std::uint32_t scopes = 0;  // of a part: how many clips, transforms and layers were open at its start
        bool          known = false;  // where it is, as last time: the same commands in the same place
        Affine        placed;      // the transform and the clip it began under
        Rect          clip;
        [[nodiscard]] auto key() const noexcept { return std::tuple(node, part, occurrence); }
    };
    // A draw of a segment's, its bounds found only where the segment is not `known`.
    struct Draw {
        std::uint32_t segment = 0;
        std::size_t   command = 0;
        Affine        transform;
        Rect          clip;
    };
    // The list's segments, by key, into `current_`.
    void build(const DisplayList& list, float scale, std::int32_t width, std::int32_t height, const Resources& resources);
    void add(const Rect& r);

    std::vector<Segment>       previous_, current_;
    std::vector<Segment>       read_;       // the segments in the list's order, as they are read
    std::vector<std::uint32_t> by_key_;
    std::vector<Draw>          draws_;
    std::vector<std::uint32_t> stack_;
    std::vector<std::uint64_t> hashers_;
    std::vector<Affine>        transforms_;
    std::vector<Rect>          clips_;
    std::vector<Rect>          rects_;
    std::vector<RowSpan>       rows_;
    std::vector<Rect>          backdrops_;  // the current list's backdrop effects' regions
    std::vector<std::uint8_t>  layer_effects_;  // of the layers open: whether each has an effect
    // Images updated in place (ImageStore::update): each drawn image's
    // revision at the last update and at this one (by id, sorted once the
    // list is read: a frame of the same images allocates nothing), and what
    // changed of them.
    std::vector<std::pair<std::uint32_t, std::uint64_t>> image_revisions_, next_image_revisions_;
    std::vector<Rect>          image_damage_;
    std::vector<mlibs::geom::PixelRect> image_changes_;
    std::vector<float>         params_;  // an effect's parameters with their defaults
    LayerBoundsMap             layer_bounds_;
    std::int32_t               width_ = 0, height_ = 0;
    float                      scale_ = 0;
    bool                       valid_ = false;
    bool                       full_ = false;
};

}  // namespace mrender
