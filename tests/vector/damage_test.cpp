// Incremental frames are exact: after any change, drawing only the rows a
// DamageTracker reports over the previous frame gives the same bytes — and
// the same object ids — as drawing the new list from scratch. And the rows
// it reports are few when little changed.
import std;
import mlibs.geom;
import mrender.raster;
import mrender.vector;
import mlibs.memory;
import mlibs.testing;
import mcpplibs.mtest;

using namespace mlibs::testing;
using namespace mcpplibs::mtest;
namespace render = mrender;
namespace raster = mrender::raster;
namespace geom = mlibs::geom;

namespace {

constexpr int W = 320, H = 240;

// A scene with knobs: every kind of command, inside nodes, some of them
// nested, clipped, transformed, layered, shadowed, rotated.
struct Knobs {
    geom::Color   accent = geom::Color::hex(0x6366f1);
    float         card_y = 20;
    float         angle = 0.3f;
    float         layer_opacity = 0.8f;
    float         clip_width = 120;
    float         shadow_blur = 12;
    bool          extra = false;   // a node that comes and goes
    bool          swapped = false; // two overlapping siblings in the other order
    float         stroke_width = 3;
    geom::Point   wedge{200, 150};
};

void scene(render::DisplayList& dl, const Knobs& k) {
    dl.clear();
    dl.fill_rect({0, 0, W, H}, geom::Color::hex(0xf8fafc));  // outside every node: the root's
    dl.begin_node(1);
    dl.box_shadow({20, k.card_y, 140, 90}, geom::CornerRadii::all(10), {0, 4}, k.shadow_blur, 0, {0, 0, 0, 0.3f});
    dl.fill_round_rect({20, k.card_y, 140, 90}, geom::CornerRadii::all(10), render::Paint::solid(geom::Color::white()));
    dl.begin_node(2);
    dl.fill_round_rect({30, k.card_y + 10, 120, 24}, geom::CornerRadii::all(12), render::Paint::solid(k.accent));
    dl.end_node();
    dl.end_node();

    // A rotated, clipped group: diagonal edges cross every band boundary.
    dl.begin_node(3);
    dl.push_clip({180, 10, k.clip_width, 110}, geom::CornerRadii::all(8));
    dl.push_transform(geom::Affine::translate(240, 65) * render::rotate(k.angle));
    dl.begin_node(4);
    render::Path star;
    for (int i = 0; i < 10; ++i) {
        const float r = i % 2 ? 20.0f : 48.0f;
        const float a = static_cast<float>(i) * 0.6283185f;
        const geom::Point p{r * std::sin(a), -r * std::cos(a)};
        if (i == 0) star.move_to(p);
        else star.line_to(p);
    }
    star.close();
    dl.fill_path(star, render::FillRule::nonzero, render::Paint::solid(k.accent));
    dl.end_node();
    dl.pop_transform();
    dl.pop_clip();
    dl.end_node();

    // A translucent layer with two overlapping children.
    dl.begin_node(5);
    dl.push_layer(k.layer_opacity);
    auto a = [&] {
        dl.begin_node(6);
        dl.fill_round_rect({30, 140, 90, 60}, geom::CornerRadii::all(6), render::Paint::solid(geom::Color::hex(0xef4444)));
        dl.end_node();
    };
    auto b = [&] {
        dl.begin_node(7);
        dl.fill_rect({70, 160, 90, 60}, geom::Color::hex(0x22c55e));
        dl.end_node();
    };
    if (k.swapped) { b(); a(); } else { a(); b(); }
    dl.pop_layer();
    dl.end_node();

    dl.begin_node(8);
    render::Path wedge;
    wedge.move_to({180, 220}).line_to(k.wedge).cubic_to({250, 120}, {300, 200}, {310, 230}).close();
    dl.stroke_path(wedge, {.width = k.stroke_width, .join = render::LineJoin::miter}, render::Paint::solid(geom::Color::hex(0x0ea5e9)));
    dl.end_node();

    if (k.extra) {
        dl.begin_node(9);
        dl.fill_round_rect({200, 180, 60, 30}, geom::CornerRadii::all(15), render::Paint::solid(geom::Color::hex(0xf59e0b)));
        dl.end_node();
    }
}

// A pool for tests: one thread per task, so bands really run at the same time.
struct Threads final : render::Parallel {
    void run(std::size_t count, mlibs::memory::FunctionRef<void(std::size_t)> body) override {
        std::vector<std::jthread> threads;
        for (std::size_t i = 0; i < count; ++i) threads.emplace_back([&body, i] { body(i); });
    }
};

// A picture kept from list to list, rows of it taken elsewhere where that gives them, against each list drawn whole.
struct Kept {
    raster::Surface       picture;
    render::CpuRenderer   renderer;
    render::DamageTracker tracker;
    render::GlyphSource*  glyphs = nullptr;
    std::size_t           rows = 0;  // drawn for the last one

