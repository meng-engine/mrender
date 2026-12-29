// Pictures for another machine (mrender.vector:difference): what is other in a list than in another gives that list again, byte for byte, and
// is small where little changed; pictures that are lost cost nothing later; and whatever bytes arrive, a list is taken that
// can be drawn, or none.
import std;
import mrender.vector;
import mrender.raster;
import mlibs.geom;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
namespace render = mrender;
namespace raster = mrender::raster;
namespace geom = mlibs::geom;

namespace {

render::Paint ink(std::uint32_t colour = 0x0f172a) { return render::Paint::solid(geom::Color::hex(colour)); }

// A page as a program draws it: lines of text in rows, each a node of its own, under a transform by which it scrolls.
struct Page {
    int   rows = 60, columns = 100;
    float scrolled = 0;
    int   changed = -1;             // a row whose words are others
    int   chosen = -1;              // one that is drawn upon another colour
    int   gone = -1;                // one that is not there
    int   word = 0;

    void draw(render::DisplayList& list) const {
        list.clear();
        list.fill_rect({0, 0, 1280, 800}, geom::Color::hex(0xffffff));
        list.push_clip({0, 0, 1280, 800});
        list.push_transform(geom::Affine::translate(0, -scrolled));
        std::vector<render::Glyph> glyphs(static_cast<std::size_t>(columns));
        for (int row = 0; row < rows; ++row) {
            if (row == gone) continue;
            list.begin_node(static_cast<std::uint32_t>(100 + row));
            if (row == chosen) list.fill_round_rect({0, row * 20.0f, 1280, 20}, geom::CornerRadii::all(4), ink(0xe0e7ff));
            for (int column = 0; column < columns; ++column)
                glyphs[static_cast<std::size_t>(column)] = {.id = static_cast<std::uint32_t>(30 + (row * 7 + column * 3 + (row == changed && column >= 40 ? word : 0)) % 90), .position = {column * 8.0f, 0}, .cluster = static_cast<std::uint32_t>(column), .grapheme = static_cast<std::uint32_t>(column), .word = static_cast<std::uint32_t>(column / 6), .line = 0};
            list.draw_glyphs({1}, 13, {12, row * 20.0f + 15}, glyphs, ink());
            list.end_node();
        }
        list.pop_transform();
        list.pop_clip();
    }
};

render::Encoded encoded(const render::DisplayList& list) {
    render::Encoded out;
    render::encode(list, out);
    return out;
}
render::Encoded encoded(const Page& page) {
    render::DisplayList list;
    page.draw(list);
    return encoded(list);
}

// The size of a difference, which gives the list again.
std::size_t told(const render::Encoded& from, const render::Encoded& to, std::source_location at = std::source_location::current()) {
    const std::string difference = render::difference(from, to);
    const auto        again = render::with_difference(from.bytes, difference);
    expect(again.has_value() && *again == to.bytes, at) << (again ? "another list" : again.error());
    return difference.size();
}

// A few of everything, for bytes to be damaged in.
void some(render::DisplayList& list) {
    list.fill_rect({0, 0, 64, 64}, geom::Color::hex(0xffffff));
    list.push_clip({2, 2, 60, 60}, geom::CornerRadii::all(4));
    list.push_transform(geom::Affine::scale(1.5f, 1.5f));
    render::Path path;
    path.move_to({4, 30}).cubic_to({20, 0}, {30, 40}, {40, 10}).quad_to({44, 20}, {30, 38}).close();
    std::array<render::GradientStop, 2> stops{{{0, geom::Color::hex(0xff0000)}, {1, geom::Color::hex(0x0000ff)}}};
    render::Paint gradient;
    gradient.kind = render::Paint::Kind::gradient, gradient.gradient.start = {0, 0}, gradient.gradient.end = {40, 40}, gradient.gradient.stops = stops;
    list.fill_path(path, geom::FillRule::even_odd, gradient);
    const std::array<float, 2> dashes{6, 3};
    list.stroke_path(path, {.width = 3, .cap = render::LineCap::round, .dashes = dashes}, ink(0x16a34a));
    list.box_shadow({10, 10, 20, 10}, geom::CornerRadii::all(3), {0, 2}, 6, 0, geom::Color::hex(0, 0.3f));
    list.push_layer(0.7f, render::BlendMode::multiply, {}, {}, {0, 0, 40, 40});
    list.stroke_round_rect({5, 5, 30, 20}, geom::CornerRadii{4, 4, 4, 4, 0.6f}, 2, ink());
    list.pop_layer();
    list.push_matte(render::MatteMode::luminance);
    list.fill_rect({0, 0, 20, 20}, geom::Color{0.5f, 0.5f, 0.5f, 1});
    list.matte_content();
    list.fill_round_rect({4, 4, 20, 20}, geom::CornerRadii::all(5), ink(0x7c3aed));
    list.pop_matte();
    list.pop_transform();
    list.pop_clip();
}

// Text, images and an effect, which are drawn with what the program has: a font of boxes, and two images.
void more(render::DisplayList& list) {
    list.fill_rect({0, 0, 64, 64}, geom::Color::hex(0xffffff));
    list.push_transform(geom::Affine::scale(1.25f, 1.25f));
    std::array<render::Glyph, 4> glyphs{};
    for (std::uint32_t at = 0; at < 4; ++at) glyphs[at] = {.id = at, .position = {at * 9.0f, 0}, .cluster = at, .grapheme = at};
    list.draw_glyphs({1}, 12, {4, 14}, glyphs, ink());
    list.draw_glyphs({1}, 9, {4, 30}, glyphs, ink(0x7c3aed));
    list.style_glyphs(list.size() - 1, std::array<render::GlyphStyle, 4>{{{geom::Affine::rotation(0.8f, 0.6f), 0.5f, {1, 0, 0, 0.3f}}, {}, {}, {}}});
    list.draw_image({1}, {0, 0, 8, 8}, {30, 4, 16, 16}, render::Sampling::linear, 0.8f);
    const std::array<geom::Point, 3> corners{{{4, 34}, {30, 34}, {4, 50}}}, uvs{{{0, 0}, {1, 0}, {0, 1}}};
    const std::array<std::uint16_t, 3> indices{0, 1, 2};
    const render::Material lit{.normal = {2}, .bands = 3};
    list.draw_mesh({1}, corners, uvs, indices, render::Sampling::linear, 1, 0.5f, &lit);
    const std::array<float, 1> radius{3};
    list.push_layer(1, render::BlendMode::normal, *render::effects().find("blur"), radius, {8, 8, 20, 20});
    list.fill_rect({10, 10, 12, 12}, geom::Color::hex(0x16a34a));
    list.pop_layer();
    list.pop_transform();
}
// Glyph n: a box (n + 2) / 10 of an em wide and 0.7 high, its mask made as a text engine makes one.
class Boxes final : public render::GlyphSource {
public:
    render::GlyphMask mask(render::FontRef, std::uint32_t glyph, float size, geom::Point fraction) override {
        expect(!(size > 2048)) << "a glyph's picture is never larger than that" << size;
        raster::fill_coverage(outline({}, glyph), geom::Affine::translate(fraction.x, fraction.y) * geom::Affine::scale(size, size), geom::FillRule::nonzero, {-4096, -4096, 8192, 8192}, made_.emplace_back());
        return {&made_.back(), nullptr, {}};
    }
    raster::PathData outline(render::FontRef, std::uint32_t glyph) override {
        box_.clear();
        box_.rect({0, -0.7f, (static_cast<float>(glyph % 8) + 2) / 10, 0.7f});
        return box_.data();
    }
    void forget() { made_.clear(); }

private:
    raster::PathBuilder          box_;
    std::deque<raster::Coverage> made_;
};

}  // namespace

