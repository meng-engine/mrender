// What is other in one list than in another, and pictures sent so (mrender.vector:difference).
//
// A difference: `xrdd`, its version, the sums of both lists, the size of the one it makes; then stretches, each a number —
// its length and, in the two lowest bits, what it is:
//   same    as many bytes of the list that is there, from where the last stretch ended in it
//   moved   the same from another place: how far on, or back, follows
//   fresh   as many bytes that follow; the place in the list that is there goes on by as many
// Numbers are of seven bits a byte, the lowest first.
module mrender.vector.api;

import std;

namespace mrender {

namespace {

constexpr std::string_view magic = "xrdd";
constexpr std::uint8_t     version = 1;
constexpr std::size_t      first_command = 12;  // of a list's bytes: what is before it is the list's own header
enum class Stretch : std::uint8_t { same, moved, fresh };

// A sum of bytes, eight at once: it tells a list from another by mistake, not one made to be taken for it.
std::uint64_t sum_of(std::string_view bytes) noexcept {
    std::uint64_t sum = 0x9e3779b97f4a7c15ull ^ bytes.size();
    const auto    fold = [&](std::uint64_t word) { sum = (sum ^ word) * 0xff51afd7ed558ccdull, sum ^= sum >> 32; };
    std::size_t   at = 0;
    for (; at + 8 <= bytes.size(); at += 8) {
        std::uint64_t word = 0;
        std::memcpy(&word, bytes.data() + at, 8);
        if constexpr (std::endian::native == std::endian::big) word = std::byteswap(word);
        fold(word);
    }
    std::uint64_t rest = 0;
    for (std::size_t index = 0; at + index < bytes.size(); ++index) rest |= std::uint64_t{static_cast<std::uint8_t>(bytes[at + index])} << (8 * index);
    fold(rest);
    return sum;
}

void put_number(std::string& out, std::uint64_t number) {
    for (; number >= 0x80; number >>= 7) out.push_back(static_cast<char>(number | 0x80));
    out.push_back(static_cast<char>(number));
}
void put_fixed(std::string& out, std::uint64_t number, int bytes) {
    for (int index = 0; index < bytes; ++index) out.push_back(static_cast<char>(number >> (8 * index)));
}

struct Numbers {
    std::string_view bytes;
    std::size_t      at = 0;
    bool             failed = false;

    std::uint64_t number() {
        std::uint64_t out = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (at >= bytes.size()) break;
            const auto byte = static_cast<std::uint8_t>(bytes[at++]);
            if (shift == 63 && byte > 1) break;
            out |= std::uint64_t{byte & 0x7Fu} << shift;
            if (byte < 0x80) return out;
        }
        failed = true;
        return 0;
    }
    std::uint64_t fixed(int count) {
        if (bytes.size() - at < static_cast<std::size_t>(count)) return failed = true, 0;
        std::uint64_t out = 0;
        for (int index = 0; index < count; ++index) out |= std::uint64_t{static_cast<std::uint8_t>(bytes[at++])} << (8 * index);
        return out;
    }
};

// Stretches written one after another, those that go on in one another as one.
class Stretches {
public:
    Stretches(std::string& out, std::string_view to) : out_(out), to_(to) {}