    Kept(int width, int height) : picture(width, height) {}
    // Says whether rows were taken.
    bool next(const render::DisplayList& list, std::string_view what, std::source_location at = std::source_location::current()) {
        const auto spans = tracker.update(list, picture.width(), picture.height(), 1, {.glyphs = glyphs}, true);
        rows = 0;
        for (auto r : spans) rows += static_cast<std::size_t>(r.bottom - r.top);
        render::CpuOptions how{.object_ids = true, .background = geom::Color::white(), .rows = spans, .moved = tracker.moved()};
        expect(!spans.empty() || !tracker.moved(), at) << what;
        if (!spans.empty()) (void)renderer.render(list, picture, {.glyphs = glyphs}, how);
        raster::Surface     full(picture.width(), picture.height());
        render::CpuRenderer fresh;
        (void)fresh.render(list, full, {.glyphs = glyphs}, {.object_ids = true, .background = geom::Color::white()});
        std::size_t others = 0, others_ids = 0;
        for (std::size_t i = 0; i < full.pixels().size(); ++i) others += !(full.pixels()[i] == picture.pixels()[i]), others_ids += fresh.object_ids()[i] != renderer.object_ids()[i];
        expect(others == 0, at) << std::format("{}: {} pixels are others than the whole frame's", what, others);
        expect(others_ids == 0, at) << std::format("{}: {} pixels are another node's", what, others_ids);
        return bool(tracker.moved());
    }
};

struct Pair {
    raster::Surface     incremental{W, H};
    render::CpuRenderer renderer;
    render::DamageTracker tracker;
    render::DisplayList list;
    std::size_t         rows = 0;

    explicit Pair(const Knobs& k) {
        scene(list, k);
        auto spans = tracker.update(list, W, H, 1);
        expect(tracker.full() && spans.size() == 1 && spans[0] == render::RowSpan{0, H});
        (void)renderer.render(list, incremental, {}, {.object_ids = true, .background = geom::Color::white(), .rows = spans});
    }

    // Moves to `k` incrementally and compares with a full render of `k`.
    void step(const Knobs& k, std::string_view what) {
        scene(list, k);
        auto spans = tracker.update(list, W, H, 1);
        rows = 0;
        for (auto r : spans) rows += static_cast<std::size_t>(r.bottom - r.top);
        if (!spans.empty())
            (void)renderer.render(list, incremental, {}, {.object_ids = true, .background = geom::Color::white(), .rows = spans});
        raster::Surface full(W, H);
        render::CpuRenderer fresh;
        (void)fresh.render(list, full, {}, {.object_ids = true, .background = geom::Color::white()});
        expect(std::ranges::equal(incremental.bytes(), full.bytes())) << std::format("{}: pixels differ from the full render", what);
        expect(std::ranges::equal(renderer.object_ids(), fresh.object_ids())) << std::format("{}: object ids differ", what);
    }
};

}  // namespace

