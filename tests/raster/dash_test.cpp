// Public coverage, not a second implementation of the dash walker.
import std;
import mlibs.geom;
import mrender.raster;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
namespace raster = mrender::raster;

namespace {
raster::Coverage line(std::span<const float> pattern = {}, float offset = 0) {
    raster::PathBuilder path;
    path.move_to({2, 8}).line_to({122, 8});
    raster::Coverage out;
    raster::stroke_coverage(path.data(), {.width = 2, .dashes = pattern, .dash_offset = offset}, {}, {0, 0, 128, 16}, out);
    return out;
}
bool same(const raster::Coverage& a, const raster::Coverage& b) {
    return a.bounds.x == b.bounds.x && a.bounds.y == b.bounds.y && a.bounds.width == b.bounds.width &&
        a.bounds.height == b.bounds.height && a.values == b.values;
}

// A line of corners, stroked and seen in 128 × 128 pixels.
raster::Coverage seen(std::span<const mlibs::geom::Point> corners, const raster::Stroke& stroke, const mlibs::geom::Affine& map = {}) {
    raster::PathBuilder path;
    path.move_to(corners[0]);
    for (const auto& corner : corners.subspan(1)) path.line_to(corner);
    raster::Coverage out;
    raster::stroke_coverage(path.data(), stroke, map, {0, 0, 128, 128}, out);
    return out;
}
int at(const raster::Coverage& coverage, int x, int y) {
    const auto& box = coverage.bounds;
    if (x < box.x || y < box.y || x >= box.x + box.width || y >= box.y + box.height) return 0;
    return coverage.values[static_cast<std::size_t>((y - box.y) * box.width + x - box.x)];
}
// The most any pixel of the one differs from the other's by.
int apart(const raster::Coverage& a, const raster::Coverage& b) {
    int most = 0;
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) most = std::max(most, std::abs(at(a, x, y) - at(b, x, y)));
    return most;
}
int covered(const raster::Coverage& coverage) { return static_cast<int>(std::ranges::count_if(coverage.values, [](auto value) { return value > 0; })); }
}