    // `count` bytes of the list that is there, from `from`.
    void copy(std::size_t from, std::size_t count) {
        if (count == 0) return;
        if (fresh_ == 0 && same_ > 0 && from_ + same_ == from) {
            same_ += count;
            return;
        }
        flush();
        from_ = from, same_ = count;
    }
    // `count` bytes of the new list, from `at`.
    void fresh(std::size_t at, std::size_t count) {
        if (count == 0) return;
        if (fresh_ > 0 && at_ + fresh_ == at) {
            fresh_ += count;
            return;
        }
        flush();
        at_ = at, fresh_ = count;
    }
    void flush() {
        if (same_ > 0) {
            const auto jump = static_cast<std::int64_t>(from_) - static_cast<std::int64_t>(place_);
            put_number(out_, std::uint64_t{same_} << 2 | std::to_underlying(jump == 0 ? Stretch::same : Stretch::moved));
            if (jump != 0) put_number(out_, static_cast<std::uint64_t>(jump) << 1 ^ static_cast<std::uint64_t>(jump >> 63));
            place_ = from_ + same_, same_ = 0;
        }
        if (fresh_ > 0) {
            put_number(out_, std::uint64_t{fresh_} << 2 | std::to_underlying(Stretch::fresh));
            out_.append(to_.substr(at_, fresh_));
            place_ += fresh_, fresh_ = 0;
        }
    }

private:
    std::string&     out_;
    std::string_view to_;
    std::size_t      place_ = first_command;           // where the last stretch written ended, in the list that is there
    std::size_t      from_ = 0, same_ = 0;             // one of what is there …
    std::size_t      at_ = 0, fresh_ = 0;              // … or one that is new, not written yet
};

std::size_t alike(std::string_view one, std::string_view other) noexcept {
    const std::size_t most = std::min(one.size(), other.size());
    std::size_t       at = 0;
    for (; at + 8 <= most; at += 8)
        if (std::memcmp(one.data() + at, other.data() + at, 8) != 0) break;
    while (at < most && one[at] == other[at]) ++at;
    return at;
}
std::size_t alike_at_end(std::string_view one, std::string_view other) noexcept {
    const std::size_t most = std::min(one.size(), other.size());
    std::size_t       count = 0;
    for (; count + 8 <= most; count += 8)
        if (std::memcmp(one.data() + one.size() - count - 8, other.data() + other.size() - count - 8, 8) != 0) break;
    while (count < most && one[one.size() - 1 - count] == other[other.size() - 1 - count]) ++count;
    return count;
}

// One command in the place of another of its kind: what the two have at their beginning and at their end, and, where they are
// as long as each other (a transform, a run of as many glyphs), what lies between and is the same.
void instead(Stretches& out, std::string_view from, std::size_t from_at, std::string_view to, std::size_t to_at) {
    constexpr std::size_t worth = 6;  // a stretch costs about three bytes to say, and what follows it as many
    const std::size_t begin = alike(from, to);
    std::size_t       end = alike_at_end(from.substr(begin), to.substr(begin));
    out.copy(from_at, begin);
    if (from.size() == to.size()) {
        const std::size_t last = to.size() - end;
        std::size_t       written = begin;
        for (std::size_t at = begin; at < last;) {
            const std::size_t same = alike(from.substr(at, last - at), to.substr(at, last - at));
            if (same >= worth) {
                out.fresh(to_at + written, at - written);
                out.copy(from_at + at, same);
                written = at + same;
            }
            at += std::max<std::size_t>(same, 1);
        }
        out.fresh(to_at + written, last - written);
    } else {
        if (end < worth) end = 0;
        out.fresh(to_at + begin, to.size() - end - begin);
    }
    out.copy(from_at + from.size() - end, end);
}

}  // namespace

