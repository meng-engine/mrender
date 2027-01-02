// mrender.vector:damage — which rows of a surface a new display list changes, and which only go elsewhere.
//
// A renderer that keeps its surface between frames only needs to draw where
// the new list can differ from the last one. The tracker splits a list into
// segments by its node markers (`begin_node` … `end_node`; what lies outside
// every node is the root's) and, within a node, by its part markers
// (`begin_part` … `end_part`: a node that draws many things names each); what
// a node draws after something in it is a segment of its own, for that lies
// above. Of each it records a hash of what it draws, each thing with the part
// of its transform that is less than a pixel; the whole pixels its transform
// takes it by; the clips and layers it is in; and the device bounds of its
// draws. A pixel is what the draws over it make in their order, so against the
// last list:
//
//   - a segment with the same hash, place, clips and layers, in the same order
//     among those that stay, leaves every pixel as it was;
//   - any other damages the bounds it had and the bounds it has;
//   - what changed under an effect damages all the effect is on (it shows
//     wherever the effect takes it).
//
// Where the caller can take rows of its pixels elsewhere (`moves`), a segment
// that whole rows took — a list that scrolls — damages nothing where the
// picture's rows are taken with it: `moved()` says which, and the damage is
// then what came into view, what stays in place over or under it and is not
// the same from row to row, and what changed. That is exact for the reason a
// band is: the raster draws a thing by its transform's fraction of a pixel and
// lays it by the whole ones (mrender::raster::Apart).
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
import mrender.raster;
import mrender.display;
import :resources;

export namespace mrender {

// Rows [top, bottom) of a surface, in device pixels.
struct RowSpan {
    std::int32_t top = 0;
    std::int32_t bottom = 0;
    friend constexpr bool operator==(RowSpan a, RowSpan b) noexcept { return a.top == b.top && a.bottom == b.bottom; }
};

// Rows of the last picture that are in the new one whole rows away: the pixels of `to` are those `down` rows above them
// (below, where it is negative).
struct Moved {
    mlibs::geom::PixelRect to;
    std::int32_t           down = 0;
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return down != 0 && !to.empty(); }
    friend constexpr bool  operator==(const Moved& a, const Moved& b) noexcept { return a.to == b.to && a.down == b.down; }
};
// Takes them there, in the picture itself.
void move(mrender::raster::Surface& picture, const Moved& moved);
// The rows that are others than they were once the bands `drawn` are drawn and those rows taken, in `out`: what a picture is shown by.
void changed_rows(std::span<const RowSpan> drawn, const Moved& moved, std::vector<RowSpan>& out);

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
    // With `moves`, rows of the last picture may be told to be taken elsewhere
    // first (`moved`), and the bands are what differs after that.
    std::span<const RowSpan> update(const DisplayList& list, std::int32_t width, std::int32_t height, float scale,
                                    const Resources& resources = {}, bool moves = false);

    // The next update damages every row (the pixels were lost, or a resource
    // a list refers to by id changed underneath it).
    void invalidate() noexcept { valid_ = false; }

    // What the last update found: whether it was every row, and the damaged
    // rectangles before they became rows (for the repaint overlay and devtools).
    [[nodiscard]] bool full() const noexcept { return full_; }
    [[nodiscard]] std::span<const Rect> rects() const noexcept { return rects_; }
    // The rows of the last picture to be taken elsewhere before the bands are drawn (none: nothing is). Where there are any,
    // there is a band: a picture with none is the last one.
    [[nodiscard]] const Moved& moved() const noexcept { return moved_; }
    // After an update: the device bounds of what `node` and the nodes in it drew in that list, clipped as they are
    // drawn, every time it is drawn (empty: nothing).
    [[nodiscard]] Rect drawn(std::uint32_t node) const noexcept;

    // Bands closer than this many rows are merged (one pass over the list
    // costs more than drawing a few extra rows).
    std::int32_t merge_gap = 16;