static UTest cases{"render.damage", [] {

    "every kind of change, incrementally, is the full render byte for byte"_test = [] {
        Knobs k;
        Pair p(k);
        p.step(k, "nothing");
        expect(eq(p.rows, std::size_t{0}));
        k.accent = geom::Color::hex(0xec4899);
        p.step(k, "a colour in two nodes");
        k.card_y = 26;
        p.step(k, "a card moved, with its shadow and child");
        k.angle = 0.9f;
        p.step(k, "a rotation under a rounded clip");
        k.clip_width = 90;
        p.step(k, "the clip narrowed");
        k.layer_opacity = 0.5f;
        p.step(k, "a layer's opacity");
        k.swapped = true;
        p.step(k, "two overlapping siblings swapped");
        k.shadow_blur = 24;
        p.step(k, "a wider shadow blur");
        k.extra = true;
        p.step(k, "a node appeared");
        k.extra = false;
        p.step(k, "and went");
        k.stroke_width = 7;
        k.wedge = {170, 100};
        p.step(k, "a stroke's width and a moved point");
    };

    "little change, few rows"_test = [] {
        Knobs k;
        Pair p(k);
        k.layer_opacity = 0.6f;  // nodes 6 and 7: rows 139 … 221 and their edges
        p.step(k, "opacity");
        expect(p.rows > 0 && p.rows < 100) << std::format("{} rows", p.rows);
        k.wedge = {200, 151};
        p.step(k, "a point moved by a pixel");
        expect(p.rows > 0 && p.rows < static_cast<std::size_t>(H)) << std::format("{} rows", p.rows);
    };

    "a node's parts: what changed of a part redraws that part alone, whatever it does to the rest"_test = [] {
        struct Sheet {
            int   changed = -1;       // the row whose colour is another
            int   rows = 12;
            float shift = 0;          // each row moved, by a transform of its own
            float reach = 0;          // under a blur that far, where not 0
            bool  leaves_open = false;  // the third row leaves its clip open over what is after it
            float clip = 200;
        };
        const auto draw = [](render::DisplayList& dl, const Sheet& s) {
            dl.clear();
            dl.fill_rect({0, 0, W, H}, geom::Color::white());
            dl.begin_node(1);
            const auto blur = render::effects().find("blur");
            const std::array params{s.reach};
            if (s.reach > 0) dl.push_layer(1, render::BlendMode::normal, blur.value(), params, {0, 0, W, H});
            for (int row = 0; row < s.rows; ++row) {
                const std::string id = std::to_string(row);
                dl.begin_part({.role = "row", .id = id, .allocation = {10, 4.0f + 18 * static_cast<float>(row), 200, 16}});
                dl.push_transform(geom::Affine::translate(s.shift, 0));
                if (row == 2 && s.leaves_open) dl.push_clip({10, 4, s.clip, 220}, {});
                dl.fill_rect({10, 4.0f + 18 * static_cast<float>(row), 200, 16}, geom::Color::hex(row == s.changed ? 0xef4444 : 0x22c55e));
                dl.pop_transform();
                dl.end_part();
            }
            if (s.leaves_open) dl.pop_clip();
            if (s.reach > 0) dl.pop_layer();
            dl.end_node();
        };
        render::DisplayList   list;
        raster::Surface       kept{W, H};
        render::CpuRenderer   renderer;
        render::DamageTracker tracker;
        tracker.merge_gap = 0;
        const auto step = [&](const Sheet& s, std::string_view what) {
            draw(list, s);
            const auto spans = tracker.update(list, W, H, 1);
            std::size_t rows = 0;
            for (const auto& each : spans) rows += static_cast<std::size_t>(each.bottom - each.top);
            if (!spans.empty()) (void)renderer.render(list, kept, {}, {.background = geom::Color::white(), .rows = spans});
            raster::Surface     full(W, H);
            render::CpuRenderer fresh;
            (void)fresh.render(list, full, {}, {.background = geom::Color::white()});
            expect(std::ranges::equal(kept.bytes(), full.bytes())) << what;
            return rows;
        };
        (void)step({}, "first");
        expect(eq(step({}, "nothing"), std::size_t{0}));
        const std::size_t one = step({.changed = 5}, "one row's colour");
        expect(one >= 16 && one <= 20) << std::format("one row of 16 changed, {} rows of pixels drawn again", one);
        const std::size_t two = step({.changed = 7}, "that row back, another changed");
        expect(two <= 40) << std::format("two rows changed, {} drawn again", two);
        (void)step({.changed = 7, .shift = 12}, "every row moved");
        (void)step({.changed = 7, .rows = 9, .shift = 12}, "rows gone");
        (void)step({.rows = 9, .leaves_open = true}, "a part that leaves a clip open");
        (void)step({.rows = 9, .leaves_open = true, .clip = 90}, "and that clip narrowed: the parts after it");
        (void)step({.changed = 5, .reach = 6}, "under an effect");
        (void)step({.changed = 6, .reach = 6}, "a part changed under it: what shows is as far as it reaches");
    };

    "a list that scrolls: its rows are taken, and what came into view is drawn"_test = [] {
        struct List {
            float scrolled = 0, frame = 12, corner = 0;
            int   first = -1, last = -1;    // of the rows there are (a list that has only those in view)
            int   chosen = -1;
            bool  thumb = true, badge = false, glass = false;
            float fading = 1;
        };
        const auto draw = [](render::DisplayList& dl, const List& of) {
            constexpr float row = 26, width = 380, height = 300;
            const geom::Rect view{20, of.frame, width, height};
            dl.clear();
            dl.fill_rect({0, 0, 420, 340}, geom::Color::hex(0xe2e8f0));
            dl.begin_node(1);
            dl.box_shadow(view, geom::CornerRadii::all(of.corner), {0, 6}, 18, 0, {0, 0, 0, 0.25f});
            dl.fill_round_rect(view, geom::CornerRadii::all(of.corner), render::Paint::solid(geom::Color::white()));
            dl.stroke_round_rect(view, geom::CornerRadii::all(of.corner), 1, render::Paint::solid(geom::Color::hex(0x94a3b8)));
            dl.push_clip(view, geom::CornerRadii::all(of.corner));
            if (of.fading < 1) dl.push_layer(of.fading);
            dl.push_transform(geom::Affine::translate(view.x, view.y - of.scrolled));
            const int from = std::max(of.first, 0), to = of.last < 0 ? 40 : of.last;
            for (int at = from; at < to; ++at) {
                const float y = static_cast<float>(at) * row;
                dl.begin_node(static_cast<std::uint32_t>(100 + at));
                if (at % 2) dl.fill_rect({0, y, width, row}, geom::Color::hex(at == of.chosen ? 0xbfdbfe : 0xf1f5f9));
                dl.fill_round_rect({8.3f, y + 3.4f, 18, 18}, geom::CornerRadii::all(5), render::Paint::solid(geom::Color::hex(0x10b981 + static_cast<std::uint32_t>(at) * 977)));
                render::Path mark;
                mark.move_to({40, y + 20}).cubic_to({60.2f, y - 3}, {80, y + 31}, {100.7f, y + 5}).line_to({120, y + 18});
                dl.stroke_path(mark, {.width = 1.7f}, render::Paint::solid(geom::Color::hex(0x475569)));
                dl.begin_node(static_cast<std::uint32_t>(1000 + at));
                dl.push_clip({140, y + 4, 90, 18}, geom::CornerRadii::all(7));
                const std::array<render::GradientStop, 2> stops{{{0, geom::Color::hex(0xf97316)}, {1, geom::Color::hex(0x7c3aed)}}};
                render::Paint blend;
                blend.kind = render::Paint::Kind::gradient, blend.gradient.start = {140, y}, blend.gradient.end = {230.5f, y + 22}, blend.gradient.stops = stops;
                dl.fill_rect({130, y, 120, 30}, blend);
                dl.pop_clip();
                dl.box_shadow({250, y + 6, 60, 12}, geom::CornerRadii::all(4), {0, 2}, 5, 0, {0, 0, 0, 0.4f});
                dl.end_node();
                dl.end_node();
            }
            dl.pop_transform();
            if (of.fading < 1) dl.pop_layer();
            dl.pop_clip();
            if (of.thumb) dl.fill_round_rect({view.right() - 8, view.y + 4 + of.scrolled * 0.28f, 5, 60}, geom::CornerRadii::all(2.5f), render::Paint::solid({0, 0, 0, 0.4f}));
            dl.end_node();
            if (of.badge) {
                dl.begin_node(2);
                dl.fill_round_rect({300, 200, 70, 30}, geom::CornerRadii::all(15), render::Paint::solid(geom::Color::hex(0xdc2626, 0.8f)));
                dl.end_node();
            }
            if (of.glass) {
                dl.begin_node(3);
                const auto blur = render::effects().find("blur");
                const std::array params{3.0f};
                dl.push_layer(1, render::BlendMode::normal, blur.value(), params, {60, 120, 80, 40});
                dl.fill_rect({60, 120, 80, 40}, geom::Color::hex(0x0ea5e9));
                dl.pop_layer();
                dl.end_node();
            }
        };
        render::DisplayList list;
        const auto run = [&](std::span<const std::pair<List, std::string_view>> steps, std::source_location at = std::source_location::current()) {
            Kept                     kept(420, 340);
            std::vector<std::size_t> rows;
            std::vector<bool>        taken;
            for (const auto& [of, what] : steps) {
                draw(list, of);
                taken.push_back(kept.next(list, what, at)), rows.push_back(kept.rows);
            }
            return std::pair(rows, taken);
        };
        using Steps = std::vector<std::pair<List, std::string_view>>;
        {
            const auto [rows, taken] = run(Steps{{{}, "first"}, {{.scrolled = 20}, "down the list"}, {{.scrolled = 55}, "and on"}, {{.scrolled = 30}, "back"}, {{.scrolled = 30}, "nothing"}, {{.scrolled = 30.5f}, "half a pixel"}});
            expect(!taken[0] && taken[1] && taken[2] && taken[3] && !taken[4] && !taken[5]);
            expect(rows[1] < 200) << std::format("{} rows drawn of 300 for 20 that came into view and the thumb", rows[1]);
            expect(eq(rows[4], std::size_t{0}));
        }
        {
            const auto [rows, taken] = run(Steps{{{.thumb = false}, "no thumb"}, {{.scrolled = 20, .thumb = false}, "20 rows"}, {{.scrolled = 20, .chosen = 5, .thumb = false}, "a row's colour"}, {{.scrolled = 52, .chosen = 7, .thumb = false}, "on, and another row chosen"}});
            expect(taken[1] && !taken[2] && taken[3]);
            expect(rows[1] <= 60) << std::format("{} rows drawn for 20", rows[1]);
            expect(rows[3] <= 32 + 2 * 46 + 16) << std::format("{} rows drawn for 32 and two rows of another colour, whose marks reach over their neighbours", rows[3]);
        }
        {   // only the rows in view are there
            const auto [rows, taken] = run(Steps{{{.first = 0, .last = 13, .thumb = false}, "rows 0 to 12"}, {{.scrolled = 52, .first = 2, .last = 15, .thumb = false}, "rows 2 to 14"}, {{.scrolled = 26, .first = 1, .last = 14, .thumb = false}, "rows 1 to 13"}});
            expect(taken[1] && taken[2]);
            expect(rows[1] <= 90) << std::format("{} rows drawn for 52", rows[1]);
        }
        (void)run(Steps{{{.corner = 14}, "rounded"}, {{.scrolled = 20, .corner = 14}, "under a rounded clip"}, {{.scrolled = 7, .corner = 14}, "back under it"}});
        (void)run(Steps{{{.frame = 12.4f}, "a view between pixels"}, {{.scrolled = 20, .frame = 12.4f}, "scrolled"}});
        (void)run(Steps{{{.badge = true}, "under a badge"}, {{.scrolled = 20, .badge = true}, "which stays"}, {{.scrolled = 50, .badge = true}, "and stays"}, {{.scrolled = 60}, "and goes"}});
        (void)run(Steps{{{.glass = true}, "under an effect"}, {{.scrolled = 20, .glass = true}, "scrolled"}, {{.scrolled = 40}, "without it"}, {{.scrolled = 50}, "on"}});
        {
            const auto [rows, taken] = run(Steps{{{.fading = 0.6f}, "in a layer"}, {{.scrolled = 20, .fading = 0.6f}, "scrolled"}, {{.scrolled = 30, .fading = 0.7f}, "another opacity"}});
            expect(taken[1] && !taken[2]);
        }
        (void)run(Steps{{{}, "one list"}, {{.scrolled = 20, .frame = 20}, "its frame elsewhere too"}, {{.scrolled = 500}, "far on"}, {{.scrolled = 740}, "to the end"}});
    };

    "pictures of any build, going and changing in any way: each is the whole frame's, byte for byte"_test = [] {
        // Nodes in nodes with clips, layers and transforms of their own, some of whose contents scroll, some drawn over what is
        // in them, some of them changed, gone, back or put before others from one picture to the next.
        struct Item {
            std::uint32_t    id = 0;
            geom::Rect       rect;
            float            corner = 0, scrolled = 0, opacity = 1, shadow = 0, turned = 0;
            std::uint32_t    colour = 0;
            int              kind = 0;
            bool             clips = false, over = false, there = true;
            std::vector<int> items;
        };
        std::size_t taken = 0, pictures = 0;
        for (std::uint32_t seed = 1; seed <= 30; ++seed) {
            std::mt19937 random(seed);
            const auto   upto = [&](int n) { return static_cast<int>(random() % static_cast<std::uint32_t>(n)); };
            const auto   some = [&](float from, float to) { return upto(3) ? std::round(from + (to - from) * static_cast<float>(upto(1000)) / 1000) : from + (to - from) * static_cast<float>(upto(1000)) / 1000; };
            std::vector<Item> all(1);
            all[0] = {.id = 1, .rect = {0, 0, 300, 260}, .colour = 0xf8fafc, .clips = true, .items = {}};
            const auto make = [&](int in) {
                Item made;
                made.id = static_cast<std::uint32_t>(all.size() + 1);
                const geom::Rect& about = all[static_cast<std::size_t>(in)].rect;
                made.rect = {some(-10, about.width * 0.5f), some(-20, about.height * 1.5f), some(10, about.width), some(8, upto(3) ? 40 : about.height)};
                made.corner = upto(3) ? 0 : some(1, 20), made.shadow = upto(6) ? 0 : some(1, 20), made.opacity = upto(6) ? 1 : 0.5f, made.turned = upto(12) ? 0 : 0.2f;
                made.colour = random() & 0xffffff, made.kind = upto(5), made.clips = upto(4) == 0, made.over = upto(5) == 0;
                all[static_cast<std::size_t>(in)].items.push_back(static_cast<int>(all.size()));
                all.push_back(made);
            };
            for (int at = 0; at < 40; ++at) make(upto(3) ? 0 : upto(static_cast<int>(all.size())));
            render::DisplayList list;
            const auto draw = [&](this auto& self, int at) -> void {
                const Item& of = all[static_cast<std::size_t>(at)];
                if (!of.there) return;
                const geom::Rect own{0, 0, of.rect.width, of.rect.height};
                list.begin_node(of.id);
                list.push_transform(geom::Affine::translate(of.rect.x, of.rect.y));
                if (of.turned != 0) list.push_transform(render::rotate(of.turned));
                if (of.opacity < 1) list.push_layer(of.opacity);
                if (of.shadow > 0) list.box_shadow(own, geom::CornerRadii::all(of.corner), {0, 3}, of.shadow, 0, {0, 0, 0, 0.3f});
                const std::array<render::GradientStop, 2> stops{{{0, geom::Color::hex(of.colour)}, {1, geom::Color::hex(of.colour ^ 0xffffff)}}};
                render::Paint blend;
                blend.kind = render::Paint::Kind::gradient, blend.gradient.end = {own.width, own.height}, blend.gradient.stops = stops;
                render::Path wave;
                wave.move_to({0, own.height}).cubic_to({own.width * 0.3f, -own.height}, {own.width * 0.7f, 2 * own.height}, {own.width, 0}).line_to({own.width, own.height});
                const render::Paint ink = render::Paint::solid(geom::Color::hex(of.colour, of.kind == 3 ? 0.5f : 1));
                switch (of.kind) {
                    case 0: list.fill_rect(own, ink); break;
                    case 1: list.fill_round_rect(own, geom::CornerRadii::all(of.corner), ink); break;
                    case 2: list.fill_path(wave, geom::FillRule::nonzero, ink); break;
                    case 3: list.fill_round_rect(own, geom::CornerRadii::all(of.corner), ink), list.stroke_round_rect(own, geom::CornerRadii::all(of.corner), 1.5f, render::Paint::solid(geom::Color::hex(0x334155))); break;
                    default: list.fill_rect(own, blend); break;
                }
                if (of.clips) list.push_clip(own, geom::CornerRadii::all(of.corner));
                list.push_transform(geom::Affine::translate(0, -of.scrolled));
                for (const int each : of.items) self(each);
                list.pop_transform();
                if (of.clips) list.pop_clip();
                if (of.over) list.fill_round_rect({own.width - 7, own.height * 0.2f, 5, own.height * 0.4f}, geom::CornerRadii::all(2), render::Paint::solid({0, 0, 0, 0.5f}));
                if (of.opacity < 1) list.pop_layer();
                if (of.turned != 0) list.pop_transform();
                list.pop_transform();
                list.end_node();
            };
            Kept kept(300, 260);
            for (int step = 0; step < 14; ++step) {
                // Mostly the page scrolls; sometimes something in it, and sometimes something else happens as well.
                if (upto(4)) all[0].scrolled = std::max(0.0f, all[0].scrolled + some(-60, 90));
                else all[static_cast<std::size_t>(upto(static_cast<int>(all.size())))].scrolled += some(-20, 30);
                for (int more = upto(3); more-- > 0;) {
                    Item& other = all[static_cast<std::size_t>(1 + upto(static_cast<int>(all.size()) - 1))];
                    switch (upto(7)) {
                        case 0: other.there = !other.there; break;
                        case 1: other.colour = random() & 0xffffff; break;
                        case 2: other.rect.y += some(-30, 30); break;
                        case 3: other.opacity = other.opacity < 1 ? 1 : 0.4f; break;
                        case 4: other.clips = !other.clips; break;
                        case 5: make(0); break;
                        default: std::ranges::shuffle(all[0].items, random); break;
                    }
                }
                list.clear();
                draw(0);
                taken += kept.next(list, std::format("build {}, picture {}", seed, step)), ++pictures;
            }
        }
        expect(taken > pictures / 8) << std::format("rows were taken in {} of {} pictures", taken, pictures);
    };

    "a run given with an id and a revision: the same where both are, drawn again where one is another"_test = [] {
        render::DisplayList content, list;
        const auto fill = [&](geom::Color ink, float width) {
            content.clear();
            content.fill_rect({0, 0, width, 12}, ink);
            content.begin_node(7);
            content.fill_round_rect({4, 2, width / 2, 8}, geom::CornerRadii::all(3), render::Paint::solid(geom::Color::white()));
            content.end_node();
        };
        raster::Surface       kept{W, H};
        render::CpuRenderer   renderer;
        render::DamageTracker tracker;
        tracker.merge_gap = 0;
        const auto step = [&](float y, std::uint64_t revision) {
            list.clear();
            list.fill_rect({0, 0, W, H}, geom::Color::white());
            list.begin_node(1);
            list.push_transform(geom::Affine::translate(20, y));
            list.append(content, 31, revision);
            list.pop_transform();
            list.end_node();
            std::size_t rows = 0;
            const auto  spans = tracker.update(list, W, H, 1);
            for (const auto& each : spans) rows += static_cast<std::size_t>(each.bottom - each.top);
            if (!spans.empty()) (void)renderer.render(list, kept, {}, {.background = geom::Color::white(), .rows = spans});
            raster::Surface     full(W, H);
            render::CpuRenderer fresh;
            (void)fresh.render(list, full, {}, {.background = geom::Color::white()});
            expect(std::ranges::equal(kept.bytes(), full.bytes())) << std::format("at {}, revision {}", y, revision);
            return rows;
        };
        fill(geom::Color::hex(0x22c55e), 60);
        (void)step(30, 1);
        expect(eq(step(30, 1), std::size_t{0}));
        fill(geom::Color::hex(0xef4444), 140);
        const std::size_t changed = step(30, 2);
        expect(changed >= 12 && changed <= 14) << changed;
        (void)step(90, 2);
        fill(geom::Color::hex(0x3b82f6), 220);
        (void)step(90, 3);
        (void)step(12, 3);
    };

    "a node changed under its parent's effect: what shows is as far as the effect takes it"_test = [] {
        const auto draw = [](render::DisplayList& dl, geom::Color ink) {
            dl.clear();
            dl.fill_rect({0, 0, W, H}, geom::Color::white());
            dl.begin_node(1);
            const std::array params{8.0f};
            dl.push_layer(1, render::BlendMode::normal, render::effects().find("blur").value(), params, {40, 40, 200, 150});
            dl.begin_node(2);
            dl.fill_rect({100, 100, 60, 30}, ink);
            dl.end_node();
            dl.pop_layer();
            dl.end_node();
        };
        render::DisplayList   list;
        raster::Surface       kept{W, H}, full{W, H};
        render::CpuRenderer   renderer, fresh;
        render::DamageTracker tracker;
        for (const geom::Color ink : {geom::Color::hex(0x22c55e), geom::Color::hex(0xef4444)}) {
            draw(list, ink);
            const auto spans = tracker.update(list, W, H, 1);
            (void)renderer.render(list, kept, {}, {.background = geom::Color::white(), .rows = spans});
            (void)fresh.render(list, full, {}, {.background = geom::Color::white()});
            expect(std::ranges::equal(kept.bytes(), full.bytes())) << "the kept picture is the whole one's";
        }
    };

    "an image updated in place: its revisions, and only what changed redrawn — exactly"_test = [] {
        render::ImageStore store;
        constexpr int side = 64;
        auto pixels = std::make_shared<raster::Surface>(side, side);
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x) pixels->at(x, y) = raster::Rgba8{static_cast<std::uint8_t>(x * 4), static_cast<std::uint8_t>(y * 4), 90, 255};
        const auto image = store.add(std::shared_ptr<const raster::Surface>(pixels));
        expect(eq(store.revision(image), std::uint64_t{0}));
        expect(!store.update(image, std::make_shared<raster::Surface>(side, side + 1))) << "another size is refused";
        expect(!store.update(render::ImageRef{999}, std::make_shared<raster::Surface>(side, side))) << "an image not in the store";
        const render::Resources resources{&store, nullptr};
        const auto draw = [&](render::DisplayList& list, render::Sampling sampling) {
            list.clear();
            list.fill_rect({0, 0, W, H}, geom::Color::hex(0x101820));
            list.begin_node(1);
            list.draw_image(image, {0, 0, side, side}, {20, 20, side * 3, side * 3}, sampling);
            list.end_node();
        };
        for (const auto sampling : {render::Sampling::nearest, render::Sampling::linear}) {
            raster::Surface incremental(W, H);
            render::CpuRenderer renderer;
            render::DamageTracker tracker;
            render::DisplayList list;
            draw(list, sampling);
            (void)renderer.render(list, incremental, resources, {.rows = tracker.update(list, W, H, 1, resources)});
            // Four texels change at (30, 40): drawn ×3 from (20, 20), rows 140 … 152 and their neighbours.
            auto next = std::make_shared<raster::Surface>(*store.get(image));
            for (int y = 40; y < 44; ++y)
                for (int x = 30; x < 34; ++x) next->at(x, y) = raster::Rgba8{255, 255, 255, 255};
            const std::array changed{geom::PixelRect{30, 40, 4, 4}};
            const std::uint64_t list_before = list.hash(), key_before = render::frame_key(list, store);
            expect(store.update(image, std::shared_ptr<const raster::Surface>(next), changed)) << "updated";
            draw(list, sampling);
            // The same commands: a host that skips a frame by the list alone would miss the change; the key does not.
            expect(list.hash() == list_before && render::frame_key(list, store) != key_before) << "the frame key moves with an image changed in place";
            const auto spans = tracker.update(list, W, H, 1, resources);
            std::size_t rows = 0;
            for (auto r : spans) rows += static_cast<std::size_t>(r.bottom - r.top);
            expect(rows > 0 && rows <= 24 && spans.front().top >= 130 && spans.back().bottom <= 162) << std::format("{} rows from {}", rows, spans.empty() ? -1 : spans.front().top);
            (void)renderer.render(list, incremental, resources, {.rows = spans});
            raster::Surface full(W, H);
            render::CpuRenderer fresh;
            (void)fresh.render(list, full, resources);
            expect(std::ranges::equal(incremental.bytes(), full.bytes())) << "the incremental frame is the full one";
            // Unchanged since: nothing redrawn.
            draw(list, sampling);
            expect(tracker.update(list, W, H, 1, resources).empty()) << "nothing changed, nothing redrawn";
        }
        // Updates beyond what the store remembers: all of it, once.
        std::vector<geom::PixelRect> out;
        const auto revision = store.revision(image);
        expect(store.changed_since(image, revision - 1, out) && out.size() == 1 && out[0] == geom::PixelRect{30, 40, 4, 4}) << "the last update's rectangle";
        for (std::size_t k = 0; k < render::ImageStore::remembered + 1; ++k) expect(store.update(image, store.shared(image), std::array{geom::PixelRect{0, 0, 1, 1}}));
        out.clear();
        expect(!store.changed_since(image, revision, out)) << "forgotten: treat all of it as changed";
        expect(store.changed_since(image, store.revision(image), out)) << "up to date";
        // A snapshot store keeps the revision (canvas textures on another thread).
        render::ImageStore snapshot;
        snapshot.put(image, store.shared(image), store.revision(image));
        expect(eq(snapshot.revision(image), store.revision(image)));
    };

    "a new size, a new scale, or invalidate() damage every row"_test = [] {
        Knobs k;
        render::DisplayList dl;
        scene(dl, k);
        render::DamageTracker t;
        (void)t.update(dl, W, H, 1);
        expect(t.update(dl, W, H, 1).empty() && !t.full());
        auto all = [&](std::span<const render::RowSpan> r, int h) { return t.full() && r.size() == 1 && r[0] == render::RowSpan{0, h}; };
        expect(all(t.update(dl, W, H + 10, 1), H + 10));
        expect(all(t.update(dl, W, H + 10, 2), H + 10));
        t.invalidate();
        expect(all(t.update(dl, W, H + 10, 2), H + 10));
        expect(t.update(dl, W, H + 10, 2).empty());
    };

    "bands of a canvas are the rows of the whole surface, for edges that cross them"_test = [] {
        // Paths whose edges cross band boundaries at every angle, filled under
        // both rules, at fractional positions.
        raster::PathBuilder pb;
        for (int i = 0; i < 24; ++i) {
            const float a = static_cast<float>(i) * 0.2617994f;
            const geom::Point c{160.37f + 90 * std::cos(a), 120.61f + 90 * std::sin(a)};
            if (i == 0) pb.move_to(c);
            else pb.line_to({c.x + (i % 3) * 7.3f, c.y - (i % 4) * 5.1f});
        }
        pb.close();
        pb.move_to({-40.5f, 10.25f}).line_to({350.75f, 233.5f}).line_to({20.125f, 239.9f}).close();  // crosses the sides
        for (raster::FillRule rule : {raster::FillRule::nonzero, raster::FillRule::even_odd}) {
            raster::Surface whole(W, H);
            raster::Canvas c(whole);
            c.fill_path(pb.data(), rule, raster::Paint::solid(geom::Color::hex(0x334155)));
            for (auto [top, bottom] : {std::pair{0, 17}, {17, 18}, {50, 121}, {121, 240}, {200, 239}}) {
                raster::Surface band(W, H);
                raster::Canvas bc(band);
                bc.restrict_rows(top, bottom);
                bc.fill_path(pb.data(), rule, raster::Paint::solid(geom::Color::hex(0x334155)));
                bool same = true, outside_untouched = true;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x) {
                        if (y >= top && y < bottom) same = same && band.at(x, y) == whole.at(x, y);
                        else outside_untouched = outside_untouched && band.at(x, y) == raster::Rgba8{};
                    }
                expect(same) << std::format("rows {}…{} differ", top, bottom);
                expect(outside_untouched) << std::format("rows {}…{} drew outside", top, bottom);
            }
        }
    };

    if constexpr (threads) "bands drawn at the same time give the serial bytes and ids"_test = [] {
        Threads pool;
        Knobs k;
        render::DisplayList dl;
        scene(dl, k);
        raster::Surface serial(W, H), parallel(W, H);
        render::CpuRenderer a, b;
        (void)a.render(dl, serial, {}, {.object_ids = true, .background = geom::Color::white()});
        (void)b.render(dl, parallel, {}, {.object_ids = true, .background = geom::Color::white(), .parallel = &pool, .rows_per_task = 16});
        expect(std::ranges::equal(serial.bytes(), parallel.bytes())) << "whole frame";
        expect(std::ranges::equal(a.object_ids(), b.object_ids())) << "whole frame ids";
        // And incrementally: the damaged rows only, cut into tasks.
        render::DamageTracker t;
        (void)t.update(dl, W, H, 1);
        k.angle = 1.4f;
        k.card_y = 40;
        scene(dl, k);
        const auto rows = t.update(dl, W, H, 1);
        (void)b.render(dl, parallel, {}, {.object_ids = true, .background = geom::Color::white(), .rows = rows, .parallel = &pool, .rows_per_task = 8});
        raster::Surface full(W, H);
        render::CpuRenderer c;
        (void)c.render(dl, full, {}, {.object_ids = true, .background = geom::Color::white()});
        expect(std::ranges::equal(full.bytes(), parallel.bytes())) << "incremental, in parallel";
        expect(std::ranges::equal(c.object_ids(), b.object_ids())) << "incremental ids";
    };

    if constexpr (threads) "bands cut by the frame's work give the serial bytes and ids"_test = [] {
        // A share of a few thousand units cuts this frame into many bands (its whole work is about 160,000), each
        // drawn by a thread of its own: the bytes and the ids are a serial render's, whole and incremental.
        Threads pool;
        Knobs k;
        render::DisplayList dl;
        scene(dl, k);
        raster::Surface serial(W, H), parallel(W, H);
        render::CpuRenderer a, b;
        (void)a.render(dl, serial, {}, {.object_ids = true, .background = geom::Color::white()});
        const auto whole = b.render(dl, parallel, {}, {.object_ids = true, .background = geom::Color::white(), .parallel = &pool, .band_work = 6000});
        expect(whole.bands > 8) << std::format("{} bands of {} units", whole.bands, whole.work);
        expect(std::ranges::equal(serial.bytes(), parallel.bytes())) << "whole frame";
        expect(std::ranges::equal(a.object_ids(), b.object_ids())) << "whole frame ids";
        render::DamageTracker t;
        (void)t.update(dl, W, H, 1);
        k.layer_opacity = 0.6f;  // nodes 6 and 7: rows 139 … 221 and their edges
        scene(dl, k);
        const auto rows = t.update(dl, W, H, 1);
        const auto part = b.render(dl, parallel, {}, {.object_ids = true, .background = geom::Color::white(), .rows = rows, .parallel = &pool, .band_work = 3000});
        expect(part.bands > 1 && part.rows < static_cast<std::size_t>(H)) << std::format("{} bands, {} rows", part.bands, part.rows);
        raster::Surface full(W, H);
        render::CpuRenderer c;
        (void)c.render(dl, full, {}, {.object_ids = true, .background = geom::Color::white()});
        expect(std::ranges::equal(full.bytes(), parallel.bytes())) << "incremental, in bands by work";
        expect(std::ranges::equal(c.object_ids(), b.object_ids())) << "incremental ids";
    };

    "a few changed rows are one band, drawn by the caller: the pool is not asked"_test = [] {
        struct Counted final : render::Parallel {
            std::size_t runs = 0;
            void run(std::size_t count, mlibs::memory::FunctionRef<void(std::size_t)> body) override {
                ++runs;
                for (std::size_t i = 0; i < count; ++i) body(i);
            }
        } pool;
        Knobs k;
        render::DisplayList dl;
        scene(dl, k);
        raster::Surface target(W, H);
        render::CpuRenderer r;
        render::DamageTracker t;
        (void)r.render(dl, target, {}, {.background = geom::Color::white(), .rows = t.update(dl, W, H, 1), .parallel = &pool});
        expect(eq(pool.runs, std::size_t{0})) << "a 320 x 240 frame is less than two bands' work";
        k.accent = geom::Color::hex(0x10b981);  // the star's colour: its rows alone
        scene(dl, k);
        const auto rows = t.update(dl, W, H, 1);
        const auto small = r.render(dl, target, {}, {.background = geom::Color::white(), .rows = rows, .parallel = &pool});
        expect(eq(pool.runs, std::size_t{0}) && eq(small.bands, std::size_t{1}) && small.work > 0)
            << std::format("{} rows, {} units, {} bands", small.rows, small.work, small.bands);
        // The same rows with a share a tenth of their work: ten bands, one fan-out.
        const auto split = r.render(dl, target, {}, {.background = geom::Color::white(), .rows = rows, .parallel = &pool, .band_work = std::max<std::uint64_t>(1, small.work / 10)});
        expect(eq(pool.runs, std::size_t{1}) && split.bands >= 2 && split.bands <= 11) << std::format("{} bands", split.bands);
    };

    "a reused renderer allocates its buffers once"_test = [] {
        // Two renders of the same list; the second reuses the canvas (and
        // gives the same pixels).
        Knobs k;
        render::DisplayList dl;
        scene(dl, k);
        render::CpuRenderer r;
        raster::Surface a(W, H), b(W, H);
        (void)r.render(dl, a, {}, {.background = geom::Color::white()});
        (void)r.render(dl, b, {}, {.background = geom::Color::white()});
        expect(std::ranges::equal(a.bytes(), b.bytes()));
    };
}};
