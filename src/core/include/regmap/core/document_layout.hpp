#pragma once
#include "regmap/core/model.hpp"
#include <map>

namespace regmap {
// Both reorder and export start from model order until a sibling has an explicit rank.
[[nodiscard]] std::vector<const Register*> documentRegisters(const RegisterBlock& block);
[[nodiscard]] std::vector<const Field*> documentFields(const std::vector<Field>& fields);
// References are confined to adjacent bit ranges under the same parent.
[[nodiscard]] std::map<ObjectId, ObjectId> consecutiveEnumReferences(const std::vector<const Field*>& orderedFields);
} // namespace regmap
