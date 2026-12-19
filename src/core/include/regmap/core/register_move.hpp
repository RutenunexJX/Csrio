#pragma once

#include "regmap/core/model.hpp"

namespace regmap {

// With no start, try appending first and then wrap to the earliest free slot.
// With an explicit start, search only at or above that offset.
[[nodiscard]] std::optional<std::uint64_t> availableRegisterRangeOffset(
    const Workspace& workspace, const RegisterBlock& block, std::optional<std::uint64_t> start,
    std::uint64_t span = 4);

struct RegisterOffsetChange {
    ObjectId id;
    std::uint64_t before;
    std::uint64_t after;
};

enum class RegisterSlotOrder { address, table };

// An empty anchor means the end. Invalid requests return nullopt without editing.
[[nodiscard]] std::optional<std::vector<RegisterOffsetChange>> moveRegisterSlots(
    std::vector<Register>& registers, const std::vector<ObjectId>& ids, const ObjectId& beforeId,
    RegisterSlotOrder order);

} // namespace regmap