static UTest cases{"raster.dash", [] {
    "odd patterns equal their explicitly doubled even pattern at every phase"_test = [] {
        const std::array odd{4.0f, 2.0f, 1.0f};
        const std::array even{4.0f, 2.0f, 1.0f, 4.0f, 2.0f, 1.0f};
        for (float phase : {0.0f, 1.0f, 6.0f, 7.0f, 8.0f, 13.0f, 14.0f, -1.0f, -7.0f, -15.0f})
            expect(same(line(odd, phase), line(even, phase))) << std::format("same real coverage at phase {}", phase);
        expect(!same(line(odd), line(odd, 7))) << "one traversal of an odd list reverses on/off; it is not the complete period";
    };
    "ordinary offset wrapping preserves actual dash coverage"_test = [] {
        const std::array pattern{6.0f, 5.0f};
        expect(same(line(pattern, 2), line(pattern, 24)));
        expect(same(line(pattern, -2), line(pattern, 9)));
        expect(!same(line(pattern, 0), line(pattern, 2)));
    };
    "an all-zero pattern keeps the existing solid stroke fallback"_test = [] {
        const std::array zeros{0.0f, 0.0f, 0.0f};
        expect(same(line(zeros), line()));
    };
    "invalid negative and nonfinite dash data cannot trap a frame"_test = [] {
        const std::array negative{-1.0f, 1.0f};
        const std::array nan{std::numeric_limits<float>::quiet_NaN(), 1.0f};
        const std::array infinity{std::numeric_limits<float>::infinity(), 1.0f};
        for (const auto& pattern : {negative, nan, infinity})
            expect(same(line(pattern), line())) << "invalid dashing uses the documented solid fallback";
        const std::array valid{6.0f, 5.0f};
        for (float offset : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
            expect(same(line(valid, offset), line(valid))) << "a nonfinite offset uses zero phase";
    };
    "huge finite offsets reduce exactly without a quotient or an unbounded phase walk"_test = [] {
        const std::array pattern{6.0f, 5.0f};
        // FLT_MAX = (2^24-1)*2^104. Its exact integer remainder modulo 11
        // is 9; the corresponding negative offset has normalized phase 2.
        expect(same(line(pattern, std::numeric_limits<float>::max()), line(pattern, 9)));
        expect(same(line(pattern, -std::numeric_limits<float>::max()), line(pattern, 2)));
    };
    "a line of a million dashes shows, where it is seen, those a short one shows there"_test = [] {
        using Corners = std::vector<mlibs::geom::Point>;
        const std::array pattern{6.0f, 5.0f};
        const std::array uneven{7.5f, 3.25f, 1.0f, 4.0f, 2.0f};
        for (const std::span<const float> dashes : {std::span<const float>(pattern), std::span<const float>(uneven)})
            for (const auto cap : {raster::Cap::butt, raster::Cap::round, raster::Cap::square})
                for (const auto join : {raster::Join::miter, raster::Join::round}) {
                    const raster::Stroke stroke{.width = 5, .cap = cap, .join = join, .dashes = dashes, .dash_offset = 3};
                    const auto alike = [&](const Corners& far, const Corners& near, std::source_location where = std::source_location::current()) {
                        const auto one = seen(far, stroke), other = seen(near, stroke);
                        expect(apart(one, other) <= 1 && covered(other) > 300, where) << std::format("by {} at most, {} pixels", apart(one, other), covered(other));
                    };
                    alike({{2, 40}, {1e7f, 40}}, {{2, 40}, {400, 40}});
                    alike({{20, 2}, {20, 1e7f}}, {{20, 2}, {20, 400}});
                    // Round corners seen, and out of sight and back.
                    alike({{10, 10}, {90.5f, 14}, {60, 100}, {60, 1e7f}}, {{10, 10}, {90.5f, 14}, {60, 100}, {60, 400}});
                    alike({{10, 10}, {90, 10}, {90, 5000}, {40, 5000}, {40, 4}, {1e7f, 4}}, {{10, 10}, {90, 10}, {90, 5000}, {40, 5000}, {40, 4}, {900, 4}});
                }
    };
    "dashes far finer than a pixel are their share of the line, however many they are"_test = [] {
        const std::array pattern{6.0f, 3.0f};
        // A thousandth and less of its size: the length is seen whole.
        for (const float scale : {1e-3f, 1e-5f, 1e-7f}) {
            const std::array<mlibs::geom::Point, 2> corners{{{10 / scale, 60 / scale}, {110 / scale, 60 / scale}}};
            const auto map = mlibs::geom::Affine::scale(scale, scale);
            const auto dashed = seen(corners, {.width = 8 / scale, .dashes = pattern}, map);
            for (int x = 12; x < 108; ++x) expect(std::abs(at(dashed, x, 60) - 170) <= 9) << std::format("{} at {} by {}", at(dashed, x, 60), x, scale);
        }
    };
    "more dashes than are made: a band of rows has the pixels the whole has"_test = [] {
        const std::array pattern{6.0f, 3.0f};
        for (const int lines : {600, 6000}) {  // as many as are made coarser, and too many
            raster::PathBuilder path;
            path.move_to({0, 0});
            for (int line = 1; line <= lines; ++line) path.line_to({line % 2 ? 1.2e5f : 5e3f, 1.2e5f * static_cast<float>(line) / static_cast<float>(lines)});
            const auto draw = [&](raster::Surface& surface, int top, int bottom) {
                raster::Canvas canvas(surface);
                canvas.restrict_rows(top, bottom);
                canvas.stroke_path(path.data(), {.width = 20, .dashes = pattern}, raster::Paint::solid(mlibs::geom::Color::black()), mlibs::geom::Affine::scale(1e-3f, 1e-3f));
            };
            raster::Surface whole(128, 128), bands(128, 128);
            draw(whole, 0, 128);
            for (const auto& [top, bottom] : {std::pair{0, 9}, std::pair{9, 70}, std::pair{70, 128}}) draw(bands, top, bottom);
            int other = 0, drawn = 0;
            for (int y = 0; y < 128; ++y)
                for (int x = 0; x < 128; ++x) other += whole.at(x, y) != bands.at(x, y), drawn += whole.at(x, y).a > 0;
            expect(other == 0 && drawn > 10'000) << std::format("{} lines: {} others of {}", lines, other, drawn);
        }
    };
    "coordinates of any size: an answer, and soon"_test = [] {
        const std::array pattern{6.0f, 3.0f};
        const auto began = std::chrono::steady_clock::now();
        for (const float far : {1e8f, 1e13f, 1e18f, 1e25f, 3e38f})
            for (const auto cap : {raster::Cap::butt, raster::Cap::round}) {
                (void)seen(std::array<mlibs::geom::Point, 3>{{{-far, 30}, {far, 30}, {20, far}}}, {.width = 4, .cap = cap, .dashes = pattern});
                (void)seen(std::array<mlibs::geom::Point, 2>{{{-far, -far}, {far, far}}}, {.width = far / 1e6f, .cap = cap, .dashes = pattern});
                raster::Polygons whole;  // made for no view in particular
                raster::PathBuilder path;
                path.move_to({0, 0}).line_to({far, 0}).line_to({0, far}).close();
                raster::stroke_outline(path.data(), {}, {.width = 4, .cap = cap, .dashes = pattern}, whole);
                expect(whole.points.size() < 9'000'000u) << whole.points.size();
            }
        const auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        expect(took < 20) << took;
        // Begun where it is seen, it has its dashes there, however far it goes.
        const auto near = seen(std::array<mlibs::geom::Point, 2>{{{2, 40}, {122, 40}}}, {.width = 2, .dashes = pattern});
        const auto far = seen(std::array<mlibs::geom::Point, 2>{{{2, 40}, {1e12f, 40}}}, {.width = 2, .dashes = pattern});
        for (int x = 0; x < 118; ++x) expect(std::abs(at(near, x, 40) - at(far, x, 40)) <= 1) << x;
    };
    "a dotted line keeps its dots all along"_test = [] {
        const std::array dots{0.0f, 10.0f};
        const auto shown = seen(std::array<mlibs::geom::Point, 2>{{{0, 40}, {6000, 40}}}, {.width = 6, .cap = raster::Cap::round, .dashes = dots},
                                mlibs::geom::Affine::translate(-5800, 0));
        int count = 0;
        for (int x = 1; x < 128; ++x) count += at(shown, x, 40) > 128 && at(shown, x - 1, 40) <= 128;
        expect(count >= 12 && count <= 13) << count;
    };
    "a dot upon a line covers with it"_test = [] {
        raster::PathBuilder path;
        path.move_to({10, 40}).line_to({60, 40}).move_to({40, 40}).close();
        for (const auto cap : {raster::Cap::round, raster::Cap::square}) {
            raster::Coverage out;
            raster::stroke_coverage(path.data(), {.width = 10, .cap = cap}, {}, {0, 0, 128, 128}, out);
            expect(at(out, 40, 40) == 255 && at(out, 37, 38) == 255 && at(out, 20, 40) == 255);
        }
    };
}};
