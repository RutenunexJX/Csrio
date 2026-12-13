#pragma once

#include "regmap/core/model.hpp"

namespace regmap {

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