static UTest cases{"render.difference", [] {
    "the list again, byte for byte; and small where little changed"_test = [] {
        const render::Encoded page = encoded(Page{});
        expect(page.bytes.size() > 160'000u) << page.bytes.size();
        const auto of = [&](std::string_view what, const Page& other, std::size_t most) {
            const std::size_t size = told(page, encoded(other));
            std::println("      {}: {} of {} bytes", what, size, page.bytes.size());
            expect(size <= most) << what << size;
        };
        of("nothing", Page{}, 60);
        of("scrolled", Page{.scrolled = 36}, 80);
        of("some words of a row", Page{.changed = 20, .word = 5}, 700);
        of("a row chosen", Page{.chosen = 31}, 400);
        of("a row gone", Page{.gone = 9}, 80);
        of("two rows more", Page{.rows = 62}, 6'200);
        of("another page", Page{.columns = 60}, 130'000);
        // And back; and from none, and to none.
        expect(told(encoded(Page{.gone = 9}), page) < 3'100u) << "the row that was gone, whole";
        const render::Encoded nothing = encoded(render::DisplayList{});
        expect(told(nothing, page) < page.bytes.size() + 60 && told(page, nothing) < 60u && told(nothing, nothing) < 60u);
    };

    "commands taken out, put in, and in another order: always the list again"_test = [] {
        std::minstd_rand random{11};
        for (int turn = 0; turn < 300; ++turn) {
            const auto drawn = [&](std::vector<int> all) {
                render::DisplayList list;
                for (const int each : all) {
                    if (each % 5 == 0) list.push_transform(geom::Affine::translate(static_cast<float>(each), 0)), list.pop_transform();
                    else if (each % 5 == 1) list.begin_node(static_cast<std::uint32_t>(each)), list.end_node();
                    else list.fill_rect({static_cast<float>(each % 7), 0, 10, static_cast<float>(each % 3)}, geom::Color::hex(static_cast<std::uint32_t>(each % 4)));
                }
                return encoded(list);
            };
            std::vector<int> all(random() % 30);
            for (int& each : all) each = static_cast<int>(random() % 40);
            std::vector<int> other = all;
            for (int change = static_cast<int>(random() % 5); change > 0; --change) {
                const auto place = other.empty() ? 0 : random() % other.size();
                switch (random() % 4) {
                    case 0: other.insert(other.begin() + static_cast<std::ptrdiff_t>(place), static_cast<int>(random() % 40)); break;
                    case 1: if (!other.empty()) other.erase(other.begin() + static_cast<std::ptrdiff_t>(place)); break;
                    case 2: if (!other.empty()) std::rotate(other.begin(), other.begin() + static_cast<std::ptrdiff_t>(place), other.end()); break;
                    default: if (!other.empty()) other[place] = static_cast<int>(random() % 40);
                }
            }
            (void)told(drawn(all), drawn(other));
        }
    };

    "three of ten pictures lost, and what is heard late: each that arrives is shown as it was drawn, and nothing is sent again"_test = [] {
        std::minstd_rand       random{5};
        render::PictureSender   sender;
        render::PictureReceiver receiver;
        render::DisplayList     list;
        std::deque<std::pair<int, std::uint64_t>> heard;  // when, what
        std::size_t sent = 0, whole = 0, shown = 0;
        using Clock = std::chrono::steady_clock;
        std::chrono::duration<double, std::milli> making{}, taking{};
        for (int turn = 0; turn < 600; ++turn) {
            while (!heard.empty() && heard.front().first <= turn) sender.has(heard.front().second), heard.pop_front();
            const Page page{.scrolled = static_cast<float>(turn * 3 % 700), .changed = turn / 10 % 60, .chosen = turn / 40 % 60, .word = turn % 9};
            page.draw(list);
            const auto began = Clock::now();
            const auto picture = sender.next(list);
            making += Clock::now() - began;
            expect(picture.number == static_cast<std::uint64_t>(turn + 1));
            if (picture.against == 0) ++whole;
            else sent += picture.bytes.size();
            if (random() % 10 < 3) continue;  // lost
            const auto arrived = Clock::now();
            const auto taken = receiver.take(picture.bytes);
            taking += Clock::now() - arrived;
            expect(fatal(taken.has_value() && taken->has_value())) << (taken ? "" : taken.error());
            expect((*taken)->number == picture.number && render::encode((*taken)->list) == render::encode(list));
            ++shown;
            heard.emplace_back(turn + 6 + static_cast<int>(random() % 3), receiver.has());  // six pictures later: 50 ms at 120 a second
        }
        std::println("      {} shown, {} whole, the others {} bytes each; {:.3f} ms to make one, {:.3f} to take it", shown, whole, sent / (600 - whole), making.count() / 600, taking.count() / static_cast<double>(shown));
        expect(whole < 20u && shown > 380u && sent / (600 - whole) < 4'000u);
        // One of which nothing is kept — it began again — says so, and has the next whole.
        render::PictureReceiver another;
        const auto refused = another.take(sender.next(list).bytes);
        expect(!refused && refused.error().contains("is not here") && another.has() == 0u);
        sender.has(another.has());
        expect(another.take(sender.next(list).bytes).has_value() && another.has() == 602u);
        // One that comes after a later one is no fault.
        const auto late = sender.next(list), later = sender.next(list);
        sender.has(another.has());
        expect(another.take(later.bytes).has_value());
        const auto passed = another.take(late.bytes);
        expect(passed.has_value() && !passed->has_value() && another.has() == later.number);
    };

    "whatever arrives: a list that can be drawn, or none"_test = [] {
        std::minstd_rand random{3};
        const auto damaged = [&](std::string bytes) {
            for (int change = 1 + static_cast<int>(random() % 4); change > 0; --change) {
                const auto place = random() % bytes.size();
                switch (random() % 5) {
                    case 0: bytes[place] = static_cast<char>(random()); break;
                    case 1: bytes[place] = static_cast<char>(bytes[place] ^ (1 << random() % 8)); break;
                    case 2: bytes.resize(place + 1); break;
                    case 3: bytes.insert(place, bytes.substr(random() % bytes.size(), random() % 40)); break;
                    default: for (std::size_t index = place; index < std::min<std::size_t>(place + 4, bytes.size()); ++index) bytes[index] = '\xff';
                }
            }
            return bytes;
        };
        render::ImageStore images;
        for (int image = 0; image < 2; ++image) (void)images.add(8, 8, std::vector<raster::Rgba8>(64, {120, 90, 200, 255}));
        Boxes                 glyphs;
        render::CpuRenderer   renderer;
        raster::Surface       surface(64, 64);
        for (const auto draw : {some, more}) {
            render::DisplayList whole;
            draw(whole);
            const std::string bytes = render::encode(whole);
            int taken = 0, refused = 0;
            for (int turn = 0; turn < 10'000; ++turn) {
                render::DisplayList into;
                if (const auto read = render::decode(damaged(bytes), into); !read) {
                    ++refused;
                    expect(into.empty() && !read.error().empty());
                    continue;
                }
                ++taken;
                expect(into.balanced());
                (void)renderer.render(into, surface, {.images = &images, .glyphs = &glyphs});
                glyphs.forget();
            }
            std::println("      {} drawn, {} refused", taken, refused);
            expect(taken > 100 && refused > 1'000);
        }
        render::DisplayList list, other;
        some(list), some(other);
        other.fill_rect({1, 2, 3, 4}, geom::Color::hex(0x123456));
        const render::Encoded first = encoded(list), second = encoded(other);
        const std::string     difference = render::difference(first, second);
        for (int turn = 0; turn < 20'000; ++turn)
            if (const auto made = render::with_difference(first.bytes, damaged(difference))) expect(*made == second.bytes) << "one that is taken is the one that was told";
    };

    "more than it is let: refused, with how much there may be"_test = [] {
        render::DisplayList list;
        for (int depth = 0; depth < 40; ++depth) list.push_transform(geom::Affine::translate(1, 0));
        for (int depth = 0; depth < 40; ++depth) list.pop_transform();
        const render::Encoded deep = encoded(list);
        const auto refused = [&](render::WireLimits limits, std::string_view because) {
            render::DisplayList into;
            const auto read = render::decode(deep.bytes, into, {}, limits);
            expect(!read && read.error().contains(because) && into.empty()) << (read ? "" : read.error());
        };
        refused({.bytes = 100}, "100 at most");
        refused({.commands = 79}, "79 at most");
        refused({.nested = 39}, "39 at most");
        render::DisplayList into;
        expect(render::decode(deep.bytes, into, {}, {.commands = 80, .nested = 40}).has_value());
        const auto large = render::with_difference(encoded(render::DisplayList{}).bytes, render::difference(encoded(render::DisplayList{}), deep), {.bytes = 200});
        expect(!large && large.error().contains("200 at most"));
        // A mix within a mix, as deep as somebody likes, is no paint.
        render::DisplayList plain;
        plain.fill_rect({0, 0, 1, 1}, geom::Color::hex(0));
        expect(render::decode(render::encode(plain), into).has_value());
    };

    "what a list refers to, each once"_test = [] {
        render::DisplayList list;
        const std::array<render::Glyph, 1> glyphs{{{36, {0, 0}, 0, 0, 0, 0}}};
        list.draw_glyphs({4}, 16, {0, 0}, glyphs, ink());
        list.draw_glyphs({2}, 16, {0, 0}, glyphs, ink());
        list.draw_glyphs({4}, 12, {0, 0}, glyphs, ink());
        list.draw_image({9}, {0, 0, 1, 1}, {0, 0, 1, 1});
        const std::array<geom::Point, 3> corners{{{0, 0}, {40, 0}, {0, 40}}}, uvs{{{0, 0}, {1, 0}, {0, 1}}};
        const std::array<std::uint16_t, 3> indices{0, 1, 2};
        const render::Material lit{.normal = {5}};
        list.draw_mesh({9}, corners, uvs, indices, render::Sampling::linear, 1, 0.5f, &lit);
        list.push_layer(1, render::BlendMode::normal, {3});
        list.pop_layer();
        const render::Uses uses = render::uses(list);
        const auto ids = [](const auto& all) { return all | std::views::transform([](const auto& one) { return one.id; }) | std::ranges::to<std::vector>(); };
        expect(ids(uses.images) == std::vector<std::uint32_t>{5, 9} && ids(uses.fonts) == std::vector<std::uint32_t>{2, 4} && ids(uses.effects) == std::vector<std::uint32_t>{3});
    };
}};
