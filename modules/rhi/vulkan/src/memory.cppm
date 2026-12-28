// The card's memory, taken in blocks and given out in pieces: a driver allows a few thousand allocations, and each costs.
export module mrender.rhi.vulkan.api:memory;

import std;
import vulkan;

namespace mrender::rhi::vulkan {

using Calls = vk::detail::DispatchLoaderDynamic;

struct Piece {
    vk::DeviceMemory memory;
    vk::DeviceSize   offset = 0, size = 0;
    std::byte*       mapped = nullptr;  // where the program reaches it, for memory it can reach
    std::uint32_t    block = 0;         // its number here; 0: none
};

class Memory {
public:
    // What a piece is for: the first kind of memory that has all of `wants` is taken, else one that has `needs`.
    struct For {
        vk::MemoryPropertyFlags needs, wants;
        bool                    image = false;  // images and buffers do not share a block (bufferImageGranularity)
    };
    static constexpr For card_buffer{vk::MemoryPropertyFlagBits::eDeviceLocal, {}, false};
    static constexpr For card_image{vk::MemoryPropertyFlagBits::eDeviceLocal, {}, true};
    static constexpr For written{vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent, {}, false};
    static constexpr For read{vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent, vk::MemoryPropertyFlagBits::eHostCached, false};

    Memory(const Calls& calls, vk::PhysicalDevice card, vk::Device device) : calls_(calls), device_(device) { card.getMemoryProperties(&kinds_, calls_); }

    vk::Result take(const vk::MemoryRequirements& of, For what, Piece& out);
    void       give(const Piece& piece);
    void       release_all();

private:
    static constexpr vk::DeviceSize block_size = 64u << 20;

    struct Block {
        vk::DeviceMemory                         memory;
        vk::DeviceSize                           size = 0;
        std::byte*                               mapped = nullptr;
        std::uint32_t                            kind = 0;
        bool                                     image = false;
        std::map<vk::DeviceSize, vk::DeviceSize> free;  // from → how much
    };

    std::optional<std::uint32_t> kind_for(std::uint32_t allowed, For what) const;

    const Calls&                       calls_;
    vk::Device                         device_;
    vk::PhysicalDeviceMemoryProperties kinds_;
    std::map<std::uint32_t, Block>     blocks_;
    std::uint32_t                      last_ = 0;
};

std::optional<std::uint32_t> Memory::kind_for(std::uint32_t allowed, For what) const {
    for (const auto wanted : {what.needs | what.wants, what.needs})
        for (std::uint32_t kind = 0; kind < kinds_.memoryTypeCount; ++kind)
            if ((allowed >> kind & 1u) && (kinds_.memoryTypes[kind].propertyFlags & wanted) == wanted) return kind;
    // A card with no memory of its own calls none "local": any will do.
    if (!(what.needs & vk::MemoryPropertyFlagBits::eHostVisible))
        for (std::uint32_t kind = 0; kind < kinds_.memoryTypeCount; ++kind)
            if (allowed >> kind & 1u) return kind;
    return std::nullopt;
}

vk::Result Memory::take(const vk::MemoryRequirements& of, For what, Piece& out) {
    const auto kind = kind_for(of.memoryTypeBits, what);
    if (!kind) return vk::Result::eErrorFeatureNotPresent;
    const auto up = [](vk::DeviceSize at, vk::DeviceSize to) { return (at + to - 1) / to * to; };
    const auto from = [&](std::uint32_t number, Block& block) {
        for (auto free = block.free.begin(); free != block.free.end(); ++free) {
            const auto begin = free->first, end = begin + free->second, at = up(begin, of.alignment);
            if (at + of.size > end) continue;
            block.free.erase(free);
            if (at > begin) block.free.emplace(begin, at - begin);
            if (end > at + of.size) block.free.emplace(at + of.size, end - at - of.size);
            out = {block.memory, at, of.size, block.mapped ? block.mapped + at : nullptr, number};
            return true;
        }
        return false;
    };
    for (auto& [number, block] : blocks_)
        if (block.kind == *kind && block.image == what.image && from(number, block)) return vk::Result::eSuccess;

    // A large one has a block of its own; a heap that is small is not taken an eighth at a time or more.
    const auto heap = kinds_.memoryHeaps[kinds_.memoryTypes[*kind].heapIndex].size;
    Block      made{.size = std::max(of.size, std::min(block_size, heap / 16)), .kind = *kind, .image = what.image};
    if (of.size > block_size / 2) made.size = of.size;
    vk::MemoryAllocateInfo info;
    info.allocationSize = made.size;
    info.memoryTypeIndex = *kind;
    if (const auto result = device_.allocateMemory(&info, nullptr, &made.memory, calls_); result != vk::Result::eSuccess) return result;
    // By its kind, not by who asks first: on a card with no memory apart from the program's, one kind is for both.
    if (kinds_.memoryTypes[*kind].propertyFlags & vk::MemoryPropertyFlagBits::eHostVisible) {
        void* at = nullptr;
        if (const auto result = device_.mapMemory(made.memory, 0, vk::WholeSize, {}, &at, calls_); result != vk::Result::eSuccess) {
            device_.freeMemory(made.memory, nullptr, calls_);
            return result;
        }
        made.mapped = static_cast<std::byte*>(at);
    }
    made.free.emplace(0, made.size);
    const auto placed = blocks_.emplace(++last_, std::move(made)).first;
    return from(placed->first, placed->second) ? vk::Result::eSuccess : vk::Result::eErrorOutOfDeviceMemory;
}

void Memory::give(const Piece& piece) {
    const auto found = blocks_.find(piece.block);
    if (found == blocks_.end()) return;
    Block& block = found->second;
    auto   at = block.free.emplace(piece.offset, piece.size).first;
    if (const auto after = std::next(at); after != block.free.end() && at->first + at->second == after->first) at->second += after->second, block.free.erase(after);
    if (at != block.free.begin())
        if (const auto before = std::prev(at); before->first + before->second == at->first) before->second += at->second, block.free.erase(at);
    // One block of a kind that is all free is kept for the next; another is let go.
    const auto all_free = [](const Block& one) { return one.free.size() == 1 && one.free.begin()->second == one.size; };
    if (!all_free(block)) return;
    const bool another = std::ranges::any_of(blocks_, [&](const auto& one) { return one.first != piece.block && one.second.kind == block.kind && one.second.image == block.image && all_free(one.second); });
    if (!another && block.size <= block_size) return;
    device_.freeMemory(block.memory, nullptr, calls_);
    blocks_.erase(found);
}

void Memory::release_all() {
    for (auto& [number, block] : blocks_) device_.freeMemory(block.memory, nullptr, calls_);
    blocks_.clear();
}

}  // namespace mrender::rhi::vulkan
