#pragma once

#include "regmap/core/model.hpp"
#include <limits>

namespace regmap::ui {
inline void refreshFieldResets(Field& field, const std::optional<UnsignedValue>& reset,
                               std::uint64_t parentLsb)
{
    if (!reset || field.msb < field.lsb ||
        field.lsb > std::numeric_limits<std::uint64_t>::max() - parentLsb) {
        field.resetValue.reset();
        for (auto& member : field.members)
            refreshFieldResets(member, std::nullopt, 0);
        return;
    }
    const auto lsb = parentLsb + field.lsb;
    field.resetValue = reset->slice(lsb, field.width());
    for (auto& member : field.members)
        refreshFieldResets(member, reset, lsb);
}

inline void refreshRegisterFieldResets(Register& reg)
{
    for (auto& field : reg.fields)
        refreshFieldResets(field, reg.resetValue, 0);
}
} // namespace regmap::ui
