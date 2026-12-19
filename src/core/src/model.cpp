#include "regmap/core/model.hpp"

#include <limits>

namespace regmap {

namespace {
void deriveFieldResets(std::vector<Field>& fields,
                       const std::optional<UnsignedValue>& registerReset,
                       std::uint64_t registerWidth,
                       const SourceLocation& resetSource,
                       std::uint64_t parentLsb = 0)
{
    for (auto& field : fields) {
        const std::uint64_t width = field.width();
        const bool offsetValid =
            field.lsb <= std::numeric_limits<std::uint64_t>::max() - parentLsb;
        const std::uint64_t absoluteLsb = offsetValid
            ? parentLsb + field.lsb
            : std::numeric_limits<std::uint64_t>::max();
        const bool rangeValid = registerReset.has_value() && offsetValid && width > 0 &&
            absoluteLsb <= registerWidth && width <= registerWidth - absoluteLsb;
        if (rangeValid) {
            field.resetValue = registerReset->slice(absoluteLsb, width);
            field.propertySources["reset"] = resetSource;
        } else {
            field.resetValue.reset();
            field.propertySources.erase("reset");
        }
        deriveFieldResets(field.members, registerReset, registerWidth, resetSource, absoluteLsb);
    }
}
} // namespace

void deriveFieldResets(Register& reg)
{
    const auto source = reg.propertySources.find("reset");
    deriveFieldResets(reg.fields, reg.resetValue, reg.width,
                      source == reg.propertySources.end() ? reg.source : source->second);
}

bool SourceLocation::empty() const noexcept
{
    return workbook.empty() && sheet.empty() && !row.has_value() && !column.has_value()
        && cell.empty();
}

std::uint64_t Field::width() const noexcept
{
    if (msb < lsb) {
        return 0;
    }
    return static_cast<std::uint64_t>(msb) - static_cast<std::uint64_t>(lsb) + 1;
}

} // namespace regmap