std::string difference(const Encoded& from, const Encoded& to) {
    std::string out;
    out.append(magic), out.push_back(static_cast<char>(version));
    put_fixed(out, sum_of(from.bytes), 8), put_fixed(out, sum_of(to.bytes), 8);
    put_number(out, to.bytes.size());
    if (to.at.size() <= 1 || from.at.size() <= 1) {  // nothing in one of them: the new one whole
        put_number(out, std::uint64_t{to.bytes.size()} << 2 | std::to_underlying(Stretch::fresh));
        return out.append(to.bytes);
    }
    const std::string_view there = from.bytes, wanted = to.bytes;
    const auto command = [](const Encoded& list, std::size_t index) { return std::string_view(list.bytes).substr(list.at[index], list.at[index + 1] - list.at[index]); };
    out.append(wanted.substr(0, first_command));
    Stretches stretches(out, wanted);

    // The commands that both begin with and end with, found by comparing bytes: most of a picture, most of the time.
    const std::size_t begin = first_command + alike(there.substr(first_command), wanted.substr(first_command));
    const std::size_t from_count = from.at.size() - 1, to_count = to.at.size() - 1, shorter = std::min(from_count, to_count);
    const std::size_t first = std::min(static_cast<std::size_t>(std::ranges::upper_bound(to.at, begin) - to.at.begin()) - 1, shorter);
    const std::size_t end = alike_at_end(there.substr(from.at[first]), wanted.substr(to.at[first]));
    std::size_t       after = 0;  // commands: those whose bytes are the same and that begin at the same place in both
    while (after < shorter - first && wanted.size() - to.at[to_count - after - 1] <= end &&
           there.size() - from.at[from_count - after - 1] == wanted.size() - to.at[to_count - after - 1]) ++after;
    const std::size_t from_last = from_count - after, to_last = to_count - after;
    stretches.copy(first_command, from.at[first] - first_command);

    // Between them: each command where the list that is there goes on, else where it has the same one, else new.
    std::vector<std::pair<std::uint64_t, std::uint32_t>> known;
    if (from_last - first > 1 || to_last - first > 1) {
        known.reserve(from_last - first);
        for (std::size_t index = first; index < from_last; ++index) known.emplace_back(sum_of(command(from, index)), static_cast<std::uint32_t>(index));
        std::ranges::sort(known);
    }
    std::size_t next = first;
    for (std::size_t index = first; index < to_last; ++index) {
        const std::string_view one = command(to, index);
        if (next < from_last && command(from, next) == one) {
            stretches.copy(from.at[next++], one.size());
            continue;
        }
        if (one.size() > 4 && !known.empty()) {
            const std::uint64_t sum = sum_of(one);
            auto                found = std::ranges::lower_bound(known, std::pair{sum, static_cast<std::uint32_t>(next)});
            if (found == known.end() || found->first != sum) found = std::ranges::lower_bound(known, std::pair{sum, std::uint32_t{0}});
            if (found != known.end() && found->first == sum && command(from, found->second) == one) {
                stretches.copy(from.at[found->second], one.size());
                next = found->second + 1;
                continue;
            }
        }
        if (next < from_last && command(from, next).front() == one.front()) {
            instead(stretches, command(from, next), from.at[next], one, to.at[index]);
            ++next;
        } else {
            stretches.fresh(to.at[index], one.size());
        }
    }
    stretches.copy(from.at[from_last], there.size() - from.at[from_last]);
    stretches.flush();
    return out;
}

std::expected<std::string, std::string> with_difference(std::string_view from, std::string_view difference, const WireLimits& limits) {
    if (!difference.starts_with(magic) || difference.size() <= magic.size() || static_cast<std::uint8_t>(difference[magic.size()]) != version)
        return std::unexpected(std::string("not a difference of two lists that this reads"));
    Numbers    in{difference, magic.size() + 1};
    const auto from_sum = in.fixed(8), to_sum = in.fixed(8);
    const auto size = in.number();
    if (in.failed) return std::unexpected(std::string("a difference cut short"));
    if (size > limits.bytes) return std::unexpected(std::format("a list of {} bytes; one has {} at most here", size, limits.bytes));
    if (sum_of(from) != from_sum) return std::unexpected(std::string("a difference of another list than the one that is here"));
    const auto wrong = [&] { return std::unexpected(std::format("a difference damaged before byte {} of {}", in.at, difference.size())); };
    std::string out;
    out.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(size, from.size() + difference.size())));
    if (from.size() > first_command && difference.size() - in.at >= first_command && size > first_command) {
        out.append(difference.substr(in.at, first_command));
        in.at += first_command;
    }
    std::size_t place = first_command;
    while (in.at < difference.size()) {
        const std::uint64_t word = in.number(), count = word >> 2;
        const auto          kind = word & 3;
        if (in.failed || kind > std::to_underlying(Stretch::fresh) || count > size - out.size()) return wrong();
        if (kind == std::to_underlying(Stretch::fresh)) {
            if (count > difference.size() - in.at) return wrong();
            out.append(difference.substr(in.at, static_cast<std::size_t>(count)));
            in.at += static_cast<std::size_t>(count), place += static_cast<std::size_t>(count);
            continue;
        }
        if (kind == std::to_underlying(Stretch::moved)) {
            const std::uint64_t folded = in.number();
            if (in.failed) return wrong();
            place += static_cast<std::size_t>(folded >> 1 ^ (0 - (folded & 1)));  // (one out of the list is found below)
        }
        if (place > from.size() || count > from.size() - place) return wrong();
        out.append(from.substr(place, static_cast<std::size_t>(count)));
        place += static_cast<std::size_t>(count);
    }
    if (out.size() != size || sum_of(out) != to_sum) return std::unexpected(std::string("a difference that does not give the list it says"));
    return out;
}

