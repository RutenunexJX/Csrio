#include "regmap/core/sync_diff.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <tuple>
#include <type_traits>
#include <string>
#include <string_view>
#include <utility>

namespace regmap {
namespace {

struct Snapshot {
    ObjectKind kind{ObjectKind::workspace};
    ObjectId id;
    std::string name;
    std::string fingerprint;
    ObjectId parent;
    std::size_t order{0};
    SourceLocation source;
};

[[nodiscard]] std::size_t snapshotDepth(
    const std::map<ObjectId, Snapshot, std::less<>>& values,
    const Snapshot& value)
{
    std::size_t depth = 0;
    ObjectId parent = value.parent;
    while (!parent.empty()) {
        const auto found = values.find(parent);
        if (found == values.end()) {
            break;
        }
        ++depth;
        parent = found->second.parent;
    }
    return depth;
}

std::string_view rangeText(const std::optional<std::string>& value)
{
    return value ? std::string_view(*value) : std::string_view{};
}

auto properties(const Workspace& v) { return std::tie(v.name); }
auto properties(const AddressSpace& v)
{
    return std::tie(v.name, v.baseAddress, v.addressWidth, v.description);
}
auto properties(const RegisterBlock& v) { return std::tie(v.name, v.baseAddress, v.size, v.description); }
auto properties(const EnumValue& v) { return std::tie(v.name, v.value, v.description); }
auto properties(const Register& v)
{
    return std::tuple_cat(std::tie(v.name, v.offset, v.addressFixed, v.width, v.displayOrder,
        v.type, v.initialValue, v.resetValue, v.access, v.reserved, v.tags, v.description),
        std::make_tuple(rangeText(v.minimumValue), rangeText(v.maximumValue)));
}
auto properties(const Field& v)
{
    return std::tuple_cat(std::tie(v.name, v.msb, v.lsb, v.type, v.softwareAccess, v.hardwareAccess,
        v.readSideEffect, v.writeSideEffect, v.description),
        std::make_tuple(rangeText(v.minimumValue), rangeText(v.maximumValue)));
}

template <typename Projection>
struct SameTree {
    Projection project;
    template <typename T> bool operator()(const T& a, const T& b) const
    {
        if (a.id != b.id || project(a) != project(b)) return false;
        if constexpr (std::is_same_v<T, Workspace>)
            return std::ranges::equal(a.addressSpaces, b.addressSpaces, *this);
        if constexpr (std::is_same_v<T, AddressSpace>)
            return std::ranges::equal(a.blocks, b.blocks, *this);
        if constexpr (std::is_same_v<T, RegisterBlock>)
            return std::ranges::equal(a.registers, b.registers, *this);
        if constexpr (std::is_same_v<T, Register>)
            return std::ranges::equal(a.fields, b.fields, *this) &&
                   std::ranges::equal(a.enumValues, b.enumValues, *this);
        if constexpr (std::is_same_v<T, Field>)
            return std::ranges::equal(a.members, b.members, *this) &&
                   std::ranges::equal(a.enumValues, b.enumValues, *this);
        return true;
    }
};

// Internal comparison bytes. Lengths distinguish adjacent strings and vector elements.
template <typename T> requires (std::is_integral_v<T> || std::is_enum_v<T>)
void appendPart(std::string& out, T value)
{
    out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}
void appendPart(std::string& out, std::string_view value)
{
    appendPart(out, value.size());
    out.append(value);
}
void appendPart(std::string& out, const UnsignedValue& value) { appendPart(out, value.toHexString(false)); }
template <typename T> void appendPart(std::string& out, const std::optional<T>& value)
{
    appendPart(out, value.has_value());
    if (value) appendPart(out, *value);
}
void appendPart(std::string& out, const std::vector<std::string>& values)
{
    appendPart(out, values.size());
    for (const auto& value : values) appendPart(out, value);
}
template <typename T> std::string fingerprint(const T& value)
{
    std::string out;
    std::apply([&](const auto&... part) { (appendPart(out, part), ...); }, properties(value));
    return out;
}

void insertSnapshot(std::map<ObjectId, Snapshot, std::less<>>& values, Snapshot snapshot)
{
    values.insert_or_assign(snapshot.id, std::move(snapshot));
}

void insertFieldSnapshots(std::map<ObjectId, Snapshot, std::less<>>& values,
                          const std::vector<Field>& fields, const ObjectId& parent, DiffProperties mode)
{
    for (std::size_t fieldIndex = 0; fieldIndex < fields.size(); ++fieldIndex) {
        const auto& field = fields[fieldIndex];
        auto key = fingerprint(field);
        if (mode == DiffProperties::effective) appendPart(key, field.resetValue);
        insertSnapshot(
            values,
            Snapshot{ObjectKind::field, field.id, field.name, std::move(key), parent,
                     fieldIndex, field.source});
        for (std::size_t enumIndex = 0; enumIndex < field.enumValues.size(); ++enumIndex) {
            const auto& enumValue = field.enumValues[enumIndex];
            insertSnapshot(values, Snapshot{ObjectKind::enumValue, enumValue.id, enumValue.name,
                                            fingerprint(enumValue), field.id, enumIndex,
                                            enumValue.source});
        }
        insertFieldSnapshots(values, field.members, field.id, mode);
    }
}

[[nodiscard]] std::map<ObjectId, Snapshot, std::less<>> snapshots(const Workspace& workspace, DiffProperties mode)
{
    std::map<ObjectId, Snapshot, std::less<>> result;
    insertSnapshot(result, Snapshot{ObjectKind::workspace, workspace.id, workspace.name,
                                    fingerprint(workspace), {}, 0, {}});

    for (std::size_t spaceIndex = 0; spaceIndex < workspace.addressSpaces.size(); ++spaceIndex) {
        const auto& addressSpace = workspace.addressSpaces[spaceIndex];
        insertSnapshot(result,
                       Snapshot{ObjectKind::addressSpace, addressSpace.id, addressSpace.name,
                                fingerprint(addressSpace), workspace.id, spaceIndex,
                                addressSpace.source});
        for (std::size_t blockIndex = 0; blockIndex < addressSpace.blocks.size(); ++blockIndex) {
            const auto& block = addressSpace.blocks[blockIndex];
            insertSnapshot(result, Snapshot{ObjectKind::registerBlock, block.id, block.name,
                                            fingerprint(block), addressSpace.id, blockIndex,
                                            block.source});
            for (std::size_t registerIndex = 0; registerIndex < block.registers.size();
                 ++registerIndex) {
                const auto& reg = block.registers[registerIndex];
                insertSnapshot(result, Snapshot{ObjectKind::reg, reg.id, reg.name, fingerprint(reg),
                                                block.id, registerIndex, reg.source});
                for (std::size_t enumIndex = 0; enumIndex < reg.enumValues.size(); ++enumIndex) {
                    const auto& enumValue = reg.enumValues[enumIndex];
                    insertSnapshot(result,
                                   Snapshot{ObjectKind::enumValue, enumValue.id, enumValue.name,
                                            fingerprint(enumValue), reg.id, enumIndex,
                                            enumValue.source});
                }
                insertFieldSnapshots(result, reg.fields, reg.id, mode);
            }
        }
    }
    return result;
}

[[nodiscard]] ModelChange makeChange(
    const ChangeKind kind,
    const ObjectKind objectKind,
    ObjectId id,
    std::string name,
    std::string summary,
    SourceLocation beforeSource,
    SourceLocation afterSource)
{
    ModelChange result;
    result.change = kind;
    result.objectKind = objectKind;
    result.id = std::move(id);
    result.name = std::move(name);
    result.summary = std::move(summary);
    result.beforeSource = std::move(beforeSource);
    result.afterSource = std::move(afterSource);
    return result;
}

} // namespace

bool sameOrderedModel(const Workspace& before, const Workspace& after)
{
    return SameTree{[](const auto& value) { return properties(value); }}(before, after);
}

bool sameOrderedObjectNames(const Workspace& before, const Workspace& after)
{
    return SameTree{[](const auto& value) -> const std::string& { return value.name; }}(before, after);
}

struct WorkspaceDiffSnapshot::Data {
    std::map<ObjectId, Snapshot, std::less<>> values;
};

WorkspaceDiffSnapshot::WorkspaceDiffSnapshot(const Workspace& workspace, DiffProperties mode)
    : data_(std::make_shared<const Data>(Data{snapshots(workspace, mode)}))
{
}

std::vector<ModelChange> diffWorkspaces(const Workspace& before, const Workspace& after, DiffProperties mode)
{
    return diffWorkspaces(WorkspaceDiffSnapshot(before, mode), WorkspaceDiffSnapshot(after, mode));
}

std::vector<ModelChange> diffWorkspaces(
    const WorkspaceDiffSnapshot& before, const WorkspaceDiffSnapshot& after)
{
    const auto& oldSnapshots = before.data_->values;
    const auto& newSnapshots = after.data_->values;
    std::vector<ModelChange> result;

    auto oldIterator = oldSnapshots.begin();
    auto newIterator = newSnapshots.begin();
    while (oldIterator != oldSnapshots.end() || newIterator != newSnapshots.end()) {
        if (newIterator == newSnapshots.end() ||
            (oldIterator != oldSnapshots.end() && oldIterator->first < newIterator->first)) {
            const Snapshot& value = oldIterator->second;
            result.push_back(makeChange(
                ChangeKind::removed, value.kind, value.id, value.name,
                "Removed", value.source, {}));
            ++oldIterator;
            continue;
        }
        if (oldIterator == oldSnapshots.end() || newIterator->first < oldIterator->first) {
            const Snapshot& value = newIterator->second;
            result.push_back(makeChange(
                ChangeKind::added, value.kind, value.id, value.name,
                "Added", {}, value.source));
            ++newIterator;
            continue;
        }

        const Snapshot& oldValue = oldIterator->second;
        const Snapshot& newValue = newIterator->second;
        const bool typeChanged = oldValue.kind != newValue.kind;
        const bool propertiesChanged = oldValue.fingerprint != newValue.fingerprint;
        const bool structureChanged = oldValue.parent != newValue.parent ||
            oldValue.order != newValue.order;
        if (typeChanged || propertiesChanged || structureChanged) {
            std::string summary;
            if (typeChanged) {
                summary = "Object type changed";
            } else if (propertiesChanged && structureChanged) {
                summary = "Properties changed; moved or reordered";
            } else if (propertiesChanged) {
                summary = "Properties changed";
            } else {
                summary = "Moved or reordered";
            }
            result.push_back(makeChange(
                ChangeKind::modified, newValue.kind, newValue.id,
                newValue.name, std::move(summary), oldValue.source,
                newValue.source));
        }
        ++oldIterator;
        ++newIterator;
    }
    for (auto& change : result) {
        const auto oldValue = oldSnapshots.find(change.id);
        const auto newValue = newSnapshots.find(change.id);
        if (oldValue != oldSnapshots.end()) {
            change.beforeParentId = oldValue->second.parent;
            change.beforeOrder = oldValue->second.order;
            change.beforeDepth = snapshotDepth(oldSnapshots, oldValue->second);
        }
        if (newValue != newSnapshots.end()) {
            change.afterParentId = newValue->second.parent;
            change.afterOrder = newValue->second.order;
            change.afterDepth = snapshotDepth(newSnapshots, newValue->second);
        }
        change.stableId = "external:" +
            std::string(toString(change.objectKind)) + ':' + change.id;
        if (!change.afterParentId.empty() &&
            !oldSnapshots.contains(change.afterParentId)) {
            change.dependencies.push_back(change.afterParentId);
        }
    }
    return result;
}

std::string_view toString(ObjectKind kind) noexcept
{
    switch (kind) {
    case ObjectKind::workspace:
        return "Workspace";
    case ObjectKind::addressSpace:
        return "Page";
    case ObjectKind::registerBlock:
        return "Register Block";
    case ObjectKind::reg:
        return "Register";
    case ObjectKind::field:
        return "Field";
    case ObjectKind::enumValue:
        return "Enum Value";
    }
    return "Unknown";
}

std::string_view toString(ChangeKind kind) noexcept
{
    switch (kind) {
    case ChangeKind::added:
        return "Added";
    case ChangeKind::removed:
        return "Removed";
    case ChangeKind::modified:
        return "Modified";
    }
    return "Unknown";
}

} // namespace regmap
