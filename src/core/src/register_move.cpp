#include "regmap/core/register_move.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <tuple>
#include <utility>

namespace regmap {

std::optional<std::uint64_t> availableRegisterRangeOffset(
    const Workspace& workspace, const RegisterBlock& block, std::optional<std::uint64_t> start,
    std::uint64_t span)
{
    const auto page = std::ranges::find_if(workspace.addressSpaces, [&](const AddressSpace& space) {
        return std::ranges::find(space.blocks, block.id, &RegisterBlock::id) != space.blocks.end();
    });
    if (page == workspace.addressSpaces.end() || !page->addressWidth || page->addressWidth > 64 ||
        !span || block.size == 0) return std::nullopt;

    // Inclusive byte limits also represent the slot ending at UINT64_MAX.
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    const auto pageLast = max >> (64 - page->addressWidth);
    if (page->baseAddress > pageLast || block.baseAddress > pageLast - page->baseAddress)
        return std::nullopt;
    auto limit = pageLast - page->baseAddress - block.baseAddress;
    if (block.size) limit = std::min(limit, *block.size - 1);
    if (span - 1 > limit) return std::nullopt;
    const auto lastStart = limit - (span - 1);

    std::vector<std::pair<std::uint64_t, std::uint64_t>> occupied;
    std::uint64_t append = 0;
    const auto reserve = [&](std::uint64_t first, std::uint64_t size) {
        if (!size || size - 1 > max - first) return false;
        const auto last = first + (size - 1);
        if (last >= block.baseAddress && first <= block.baseAddress + limit)
            occupied.emplace_back(std::max(first, block.baseAddress) - block.baseAddress,
                                  last - block.baseAddress);
        return true;
    };
    for (const auto& sibling : page->blocks) {
        const bool own = sibling.id == block.id;
        if (!own && sibling.size) {
            if (!reserve(sibling.baseAddress, *sibling.size)) return std::nullopt;
            continue;
        }
        for (const auto& existing : sibling.registers) {
            if (existing.offset > max - sibling.baseAddress ||
                !reserve(sibling.baseAddress + existing.offset, 4)) return std::nullopt;
            if (own) append = std::max(append, existing.offset > max - 4 ? max : existing.offset + 4);
        }
    }
    std::ranges::sort(occupied);
    const auto available = [&](std::uint64_t firstOffset) -> std::optional<std::uint64_t> {
        const auto align = [](std::uint64_t value) {
            return value > max - 3 ? max : (value + 3) & ~std::uint64_t{3};
        };
        auto candidate = align(firstOffset);
        for (const auto& [first, last] : occupied) {
            if (candidate > lastStart || candidate == max) return std::nullopt;
            if (last < candidate) continue;
            if (candidate < first && first - candidate >= span) return candidate;
            if (last == max) return std::nullopt;
            candidate = align(last + 1);
        }
        return candidate <= lastStart && candidate != max ? std::optional{candidate} : std::nullopt;
    };
    if (start) return available(*start);
    if (append != 0) {
        if (const auto result = available(append)) return result;
    }
    return available(0);
}

std::optional<std::vector<RegisterOffsetChange>> moveRegisterSlots(
    std::vector<Register>& registers, const std::vector<ObjectId>& ids, const ObjectId& beforeId,
    RegisterSlotOrder order)
{
    std::map<ObjectId, std::size_t> selected;
    for (std::size_t index = 0; index < ids.size(); ++index) {
        if (ids[index] == beforeId || !selected.emplace(ids[index], index).second)
            return std::nullopt;
    }
    // A table drop targets visible rows. A CLI placement targets physical offsets.
    std::vector<Register*> positions;
    for (auto& reg : registers) positions.push_back(&reg);
    if (order == RegisterSlotOrder::address) {
        std::ranges::sort(positions, [](const auto* a, const auto* b) {
            return std::tie(a->offset, a->id) < std::tie(b->offset, b->id);
        });
    }
    std::vector<Register*> movable, remaining, moving(ids.size());
    std::optional<std::size_t> insertion;
    for (auto* reg : positions) {
        if (reg->id == beforeId) insertion = remaining.size();
        if (reg->addressFixed) continue;
        movable.push_back(reg);
        const auto found = selected.find(reg->id);
        if (found == selected.end()) remaining.push_back(reg);
        else moving[found->second] = reg;
    }
    if (ids.empty() || (!beforeId.empty() && !insertion) ||
        std::ranges::find(moving, nullptr) != moving.end()) return std::nullopt;
    const auto position = static_cast<std::ptrdiff_t>(insertion.value_or(remaining.size()));
    remaining.insert(remaining.begin() + position, moving.begin(), moving.end());

    // Exchange just the owners of affected slots. Keep every other YAML row intact.
    std::vector<RegisterOffsetChange> changes;
    std::vector<Register> replacements;
    for (std::size_t i = 0; i < movable.size(); ++i) {
        if (remaining[i] == movable[i]) continue;
        changes.push_back({remaining[i]->id, remaining[i]->offset, movable[i]->offset});
    }
    replacements.reserve(changes.size());
    for (std::size_t i = 0; i < movable.size(); ++i)
        if (remaining[i] != movable[i]) replacements.push_back(std::move(*remaining[i]));
    std::size_t next = 0;
    for (std::size_t i = 0; i < movable.size(); ++i) {
        if (remaining[i] == movable[i]) continue;
        *movable[i] = std::move(replacements[next]);
        movable[i]->offset = changes[next++].after;
    }
    return changes;
}

} // namespace regmap