private:
    static constexpr std::uint32_t none = ~std::uint32_t{0};

    // A clip or a layer, in the one it is in: what it does to the pixels of what is drawn in it.
    struct Scope {
        std::uint32_t parent = 0;
        std::uint64_t shape = 0;       // what it is, wherever whole pixels take it
        std::int32_t  x = 0, y = 0;    // and where they take it (a layer is nowhere)
        std::uint64_t whole = 0;       // it and all it is in, in their places
        std::uint32_t layer = none;    // itself or the nearest about it that is a layer
        bool          content = false; // a matte's second half, in the first
        mlibs::geom::PixelRect reach;  // the pixels they all let through any of
        std::int32_t  even = 0, even_end = 0;  // the rows within which each lets through what the next does
    };
    enum class Stands : std::uint8_t { other, still, moves };
    struct Segment {
        std::uint64_t part = 0;    // of a node's part: its role and id (0: the node itself)
        std::uint32_t node = 0;
        std::uint32_t run = 0;         // its first draws, or those after something in it
        std::uint32_t occurrence = 0;  // which of the same it is (one drawn twice)
        std::uint32_t order = 0;       // among all that draw (0: it draws nothing)
        std::uint64_t hash = 0;
        Rect          own;         // device bounds of its own draws (empty: none)
        Rect          subtree;     // and of everything it contains
        Rect          unclipped;   // of its draws, where all are clipped alike (`alike`)
        std::uint32_t parent = 0;
        std::uint32_t scope = 0;       // what it began in
        std::int32_t  x = 0, y = 0;    // the whole pixels the transform it began under takes it by
        bool          outside = false; // what lies outside every node
        bool          alike = true;    // no clip or layer of its own over its draws
        bool          exact = true;    // whole pixels take all it draws, byte for byte
        bool          effect = false;  // it has an effect over what it contains
        // Against the last list:
        Stands        stands = Stands::other;
        bool          same = false;    // and so in this update
        std::uint32_t before = none;   // the same segment there
        std::uint32_t anchor = 0;      // of one that moves: the innermost scope that does not
        std::int32_t  down = 0;
        [[nodiscard]] auto key() const noexcept { return std::tuple(!outside, node, part, run, occurrence); }
    };
    // A transform on the stack: what of it is less than a pixel, and the whole ones.
    struct Place {
        Affine        transform;
        std::uint64_t near = 0;
        std::int32_t  x = 0, y = 0;
    };
    // A segment being read.
    struct Opened {
        std::uint32_t segment = 0;
        std::uint32_t first = 0;     // its first run
        std::uint64_t hash = 0;
        std::uint64_t state = 0;     // the transforms and scopes its last draw was under
        bool          left = false;  // something in it was drawn since its last draw
    };
    struct Draw {
        std::uint32_t segment = 0, scope = 0;
        std::size_t   command = 0;
        Affine        transform;
    };
    struct Group {
        std::uint32_t anchor = 0;
        std::int32_t  down = 0;
        float         area = 0;
    };
    // The list's segments, in its order, into `segments_`.
    void build(const DisplayList& list, float scale, std::int32_t width, std::int32_t height, const Resources& resources);
    void match();                       // each against the one of the last list
    bool moves_from(const Scope* before, std::uint32_t was, std::uint32_t is, std::int32_t down, std::uint32_t& anchor) const;
    void measure(const DisplayList& list, const Resources& resources);  // where the draws are, of those that are other
    [[nodiscard]] Group mostly();  // the move that most of what is drawn makes (area 0: none)
    [[nodiscard]] Moved taken_by(const Group& group) const;
    void damages(const DisplayList& list, const Resources& resources, const Group& group, const Moved& moved);
    bool layers_agree(std::uint32_t was, std::uint32_t is);
    void bands(std::int32_t height);
    void add(const Rect& r);
    void add_outside(const Rect& r, const mlibs::geom::PixelRect& of);

    std::vector<Segment>       previous_, segments_;
    std::vector<std::uint32_t> previous_by_key_, by_key_;
    std::vector<Scope>         previous_scopes_, scopes_;
    std::vector<std::uint32_t> drawn_;      // the segments that draw, in the order they begin to
    std::vector<std::uint32_t> gone_;       // the last list's that this one has not
    std::vector<Draw>          draws_;
    std::vector<Opened>        open_;
    std::vector<Place>         places_;
    std::vector<std::uint32_t> layer_was_, layer_is_;  // each layer's counterpart, as the segments that stay pair them
    std::vector<Group>         groups_;
    std::vector<Rect>          rects_;
    std::vector<RowSpan>       rows_;
    Moved                      moved_;
    std::vector<Rect>          effects_on_, previous_effects_on_;  // where the lists' effects show
    std::vector<Rect>          backdrops_, backdrops_left_;  // the current list's backdrop effects' regions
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
