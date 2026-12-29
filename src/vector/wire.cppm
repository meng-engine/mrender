// mrender.vector:wire — a display list as bytes, and back (W16,
// D-154: an application in development draws into the host's window; its
// display lists cross the process boundary). Every command is kept exactly —
// floats as their bits, spans as their elements, node and part markers as
// they are — so a list read back renders the same pixels and hashes the same.
// Images, fonts and effects travel as their references: both sides hold the
// same resources (the same fonts loaded, the images and effects sent ahead).
//
//     const std::string bytes = mrender::encode(list);
//     mrender::DisplayList again;
//     if (auto read = mrender::decode(bytes, again); !read) … read.error() …
//
// What is read may come from another machine: a list is taken whole or refused
// with why, whatever the bytes are, and one that is taken can be drawn.
export module mrender.vector.api:wire;

import std;
import mrender.display;

export namespace mrender {

// The list's commands as bytes (a header with the format's version first).
[[nodiscard]] std::string encode(const DisplayList& list);
// The same, and where each command begins in them; the last is their end. `into` is written anew, its room kept.
struct Encoded {
    std::string                bytes;
    std::vector<std::uint32_t> at;
};
void encode(const DisplayList& list, Encoded& into);

// What a reader's side calls the references the writer's side made: its own
// font for the writer's (the same face, weight and slant interned again), its
// own image. None: the same numbers.
struct Remap {
    std::function<std::uint32_t(std::uint32_t)> font, image;
};
// The most a list may ask of who reads it. More is refused.
struct WireLimits {
    std::size_t bytes = std::size_t{1} << 27;  // of the list as it is written whole
    std::size_t commands = std::size_t{1} << 21;
    std::size_t nested = 256;  // clips, transforms, layers and mattes within one another
};

// The commands of `bytes` appended to `into`; why not, and nothing appended,
// when they are not a list this format wrote.
[[nodiscard]] std::expected<void, std::string> decode(std::string_view bytes, DisplayList& into, const Remap& remap = {}, const WireLimits& limits = {});

}  // namespace mrender
