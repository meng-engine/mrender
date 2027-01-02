// A picture kept as bytes (`packed`): the same pixels back, an interface's in a tenth of their room; bytes that are not one,
// whole, are none.
import std;
import mrender.raster;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
namespace raster = mrender::raster;

namespace {

bool same(const raster::Surface& one, const std::optional<raster::Surface>& other) {
    return other && one.width() == other->width() && one.height() == other->height() && std::ranges::equal(one.bytes(), other->bytes());
}

}  // namespace

static UTest over{"raster.surface", [] {
    "a surface over another's pixels draws there; a copy of it, and it once it is given another size, have their own"_test = [] {
        std::vector<raster::Rgba8> memory(12);
        auto there = raster::Surface::over(memory, 4, 3);
        expect(there.width() == 4 && there.height() == 3 && there.pixels().data() == memory.data());
        there.at(1, 2) = {9, 8, 7, 255};
        expect(memory[9] == raster::Rgba8{9, 8, 7, 255});
        auto copy = there;
        copy.at(1, 2) = {1, 1, 1, 1};
        expect(memory[9] == raster::Rgba8{9, 8, 7, 255} && copy.pixels().data() != memory.data());
        auto moved = std::move(there);
        expect(moved.pixels().data() == memory.data() && there.width() == 0 && there.pixels().empty());
        moved = std::move(copy);
        expect(moved.at(1, 2) == raster::Rgba8{1, 1, 1, 1} && memory[9] == raster::Rgba8{9, 8, 7, 255});
        there = raster::Surface::over(memory, 4, 3);
        there.resize(2, 2);
        there.clear({5, 5, 5, 5});
        expect(there.pixels().data() != memory.data() && memory[9] == raster::Rgba8{9, 8, 7, 255});
        expect(raster::Surface::over(memory, 4, 4).width() == 0) << "nor over more than there is";
    };
    "red and blue are turned in these rows alone, and back"_test = [] {
        raster::Surface s(3, 3);
        for (auto& p : s.pixels()) p = {1, 2, 3, 4};
        raster::turn_red_and_blue(s, 1, 2);
        expect(s.at(0, 0) == raster::Rgba8{1, 2, 3, 4} && s.at(2, 1) == raster::Rgba8{3, 2, 1, 4} && s.at(0, 2) == raster::Rgba8{1, 2, 3, 4});
        raster::turn_red_and_blue(s, -5, 50);
        expect(s.at(0, 0) == raster::Rgba8{3, 2, 1, 4} && s.at(2, 1) == raster::Rgba8{1, 2, 3, 4});
    };
}};

static UTest cases{"raster.packed", [] {
    "the same picture back: flat, noise, runs of every length across the ends of rows, one pixel"_test = [] {
        raster::Surface flat(640, 400);
        flat.clear({240, 240, 244, 255});
        for (int y = 40; y < 60; ++y)
            for (int x = 30; x < 200; ++x) flat.at(x, y) = {static_cast<std::uint8_t>(x), 20, 30, 255};
        const std::string kept = raster::packed(flat);
        expect(same(flat, raster::unpacked(kept)));
        expect(kept.size() * 10 < flat.bytes().size()) << kept.size() << " bytes of " << flat.bytes().size();

        std::mt19937 random(7);
        raster::Surface noise(97, 61);
        for (raster::Rgba8& pixel : noise.pixels()) pixel = std::bit_cast<raster::Rgba8>(static_cast<std::uint32_t>(random()));
        const std::string all = raster::packed(noise);
        expect(same(noise, raster::unpacked(all)) && all.size() <= noise.bytes().size() + 64) << all.size();

        raster::Surface runs(53, 47);
        std::size_t at = 0;
        for (std::uint32_t length = 1; at < runs.pixels().size(); length = length % 11 + 1)
            for (std::uint32_t left = length; left > 0 && at < runs.pixels().size(); --left) runs.pixels()[at++] = std::bit_cast<raster::Rgba8>(length * 0x01030507u);
        expect(same(runs, raster::unpacked(raster::packed(runs))));
        raster::Surface one(1, 1);
        one.clear({1, 2, 3, 4});
        expect(same(one, raster::unpacked(raster::packed(one))));
    };

    "bytes that are not one: cut anywhere, a byte turned, more after it, larger than is taken"_test = [] {
        raster::Surface picture(24, 9);
        for (int x = 0; x < 24; ++x) picture.at(x, 4) = {static_cast<std::uint8_t>(x), 0, 0, 255};
        const std::string kept = raster::packed(picture);
        for (std::size_t size = 0; size < kept.size(); ++size) expect(!raster::unpacked(std::string_view(kept).substr(0, size))) << size;
        for (std::size_t at = 0; at < kept.size(); ++at) {
            std::string turned = kept;
            turned[at] = static_cast<char>(turned[at] ^ 0x41);
            expect(!raster::unpacked(turned)) << at;
        }
        expect(!raster::unpacked(kept + "x") && !raster::unpacked(kept, 24 * 9 - 1) && raster::unpacked(kept, 24 * 9).has_value());
    };
}};
