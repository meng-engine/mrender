// mrender.vector:difference — a picture for one that looks from another machine, sent as what is other in it than in one
// that it has.
//
//     PictureSender sender;                              PictureReceiver receiver;
//     auto sent = sender.next(list);   ── the bytes ──▶  auto shown = receiver.take(bytes);   // the list, as it was
//     sender.has(number);              ◀── a number ──   receiver.has();
//
// Each picture is told against the newest one that the other has said that it has, and never against one that may have been
// lost: whatever is lost on the way, the next that arrives is shown at once, and nothing is sent again. A page of text that
// scrolls is a few hundred bytes, whatever is on it.
//
// What is told is a list's bytes (:wire): stretches of the ones that are there, and the bytes that are new. Images and fonts
// are not in it, but their references: `uses` lists them, so that they can be sent first.
export module mrender.vector.api:difference;

import std;
import mrender.display;
import :wire;

export namespace mrender {

// What is other in `to` than in `from`; and `to`'s bytes again, by whoever has `from`. Refused, with why: a difference that is
// damaged, or of another list than `from`, or that makes one larger than the limits.
[[nodiscard]] std::string difference(const Encoded& from, const Encoded& to);
[[nodiscard]] std::expected<std::string, std::string> with_difference(std::string_view from, std::string_view difference, const WireLimits& limits = {});

class PictureSender {
public:
    // The next picture, as it is sent. `number` counts from 1.
    struct Picture {
        std::uint64_t number = 0, against = 0;  // against: the one it is told against (0: it is whole)
        std::string   bytes;
    };
    [[nodiscard]] Picture next(const DisplayList& list);
    // What the other has said: the newest it has (0: it has none, and the next is whole).
    void has(std::uint64_t number);

private:
    struct Kept {
        std::uint64_t number = 0;
        Encoded       list;
    };
    static constexpr std::size_t most = 64;  // that are kept while nothing is heard

    std::uint64_t    sent_ = 0, has_ = 0;
    std::deque<Kept> kept_;  // from the one that the other has on
    std::vector<Encoded> spare_;
};

class PictureReceiver {
public:
    explicit PictureReceiver(WireLimits limits = {}) : limits_(limits) {}

    // One that arrived. An older one than what is shown already is no fault and gives nothing.
    struct Shown {
        std::uint64_t number = 0;
        DisplayList   list;
    };
    [[nodiscard]] std::expected<std::optional<Shown>, std::string> take(std::string_view bytes, const Remap& remap = {});
    // The newest there is, to be told to the sender.
    [[nodiscard]] std::uint64_t has() const noexcept { return kept_.empty() ? 0 : kept_.back().first; }

private:
    WireLimits                                        limits_;
    std::deque<std::pair<std::uint64_t, std::string>> kept_;  // numbers and bytes, oldest first
};

// The images, fonts and effects a list refers to, each once, in the order of their numbers.
struct Uses {
    std::vector<ImageRef>  images;
    std::vector<FontRef>   fonts;
    std::vector<EffectRef> effects;
};
[[nodiscard]] Uses uses(const DisplayList& list);

}  // namespace mrender
