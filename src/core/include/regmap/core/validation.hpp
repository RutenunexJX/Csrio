#pragma once

#include "regmap/core/diagnostic.hpp"
#include "regmap/core/model.hpp"

#include <string_view>
#include <vector>

namespace regmap {

[[nodiscard]] bool isValidStableId(std::string_view value);
[[nodiscard]] std::vector<Diagnostic> validateWorkspace(const Workspace& workspace);

} // namespace regmap