// ── pictures sent ──

namespace {
// A picture as it is sent: its number, the one it is told against (0: none), and its bytes.
constexpr std::size_t picture_header = 16;
}  // namespace

PictureSender::Picture PictureSender::next(const DisplayList& list) {
    Kept kept{++sent_, {}};
    if (!spare_.empty()) kept.list = std::move(spare_.back()), spare_.pop_back();
    encode(list, kept.list);
    const bool there = has_ > 0 && !kept_.empty() && kept_.front().number == has_;
    Picture picture{.number = kept.number, .against = there ? has_ : 0, .bytes = {}};
    put_fixed(picture.bytes, picture.number, 8), put_fixed(picture.bytes, picture.against, 8);
    if (there) picture.bytes += difference(kept_.front().list, kept.list);
    else picture.bytes += kept.list.bytes;
    // While nothing is heard: the one that the other has stays, and of the others the newest.
    if (kept_.size() >= most) spare_.push_back(std::move(kept_[there ? 1 : 0].list)), kept_.erase(kept_.begin() + (there ? 1 : 0));
    kept_.push_back(std::move(kept));
    return picture;
}

void PictureSender::has(std::uint64_t number) {
    if (number == 0) {  // it has none: a new one that looks
        has_ = 0;
        return;
    }
    if (number <= has_ || !std::ranges::contains(kept_, number, &Kept::number)) return;  // said late, or of one that is not kept
    has_ = number;
    while (kept_.front().number < number) {
        if (spare_.size() < 2) spare_.push_back(std::move(kept_.front().list));
        kept_.pop_front();
    }
}

std::expected<std::optional<PictureReceiver::Shown>, std::string> PictureReceiver::take(std::string_view bytes, const Remap& remap) {
    Numbers    in{bytes};
    const auto number = in.fixed(8), against = in.fixed(8);
    if (in.failed || number == 0 || against >= number) return std::unexpected(std::string("not a picture"));
    if (number <= has()) return std::nullopt;
    const std::string_view told = bytes.substr(picture_header);
    std::string            whole;
    if (against == 0) {
        whole = told;
    } else {
        const auto from = std::ranges::find(kept_, against, &std::pair<std::uint64_t, std::string>::first);
        if (from == kept_.end()) return std::unexpected(std::format("picture {} is told against {}, which is not here", number, against));
        auto made = with_difference(from->second, told, limits_);
        if (!made) return std::unexpected(std::move(made.error()));
        whole = std::move(*made);
    }
    Shown shown{.number = number, .list = {}};
    if (auto read = decode(whole, shown.list, remap, limits_); !read) return std::unexpected(std::move(read.error()));
    // None before the one that this was told against is told against again.
    while (!kept_.empty() && (kept_.front().first < against || kept_.size() >= 64)) kept_.pop_front();
    kept_.emplace_back(number, std::move(whole));
    return shown;
}

Uses uses(const DisplayList& list) {
    std::set<std::uint32_t> images, fonts, effects;
    const auto painted = [&](const Paint& paint, const auto& self) -> void {
        if (paint.kind == Paint::Kind::image || paint.kind == Paint::Kind::image_mask) images.insert(paint.image.id);
        if (paint.material) images.insert(paint.material->normal.id);
        for (const WeightedPaint& term : paint.mix) self(term.paint, self);
    };
    for (const Command& command : list.commands())
        std::visit(
            [&]<class T>(const T& one) {
                if constexpr (requires { one.paint; }) painted(one.paint, painted);
                if constexpr (std::same_as<T, DrawImage>) images.insert(one.image.id);
                if constexpr (std::same_as<T, DrawGlyphs>) fonts.insert(one.font.id);
                if constexpr (std::same_as<T, PushLayer>) effects.insert(one.effect.id);
            },
            command);
    Uses out;
    for (const std::uint32_t id : images) if (id != 0) out.images.push_back({id});
    for (const std::uint32_t id : fonts) if (id != 0) out.fonts.push_back({id});
    for (const std::uint32_t id : effects) if (id != 0) out.effects.push_back({id});
    return out;
}

}  // namespace mrender
