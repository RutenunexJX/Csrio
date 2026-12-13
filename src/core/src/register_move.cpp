#include "regmap/core/register_move.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <tuple>
#include <utility>

namespace regmap {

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
