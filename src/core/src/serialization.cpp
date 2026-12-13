#include "regmap/core/serialization.hpp"

#include "regmap/core/model_tokens.hpp"
#include "project_document.hpp"
#include "atomic_file_writer.hpp"
#include "path_identity.hpp"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include "windows_file.hpp"
#endif
#include <QIODevice>
#include <QString>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace regmap {
namespace {

constexpr std::string_view invalidYamlCode = "RM1100";
constexpr std::string_view missingValueCode = "RM1101";
constexpr std::string_view invalidValueCode = "RM1102";
constexpr std::string_view writeFailureCode = "RM1103";
constexpr std::string_view legacyResetMigrationCode = "RM1104";
constexpr std::string_view legacyResetConflictCode = "RM1105";
constexpr std::string_view duplicateKeyCode = "RM1106";

[[nodiscard]] SourceLocation yamlLocation(const std::filesystem::path& path, const YAML::Mark& mark,
                                          std::string yamlPath = {})
{
    SourceLocation location;
    location.workbook = path;
    location.sheet = "Project Model";
    if (!mark.is_null()) {
        location.row = static_cast<std::uint32_t>(mark.line + 1);
        location.column = static_cast<std::uint32_t>(mark.column + 1);
    }
    location.cell = std::move(yamlPath);
    return location;
}

void addDiagnostic(std::vector<Diagnostic>& diagnostics, std::string_view code, std::string message,
                   const std::filesystem::path& filePath, const YAML::Node& node = {},
                   std::string yamlPath = {}, ObjectId objectId = {},
                   DiagnosticSeverity severity = DiagnosticSeverity::error)
{
    Diagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.severity = severity;
    diagnostic.message = std::move(message);
    diagnostic.objectId = std::move(objectId);
    diagnostic.source = yamlLocation(filePath, node.Mark(), std::move(yamlPath));
    diagnostics.push_back(std::move(diagnostic));
}

void addSourceDiagnostic(std::vector<Diagnostic>& diagnostics, std::string_view code,
                         std::string message, const SourceLocation& source, ObjectId objectId,
                         DiagnosticSeverity severity)
{
    Diagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.severity = severity;
    diagnostic.message = std::move(message);
    diagnostic.objectId = std::move(objectId);
    diagnostic.source = source;
    diagnostics.push_back(std::move(diagnostic));
}

[[nodiscard]] std::string childPath(std::string_view parent, std::string_view child)
{
    if (parent.empty()) {
        return std::string(child);
    }
    std::string result;
    result.reserve(parent.size() + 1 + child.size());
    result.append(parent).push_back('.');
    return result.append(child);
}

[[nodiscard]] std::string indexedPath(std::string_view parent, std::size_t index)
{
    return std::string(parent) + '[' + std::to_string(index) + ']';
}

// Read keys once per YAML object. Value decoding and source locations use the same nodes.
class ModelMapping {
public:
    ModelMapping(const YAML::Node& mapping, const std::filesystem::path& filePath,
                 std::string_view path, std::vector<Diagnostic>& diagnostics) : node(mapping)
    {
        entries_.reserve(node.size());
        for (const auto& item : node) {
            if (!item.first.IsScalar()) continue;
            const auto& key = item.first.Scalar();
            const auto [it, inserted] = entries_.try_emplace(key, item.second, item.first.Mark());
            if (inserted) continue;
            const auto keyPath = childPath(path, key);
            const auto& first = it->second.mark;
            const auto repeat = item.first.Mark();
            addDiagnostic(diagnostics, duplicateKeyCode, "Duplicate YAML key '" + key +
                "' in the same mapping (first at " + std::to_string(first.line + 1) + ":" +
                std::to_string(first.column + 1) + ", repeated at " + std::to_string(repeat.line + 1) +
                ":" + std::to_string(repeat.column + 1) + ").", filePath, item.first, keyPath);
            diagnostics.back().relatedSource = yamlLocation(filePath, first, keyPath);
        }
    }
    const YAML::Node& operator[](std::string_view key) const
    {
        const auto it = entries_.find(key);
        if (it != entries_.end()) return it->second.value;
        static const YAML::Node absent(YAML::NodeType::Undefined);
        return absent;
    }
    const YAML::Node& node;
private:
    struct Entry { YAML::Node value; YAML::Mark mark; };
    std::unordered_map<std::string_view, Entry> entries_;
};

[[nodiscard]] std::optional<std::string> scalar(const ModelMapping& parent, std::string_view key,
                                                bool required,
                                                const std::filesystem::path& filePath,
                                                std::string_view parentPath,
                                                std::vector<Diagnostic>& diagnostics)
{
    const auto& node = parent[key];
    if (!node) {
        if (required) {
            const auto path = childPath(parentPath, key);
            addDiagnostic(diagnostics, missingValueCode, "Missing required value '" + path + "'.",
                          filePath, parent.node, path);
        }
        return std::nullopt;
    }
    if (!node.IsScalar()) {
        const auto path = childPath(parentPath, key);
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be a scalar.",
                      filePath, node, path);
        return std::nullopt;
    }
    const auto& value = node.Scalar();
    if (value.empty() && required) {
        const auto path = childPath(parentPath, key);
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must not be empty.",
                      filePath, node, path);
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] std::optional<bool> boolValue(const ModelMapping& parent, std::string_view key,
                                            bool required, const std::filesystem::path& filePath,
                                            std::string_view parentPath,
                                            std::vector<Diagnostic>& diagnostics)
{
    const auto value = scalar(parent, key, required, filePath, parentPath, diagnostics);
    if (!value) {
        return std::nullopt;
    }
    std::string token;
    token.reserve(value->size());
    std::ranges::transform(*value, std::back_inserter(token), [](char character) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    });
    if (token == "true" || token == "yes" || token == "1") {
        return true;
    }
    if (token == "false" || token == "no" || token == "0") {
        return false;
    }
    const std::string path = childPath(parentPath, key);
    addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be true or false.",
                  filePath, parent[key], path);
    return std::nullopt;
}

[[nodiscard]] std::optional<UnsignedValue> unsignedValue(const ModelMapping& parent,
                                                         std::string_view key, bool required,
                                                         const std::filesystem::path& filePath,
                                                         std::string_view parentPath,
                                                         std::vector<Diagnostic>& diagnostics)
{
    const auto value = scalar(parent, key, required, filePath, parentPath, diagnostics);
    if (!value) {
        return std::nullopt;
    }
    const auto parsed = UnsignedValue::parse(*value);
    if (!parsed) {
        const std::string path = childPath(parentPath, key);
        addDiagnostic(diagnostics, invalidValueCode,
                      "Value '" + path + "' must be an unsigned integer.", filePath,
                      parent[key], path);
    }
    return parsed;
}

[[nodiscard]] std::optional<std::uint64_t> uint64Value(const ModelMapping& parent,
                                                       std::string_view key, bool required,
                                                       const std::filesystem::path& filePath,
                                                       std::string_view parentPath,
                                                       std::vector<Diagnostic>& diagnostics)
{
    const auto value = unsignedValue(parent, key, required, filePath, parentPath, diagnostics);
    if (!value) {
        return std::nullopt;
    }
    const auto result = value->toUInt64();
    if (!result) {
        const std::string path = childPath(parentPath, key);
        addDiagnostic(diagnostics, invalidValueCode,
                      "Value '" + path + "' exceeds the supported 64-bit range.", filePath,
                      parent[key], path);
    }
    return result;
}

[[nodiscard]] std::optional<std::uint32_t> uint32Value(const ModelMapping& parent,
                                                       std::string_view key, bool required,
                                                       const std::filesystem::path& filePath,
                                                       std::string_view parentPath,
                                                       std::vector<Diagnostic>& diagnostics)
{
    const auto value = uint64Value(parent, key, required, filePath, parentPath, diagnostics);
    if (!value) {
        return std::nullopt;
    }
    if (*value > std::numeric_limits<std::uint32_t>::max()) {
        const std::string path = childPath(parentPath, key);
        addDiagnostic(diagnostics, invalidValueCode,
                      "Value '" + path + "' exceeds the supported 32-bit range.", filePath,
                      parent[key], path);
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(*value);
}

[[nodiscard]] YAML::Node sequence(const ModelMapping& parent, std::string_view key, bool required,
                                  const std::filesystem::path& filePath,
                                  std::string_view parentPath, std::vector<Diagnostic>& diagnostics)
{
    const auto& node = parent[key];
    if (!node) {
        if (required) {
            const auto path = childPath(parentPath, key);
            addDiagnostic(diagnostics, missingValueCode,
                          "Missing required sequence '" + path + "'.", filePath, parent.node, path);
        }
        return {};
    }
    if (!node.IsSequence()) {
        const auto path = childPath(parentPath, key);
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be a sequence.",
                      filePath, node, path);
        return {};
    }
    return node;
}

template <typename Object>
void setObjectSource(Object& object, const std::filesystem::path& filePath, const YAML::Node& node,
                     const std::string& path)
{
    object.source = yamlLocation(filePath, node.Mark(), path);
}

template <typename Object>
void setPropertySource(Object& object, std::string property, const std::filesystem::path& filePath,
                       const ModelMapping& parent, std::string_view key, std::string path)
{
    const auto& node = parent[key];
    object.propertySources.insert_or_assign(
        std::move(property),
        yamlLocation(filePath, node ? node.Mark() : parent.node.Mark(), std::move(path)));
}

template <typename Enum, typename Parser>
[[nodiscard]] Enum enumValue(const ModelMapping& parent, std::string_view key, Enum fallback,
                             Parser parser, const std::filesystem::path& filePath,
                             std::string_view parentPath, std::vector<Diagnostic>& diagnostics)
{
    const auto value = scalar(parent, key, false, filePath, parentPath, diagnostics);
    if (!value) {
        return fallback;
    }
    const auto parsed = parser(*value);
    if (!parsed) {
        const std::string path = childPath(parentPath, key);
        addDiagnostic(diagnostics, invalidValueCode,
                      "Value '" + path + "' has an unsupported token '" + *value + "'.", filePath,
                      parent[key], path);
        return fallback;
    }
    return *parsed;
}

[[nodiscard]] EnumValue parseEnumValue(const YAML::Node& node,
                                       const std::filesystem::path& filePath,
                                       const std::string& path,
                                       std::vector<Diagnostic>& diagnostics)
{
    EnumValue result;
    setObjectSource(result, filePath, node, path);
    if (!node.IsMap()) {
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be a mapping.",
                      filePath, node, path);
        return result;
    }

    const ModelMapping properties(node, filePath, path, diagnostics);
    result.id = scalar(properties, "id", true, filePath, path, diagnostics).value_or("");
    result.name = scalar(properties, "name", true, filePath, path, diagnostics).value_or("");
    result.value =
        unsignedValue(properties, "value", true, filePath, path, diagnostics).value_or(UnsignedValue{});
    result.description =
        scalar(properties, "description", false, filePath, path, diagnostics).value_or("");
    setPropertySource(result, "name", filePath, properties, "name", childPath(path, "name"));
    setPropertySource(result, "value", filePath, properties, "value", childPath(path, "value"));
    return result;
}

[[nodiscard]] Field parseField(const YAML::Node& node, const std::filesystem::path& filePath,
                               const std::string& path, std::vector<Diagnostic>& diagnostics)
{
    Field result;
    setObjectSource(result, filePath, node, path);
    if (!node.IsMap()) {
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be a mapping.",
                      filePath, node, path);
        return result;
    }

    const ModelMapping properties(node, filePath, path, diagnostics);
    result.id = scalar(properties, "id", true, filePath, path, diagnostics).value_or("");
    result.name = scalar(properties, "name", true, filePath, path, diagnostics).value_or("");
    result.msb = uint32Value(properties, "msb", true, filePath, path, diagnostics).value_or(0);
    result.lsb = uint32Value(properties, "lsb", true, filePath, path, diagnostics).value_or(0);
    result.type = enumValue<FieldType>(properties, "type", FieldType::bits, parseFieldType, filePath,
                                       path, diagnostics);
    result.softwareAccess = enumValue<AccessMode>(properties, "sw_access", AccessMode::readWrite,
                                                  parseAccessMode, filePath, path, diagnostics);
    result.hardwareAccess = enumValue<AccessMode>(properties, "hw_access", AccessMode::none,
                                                  parseAccessMode, filePath, path, diagnostics);
    result.resetValue = unsignedValue(properties, "reset", false, filePath, path, diagnostics);
    result.readSideEffect =
        enumValue<ReadSideEffect>(properties, "read_side_effect", ReadSideEffect::none,
                                  parseReadSideEffect, filePath, path, diagnostics);
    result.writeSideEffect =
        enumValue<WriteSideEffect>(properties, "write_side_effect", WriteSideEffect::write,
                                   parseWriteSideEffect, filePath, path, diagnostics);
    result.description =
        scalar(properties, "description", false, filePath, path, diagnostics).value_or("");
    result.minimumValue = scalar(properties, "minimum", false, filePath, path, diagnostics);
    result.maximumValue = scalar(properties, "maximum", false, filePath, path, diagnostics);

    setPropertySource(result, "name", filePath, properties, "name", childPath(path, "name"));
    setPropertySource(result, "msb", filePath, properties, "msb", childPath(path, "msb"));
    setPropertySource(result, "lsb", filePath, properties, "lsb", childPath(path, "lsb"));
    setPropertySource(result, "type", filePath, properties, "type", childPath(path, "type"));
    setPropertySource(result, "sw_access", filePath, properties, "sw_access",
                      childPath(path, "sw_access"));
    setPropertySource(result, "hw_access", filePath, properties, "hw_access",
                      childPath(path, "hw_access"));
    setPropertySource(result, "reset", filePath, properties, "reset", childPath(path, "reset"));
    setPropertySource(result, "read_side_effect", filePath, properties, "read_side_effect",
                      childPath(path, "read_side_effect"));
    setPropertySource(result, "write_side_effect", filePath, properties, "write_side_effect",
                      childPath(path, "write_side_effect"));
    setPropertySource(result, "minimum", filePath, properties, "minimum", childPath(path, "minimum"));
    setPropertySource(result, "maximum", filePath, properties, "maximum", childPath(path, "maximum"));

    const std::string valuesPath = childPath(path, "enum_values");
    const YAML::Node values = sequence(properties, "enum_values", false, filePath, path, diagnostics);
    result.enumValues.reserve(values.size());
    for (std::size_t index = 0; index < values.size(); ++index) {
        result.enumValues.push_back(
            parseEnumValue(values[index], filePath, indexedPath(valuesPath, index), diagnostics));
    }

    const std::string membersPath = childPath(path, "members");
    const YAML::Node members = sequence(properties, "members", false, filePath, path, diagnostics);
    result.members.reserve(members.size());
    for (std::size_t index = 0; index < members.size(); ++index) {
        result.members.push_back(
            parseField(members[index], filePath, indexedPath(membersPath, index), diagnostics));
    }
    return result;
}

void normalizeFieldResets(std::vector<Field>& fields,
                          const std::optional<UnsignedValue>& registerReset,
                          std::uint64_t registerWidth, const SourceLocation& resetSource,
                          std::uint64_t parentLsb = 0)
{
    for (auto& field : fields) {
        const std::uint64_t width = field.width();
        const std::uint64_t absoluteLsb = parentLsb + field.lsb;
        const bool rangeValid = width > 0 && absoluteLsb >= parentLsb &&
            absoluteLsb <= registerWidth && width <= registerWidth - absoluteLsb;
        if (!registerReset.has_value() || !rangeValid) {
            field.resetValue.reset();
            field.propertySources.erase("reset");
        } else {
            field.resetValue = registerReset->slice(absoluteLsb, width);
            field.propertySources["reset"] = resetSource;
        }
        normalizeFieldResets(field.members, registerReset, registerWidth, resetSource,
                             absoluteLsb);
    }
}

struct LegacyResetMigration {
    UnsignedValue value;
    std::vector<std::optional<bool>> assignedBits;
    std::optional<SourceLocation> firstSource;
    bool foundReset {false};
    bool hasConflict {false};
};

void collectLegacyFieldResets(const std::vector<Field>& fields, std::uint64_t registerWidth,
                              std::vector<Diagnostic>& diagnostics,
                              LegacyResetMigration& migration, std::uint64_t parentLsb = 0)
{
    for (const auto& field : fields) {
        const std::uint64_t width = field.width();
        const std::uint64_t absoluteLsb = parentLsb + field.lsb;
        const bool rangeValid = registerWidth >= 1 && registerWidth <= 32 && width > 0 &&
            absoluteLsb >= parentLsb &&
            absoluteLsb <= registerWidth && width <= registerWidth - absoluteLsb;
        if (field.resetValue) {
            migration.foundReset = true;
            const auto source = field.propertySources.contains("reset")
                ? field.propertySources.at("reset")
                : field.source;
            if (!migration.firstSource) {
                migration.firstSource = source;
            }
            if (!rangeValid || !field.resetValue->fitsInBits(static_cast<std::size_t>(width))) {
                addSourceDiagnostic(
                    diagnostics, legacyResetConflictCode,
                    "Legacy Field reset cannot be represented by its Register because the "
                    "Field range or reset width is invalid.",
                    source, field.id, DiagnosticSeverity::error);
                migration.hasConflict = true;
            } else {
                for (std::uint64_t bit = 0; bit < width; ++bit) {
                    const auto registerBit = static_cast<std::size_t>(absoluteLsb + bit);
                    const bool value = field.resetValue->testBit(static_cast<std::size_t>(bit));
                    if (migration.assignedBits[registerBit].has_value() &&
                        *migration.assignedBits[registerBit] != value) {
                        addSourceDiagnostic(
                            diagnostics, legacyResetConflictCode,
                            "Legacy Field resets assign conflicting values to Register bit " +
                                std::to_string(registerBit) +
                                ". Add an explicit Register reset before migrating this project.",
                            source, field.id, DiagnosticSeverity::error);
                        migration.hasConflict = true;
                        continue;
                    }
                    migration.assignedBits[registerBit] = value;
                    if (value) {
                        migration.value = *migration.value.replacingSlice(
                            registerBit, 1, UnsignedValue(1));
                    }
                }
            }
        }
        collectLegacyFieldResets(field.members, registerWidth, diagnostics, migration,
                                 absoluteLsb);
    }
}

void reportOverriddenLegacyFieldResets(const std::vector<Field>& fields,
                                       const UnsignedValue& registerReset,
                                       std::uint64_t registerWidth,
                                       std::vector<Diagnostic>& diagnostics,
                                       std::uint64_t parentLsb = 0)
{
    for (const auto& field : fields) {
        const std::uint64_t width = field.width();
        const std::uint64_t absoluteLsb = parentLsb + field.lsb;
        const bool rangeValid = width > 0 && absoluteLsb >= parentLsb &&
            absoluteLsb <= registerWidth && width <= registerWidth - absoluteLsb;
        if (field.resetValue &&
            (!rangeValid || !field.resetValue->fitsInBits(static_cast<std::size_t>(width)) ||
             *field.resetValue != registerReset.slice(static_cast<std::size_t>(absoluteLsb),
                                                      static_cast<std::size_t>(width)))) {
            const auto source = field.propertySources.contains("reset")
                ? field.propertySources.at("reset")
                : field.source;
            addSourceDiagnostic(
                diagnostics, legacyResetConflictCode,
                "Legacy Field reset differs from the authoritative Register reset and was "
                "replaced by the corresponding Register reset bits.",
                source, field.id, DiagnosticSeverity::warning);
        }
        reportOverriddenLegacyFieldResets(field.members, registerReset, registerWidth,
                                          diagnostics, absoluteLsb);
    }
}

[[nodiscard]] Register parseRegister(const YAML::Node& node, const std::filesystem::path& filePath,
                                     const std::string& path, std::vector<Diagnostic>& diagnostics)
{
    Register result;
    setObjectSource(result, filePath, node, path);
    if (!node.IsMap()) {
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be a mapping.",
                      filePath, node, path);
        return result;
    }

    const ModelMapping properties(node, filePath, path, diagnostics);
    result.id = scalar(properties, "id", true, filePath, path, diagnostics).value_or("");
    result.name = scalar(properties, "name", true, filePath, path, diagnostics).value_or("");
    result.offset = uint64Value(properties, "offset", true, filePath, path, diagnostics).value_or(0);
    result.displayOrder = uint64Value(properties, "display_order", false, filePath, path, diagnostics);
    result.addressFixed =
        boolValue(properties, "fixed", false, filePath, path, diagnostics).value_or(false);
    result.width = uint32Value(properties, "width", true, filePath, path, diagnostics).value_or(32);
    const bool hasExplicitType = static_cast<bool>(properties["type"]);
    result.type = enumValue<FieldType>(properties, "type", FieldType::unsignedInteger, parseFieldType,
                                       filePath, path, diagnostics);
    result.minimumValue = scalar(properties, "minimum", false, filePath, path, diagnostics);
    result.maximumValue = scalar(properties, "maximum", false, filePath, path, diagnostics);
    result.initialValue = unsignedValue(properties, "initial", false, filePath, path, diagnostics);
    result.resetValue = unsignedValue(properties, "reset", false, filePath, path, diagnostics);
    result.access = enumValue<AccessMode>(properties, "access", AccessMode::readWrite, parseAccessMode,
                                          filePath, path, diagnostics);
    result.reserved =
        boolValue(properties, "reserved", false, filePath, path, diagnostics)
            .value_or(result.type == FieldType::reserved);
    result.description =
        scalar(properties, "description", false, filePath, path, diagnostics).value_or("");

    const std::string tagsPath = childPath(path, "tags");
    const YAML::Node tags = sequence(properties, "tags", false, filePath, path, diagnostics);
    result.tags.reserve(tags.size());
    for (std::size_t index = 0; index < tags.size(); ++index) {
        if (!tags[index].IsScalar()) {
            addDiagnostic(diagnostics, invalidValueCode,
                          "Value '" + indexedPath(tagsPath, index) + "' must be a scalar.",
                          filePath, tags[index], indexedPath(tagsPath, index), result.id);
            continue;
        }
        result.tags.push_back(tags[index].Scalar());
    }

    const YAML::Node array = properties["array"];
    const std::string arrayPath = childPath(path, "array");
    if (array) {
        if (!array.IsMap()) {
            addDiagnostic(diagnostics, invalidValueCode,
                          "Value '" + arrayPath + "' must be a mapping.", filePath, array,
                          arrayPath);
        } else {
            const ModelMapping arrayProperties(array, filePath, arrayPath, diagnostics);
            (void)uint32Value(arrayProperties, "count", false, filePath, arrayPath, diagnostics);
            (void)uint64Value(arrayProperties, "stride", false, filePath, arrayPath, diagnostics);
        }
    }
    result.array.count = 1;
    result.array.stride = 4;

    setPropertySource(result, "name", filePath, properties, "name", childPath(path, "name"));
    setPropertySource(result, "offset", filePath, properties, "offset", childPath(path, "offset"));
    setPropertySource(result, "fixed", filePath, properties, "fixed", childPath(path, "fixed"));
    setPropertySource(result, "width", filePath, properties, "width", childPath(path, "width"));
    setPropertySource(result, "type", filePath, properties, "type", childPath(path, "type"));
    setPropertySource(result, "minimum", filePath, properties, "minimum", childPath(path, "minimum"));
    setPropertySource(result, "maximum", filePath, properties, "maximum", childPath(path, "maximum"));
    setPropertySource(result, "initial", filePath, properties, "initial", childPath(path, "initial"));
    setPropertySource(result, "reset", filePath, properties, "reset", childPath(path, "reset"));
    setPropertySource(result, "access", filePath, properties, "access", childPath(path, "access"));
    setPropertySource(result, "reserved", filePath, properties, "reserved", childPath(path, "reserved"));
    setPropertySource(result, "tags", filePath, properties, "tags", tagsPath);

    const std::string valuesPath = childPath(path, "enum_values");
    const YAML::Node values = sequence(properties, "enum_values", false, filePath, path, diagnostics);
    result.enumValues.reserve(values.size());
    for (std::size_t index = 0; index < values.size(); ++index) {
        result.enumValues.push_back(
            parseEnumValue(values[index], filePath, indexedPath(valuesPath, index), diagnostics));
    }

    const std::string fieldsPath = childPath(path, "fields");
    const YAML::Node fields = sequence(properties, "fields", true, filePath, path, diagnostics);
    result.fields.reserve(fields.size());
    for (std::size_t index = 0; index < fields.size(); ++index) {
        result.fields.push_back(
            parseField(fields[index], filePath, indexedPath(fieldsPath, index), diagnostics));
    }
    if (!hasExplicitType) {
        result.type = result.reserved ? FieldType::reserved
                                      : (result.fields.empty() ? FieldType::unsignedInteger
                                                               : FieldType::structure);
    }
    if (result.type == FieldType::structure) {
        if (result.resetValue) {
            reportOverriddenLegacyFieldResets(result.fields, *result.resetValue, result.width,
                                              diagnostics);
        } else {
            LegacyResetMigration migration;
            migration.assignedBits.resize(std::min<std::uint32_t>(result.width, 32));
            collectLegacyFieldResets(result.fields, result.width, diagnostics, migration);
            if (migration.foundReset && !migration.hasConflict) {
                result.resetValue = migration.value;
                result.propertySources["reset"] = *migration.firstSource;
                addSourceDiagnostic(
                    diagnostics, legacyResetMigrationCode,
                    "Register reset was inferred from legacy Field reset values; uncovered "
                    "Register bits were set to zero. Save the project to complete migration.",
                    *migration.firstSource, result.id, DiagnosticSeverity::warning);
            }
        }
        const auto resetSource = result.propertySources.find("reset");
        normalizeFieldResets(result.fields, result.resetValue, result.width,
                             resetSource == result.propertySources.end() ? result.source
                                                                         : resetSource->second);
    }
    return result;
}

[[nodiscard]] RegisterBlock parseBlock(const YAML::Node& node,
                                       const std::filesystem::path& filePath,
                                       const std::string& path,
                                       std::vector<Diagnostic>& diagnostics)
{
    RegisterBlock result;
    setObjectSource(result, filePath, node, path);
    if (!node.IsMap()) {
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be a mapping.",
                      filePath, node, path);
        return result;
    }

    const ModelMapping properties(node, filePath, path, diagnostics);
    result.id = scalar(properties, "id", true, filePath, path, diagnostics).value_or("");
    result.name = scalar(properties, "name", true, filePath, path, diagnostics).value_or("");
    result.baseAddress = uint64Value(properties, "base", true, filePath, path, diagnostics).value_or(0);
    result.size = uint64Value(properties, "size", false, filePath, path, diagnostics);
    result.description =
        scalar(properties, "description", false, filePath, path, diagnostics).value_or("");
    setPropertySource(result, "block_name", filePath, properties, "name", childPath(path, "name"));
    setPropertySource(result, "block_base", filePath, properties, "base", childPath(path, "base"));
    setPropertySource(result, "block_size", filePath, properties, "size", childPath(path, "size"));

    const std::string registersPath = childPath(path, "registers");
    const YAML::Node registers = sequence(properties, "registers", true, filePath, path, diagnostics);
    result.registers.reserve(registers.size());
    for (std::size_t index = 0; index < registers.size(); ++index) {
        result.registers.push_back(parseRegister(registers[index], filePath,
                                                 indexedPath(registersPath, index), diagnostics));
    }
    return result;
}

[[nodiscard]] AddressSpace parseAddressSpace(const YAML::Node& node,
                                             const std::filesystem::path& filePath,
                                             const std::string& path,
                                             std::vector<Diagnostic>& diagnostics)
{
    AddressSpace result;
    setObjectSource(result, filePath, node, path);
    if (!node.IsMap()) {
        addDiagnostic(diagnostics, invalidValueCode, "Value '" + path + "' must be a mapping.",
                      filePath, node, path);
        return result;
    }

    const ModelMapping properties(node, filePath, path, diagnostics);
    result.id = scalar(properties, "id", true, filePath, path, diagnostics).value_or("");
    result.name = scalar(properties, "name", true, filePath, path, diagnostics).value_or("");
    result.baseAddress = uint64Value(properties, "base", true, filePath, path, diagnostics).value_or(0);
    result.addressWidth =
        uint32Value(properties, "address_width", true, filePath, path, diagnostics).value_or(32);
    result.description =
        scalar(properties, "description", false, filePath, path, diagnostics).value_or("");
    setPropertySource(result, "address_space_name", filePath, properties, "name",
                      childPath(path, "name"));
    setPropertySource(result, "address_space_base", filePath, properties, "base",
                      childPath(path, "base"));
    setPropertySource(result, "address_width", filePath, properties, "address_width",
                      childPath(path, "address_width"));

    const std::string blocksPath = childPath(path, "blocks");
    const YAML::Node blocks = sequence(properties, "blocks", true, filePath, path, diagnostics);
    result.blocks.reserve(blocks.size());
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        result.blocks.push_back(
            parseBlock(blocks[index], filePath, indexedPath(blocksPath, index), diagnostics));
    }
    return result;
}

void emitDescription(YAML::Emitter& output, const std::string& description)
{
    if (!description.empty()) {
        output << YAML::Key << "description" << YAML::Value << description;
    }
}

[[nodiscard]] std::string hex(std::uint64_t value) { return UnsignedValue(value).toHexString(); }

void emitEnumValue(YAML::Emitter& output, const EnumValue& value)
{
    output << YAML::BeginMap << YAML::Key << "id" << YAML::Value << value.id << YAML::Key << "name"
           << YAML::Value << value.name << YAML::Key << "value" << YAML::Value
           << value.value.toHexString();
    emitDescription(output, value.description);
    output << YAML::EndMap;
}

void emitField(YAML::Emitter& output, const Field& field)
{
    output << YAML::BeginMap << YAML::Key << "id" << YAML::Value << field.id << YAML::Key << "name"
           << YAML::Value << field.name << YAML::Key << "msb" << YAML::Value << field.msb
           << YAML::Key << "lsb" << YAML::Value << field.lsb << YAML::Key << "type" << YAML::Value
           << std::string(toString(field.type)) << YAML::Key << "sw_access" << YAML::Value
           << std::string(toString(field.softwareAccess)) << YAML::Key << "hw_access" << YAML::Value
           << std::string(toString(field.hardwareAccess));
    output << YAML::Key << "read_side_effect" << YAML::Value
           << std::string(toString(field.readSideEffect)) << YAML::Key << "write_side_effect"
           << YAML::Value << std::string(toString(field.writeSideEffect));
    if (field.minimumValue) {
        output << YAML::Key << "minimum" << YAML::Value << *field.minimumValue;
    }
    if (field.maximumValue) {
        output << YAML::Key << "maximum" << YAML::Value << *field.maximumValue;
    }
    emitDescription(output, field.description);
    output << YAML::Key << "enum_values" << YAML::Value << YAML::BeginSeq;
    for (const auto& value : field.enumValues) {
        emitEnumValue(output, value);
    }
    output << YAML::EndSeq;
    if (!field.members.empty() || field.type == FieldType::structure) {
        output << YAML::Key << "members" << YAML::Value << YAML::BeginSeq;
        for (const auto& member : field.members) {
            emitField(output, member);
        }
        output << YAML::EndSeq;
    }
    output << YAML::EndMap;
}

void emitRegister(YAML::Emitter& output, const Register& reg)
{
    output << YAML::BeginMap << YAML::Key << "id" << YAML::Value << reg.id << YAML::Key << "name"
           << YAML::Value << reg.name << YAML::Key << "offset" << YAML::Value << hex(reg.offset)
           << YAML::Key << "width" << YAML::Value << reg.width;
    if (reg.displayOrder) {
        output << YAML::Key << "display_order" << YAML::Value << *reg.displayOrder;
    }
    if (reg.addressFixed) {
        output << YAML::Key << "fixed" << YAML::Value << true;
    }
    output << YAML::Key << "type" << YAML::Value << std::string(toString(reg.type));
    if (reg.minimumValue) {
        output << YAML::Key << "minimum" << YAML::Value << *reg.minimumValue;
    }
    if (reg.maximumValue) {
        output << YAML::Key << "maximum" << YAML::Value << *reg.maximumValue;
    }
    if (reg.initialValue) {
        output << YAML::Key << "initial" << YAML::Value << reg.initialValue->toHexString();
    }
    if (reg.resetValue) {
        output << YAML::Key << "reset" << YAML::Value << reg.resetValue->toHexString();
    }
    output << YAML::Key << "access" << YAML::Value << std::string(toString(reg.access));
    if (reg.reserved) {
        output << YAML::Key << "reserved" << YAML::Value << true;
    }
    if (!reg.tags.empty()) {
        output << YAML::Key << "tags" << YAML::Value << YAML::BeginSeq;
        for (const auto& tag : reg.tags) {
            output << tag;
        }
        output << YAML::EndSeq;
    }
    emitDescription(output, reg.description);
    output << YAML::Key << "enum_values" << YAML::Value << YAML::BeginSeq;
    for (const auto& value : reg.enumValues) {
        emitEnumValue(output, value);
    }
    output << YAML::EndSeq << YAML::Key << "fields" << YAML::Value << YAML::BeginSeq;
    for (const auto& field : reg.fields) {
        emitField(output, field);
    }
    output << YAML::EndSeq << YAML::EndMap;
}

void emitBlock(YAML::Emitter& output, const RegisterBlock& block)
{
    output << YAML::BeginMap << YAML::Key << "id" << YAML::Value << block.id << YAML::Key << "name"
           << YAML::Value << block.name << YAML::Key << "base" << YAML::Value
           << hex(block.baseAddress);
    if (block.size) {
        output << YAML::Key << "size" << YAML::Value << hex(*block.size);
    }
    emitDescription(output, block.description);
    output << YAML::Key << "registers" << YAML::Value << YAML::BeginSeq;
    for (const auto& reg : block.registers) {
        emitRegister(output, reg);
    }
    output << YAML::EndSeq << YAML::EndMap;
}

void emitAddressSpace(YAML::Emitter& output, const AddressSpace& addressSpace)
{
    output << YAML::BeginMap << YAML::Key << "id" << YAML::Value << addressSpace.id << YAML::Key
           << "name" << YAML::Value << addressSpace.name << YAML::Key << "base" << YAML::Value
           << hex(addressSpace.baseAddress) << YAML::Key << "address_width" << YAML::Value
           << addressSpace.addressWidth;
    emitDescription(output, addressSpace.description);
    output << YAML::Key << "blocks" << YAML::Value << YAML::BeginSeq;
    for (const auto& block : addressSpace.blocks) {
        emitBlock(output, block);
    }
    output << YAML::EndSeq << YAML::EndMap;
}

[[nodiscard]] QString fromPath(const std::filesystem::path& path)
{
    return QString::fromStdWString(path.wstring());
}

} // namespace

bool WorkspaceFileLoadResult::hasErrors() const noexcept
{
    return std::ranges::any_of(diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.severity == DiagnosticSeverity::error;
    });
}

bool ProjectTextSerializationResult::hasErrors() const noexcept
{
    return std::ranges::any_of(diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.severity == DiagnosticSeverity::error;
    });
}

YAML::Node detail::parseProjectDocument(
    const std::string& text, const std::filesystem::path& path, std::vector<Diagnostic>& diagnostics)
{
    const auto documents = YAML::LoadAll(text);
    if (documents.size() > 1) {
        throw YAML::ParserException(documents[1].Mark(),
            "Expected a single YAML project document; additional documents cannot be saved.");
    }
    if (documents.empty() || !documents.front().IsMap())
        return documents.empty() ? YAML::Node{} : documents.front();

    const auto& root = documents.front();
    const ModelMapping top(root, path, {}, diagnostics);
    const auto& generation = top["generation"];
    if (!generation.IsMap()) return root;
    const ModelMapping config(generation, path, "generation", diagnostics);
    const auto& targets = config["targets"];
    if (!targets.IsSequence()) return root;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto target = targets[i];
        if (!target.IsMap()) continue;
        const auto key = indexedPath("generation.targets", i);
        const ModelMapping entry(target, path, key, diagnostics);
        const auto& options = entry["options"];
        if (options.IsMap()) {
            const ModelMapping checked(options, path, childPath(key, "options"), diagnostics);
        }
    }
    return root;
}

WorkspaceFileLoadResult loadWorkspaceFromProjectText(
    std::string_view text,
    const std::filesystem::path& sourcePath)
{
    WorkspaceFileLoadResult result;
    YAML::Node root;
    try {
        root = detail::parseProjectDocument(std::string(text), sourcePath, result.diagnostics);
        if (result.hasErrors()) return result;
    } catch (const YAML::Exception& error) {
        addDiagnostic(result.diagnostics, invalidYamlCode,
                      "Cannot parse project model: " + std::string(error.what()), sourcePath, {},
                      "workspace");
        return result;
    }
    return detail::decodeProjectWorkspace(root, sourcePath);
}

WorkspaceFileLoadResult detail::decodeProjectWorkspace(
    const YAML::Node& root, const std::filesystem::path& sourcePath)
{
    WorkspaceFileLoadResult result;
    if (!root.IsMap()) {
        addDiagnostic(result.diagnostics, invalidYamlCode, "Project root must be a mapping.",
                      sourcePath, root);
        return result;
    }

    const ModelMapping rootProperties(root, sourcePath, {}, result.diagnostics);
    const YAML::Node workspaceNode = rootProperties["workspace"];
    if (!workspaceNode || !workspaceNode.IsMap()) {
        addDiagnostic(result.diagnostics, missingValueCode,
                      "Required mapping 'workspace' is missing.", sourcePath,
                      workspaceNode ? workspaceNode : root, "workspace");
        return result;
    }

    Workspace workspace;
    workspace.manifestPath = sourcePath;
    const ModelMapping properties(workspaceNode, sourcePath, "workspace", result.diagnostics);
    workspace.id = scalar(properties, "id", true, sourcePath, "workspace", result.diagnostics)
                       .value_or("");
    workspace.name =
        scalar(properties, "name", true, sourcePath, "workspace", result.diagnostics)
            .value_or("");
    const std::string spacesPath = "workspace.address_spaces";
    const YAML::Node spaces = sequence(properties, "address_spaces", true, sourcePath,
                                       "workspace", result.diagnostics);
    workspace.addressSpaces.reserve(spaces.size());
    for (std::size_t index = 0; index < spaces.size(); ++index) {
        workspace.addressSpaces.push_back(parseAddressSpace(
            spaces[index], sourcePath, indexedPath(spacesPath, index), result.diagnostics));
    }

    if (!result.hasErrors()) {
        result.workspace = std::move(workspace);
    }
    return result;
}

WorkspaceFileLoadResult loadWorkspaceFromProjectFile(const std::filesystem::path& path)
{
    WorkspaceFileLoadResult result;
    const std::filesystem::path absolutePath = std::filesystem::absolute(path).lexically_normal();
    const auto input = readFileSnapshot(absolutePath);
    if (input.error) {
        addDiagnostic(
            result.diagnostics,
            invalidYamlCode,
            "Cannot read project model: " + describeFileIoError(*input.error),
            absolutePath,
            {},
            "workspace");
        result.diagnostics.back().fileError = input.error;
        return result;
    }
    return loadWorkspaceFromProjectText(input.bytes, absolutePath);
}

ProjectTextSerializationResult serializeProjectText(
    const ProjectManifest& manifest,
    const Workspace& workspace)
{
    YAML::Emitter output;
    output.SetIndent(2);
    output << YAML::BeginMap << YAML::Key << "schema_version" << YAML::Value
           << ProjectManifest::currentSchemaVersion << YAML::Key << "workspace" << YAML::Value
           << YAML::BeginMap << YAML::Key << "id" << YAML::Value << workspace.id << YAML::Key
           << "name" << YAML::Value << workspace.name << YAML::Key << "address_spaces"
           << YAML::Value << YAML::BeginSeq;
    for (const auto& addressSpace : workspace.addressSpaces) {
        emitAddressSpace(output, addressSpace);
    }
    output << YAML::EndSeq << YAML::EndMap
           << YAML::Key << "generation" << YAML::Value << YAML::BeginMap << YAML::Key
           << "output_directory" << YAML::Value
           << detail::genericPathUtf8(manifest.outputDirectory.declared) << YAML::Key << "targets"
           << YAML::Value << YAML::BeginSeq;
    for (const auto& target : manifest.targets) {
        output << YAML::BeginMap << YAML::Key << "kind" << YAML::Value
               << std::string(toString(target.kind)) << YAML::Key << "path" << YAML::Value
               << detail::genericPathUtf8(target.path.declared);
        if (!target.options.empty()) {
            output << YAML::Key << "options" << YAML::Value << YAML::BeginMap;
            for (const auto& [name, value] : target.options) {
                output << YAML::Key << name << YAML::Value << value;
            }
            output << YAML::EndMap;
        }
        output << YAML::EndMap;
    }
    output << YAML::EndSeq << YAML::EndMap << YAML::EndMap;

    ProjectTextSerializationResult result;
    if (!output.good()) {
        Diagnostic diagnostic;
        diagnostic.code = writeFailureCode;
        diagnostic.message = "Cannot serialize project file: " + output.GetLastError();
        diagnostic.source.workbook = manifest.manifestPath;
        result.diagnostics.push_back(std::move(diagnostic));
        return result;
    }
    result.text = std::string(output.c_str()) + '\n';
    return result;
}

std::vector<Diagnostic> saveProjectFile(
    const ProjectManifest& manifest, const Workspace& workspace, std::string_view expectedSha256)
{
    const QString filePath = fromPath(manifest.manifestPath);
    const detail::AtomicFileWriter writer(filePath,
        QByteArray(expectedSha256.data(), static_cast<qsizetype>(expectedSha256.size())));
    ProjectTextSerializationResult serialized = serializeProjectText(manifest, workspace);
    if (!serialized.text) {
        return std::move(serialized.diagnostics);
    }

    const QFileInfo fileInfo(filePath);
#ifdef Q_OS_WIN
    if (auto error = detail::createWindowsDirectory(fileInfo.absolutePath().toStdWString())) {
        error->targetPath = manifest.manifestPath;
        Diagnostic diagnostic;
        diagnostic.code = writeFailureCode;
        diagnostic.message = "Cannot create the project file directory: " + describeFileIoError(*error);
        diagnostic.source.workbook = manifest.manifestPath;
        diagnostic.fileError = std::move(error);
        serialized.diagnostics.push_back(std::move(diagnostic));
        return serialized.diagnostics;
    }
#else
    if (!QDir().mkpath(fileInfo.absolutePath())) {
        Diagnostic diagnostic;
        diagnostic.code = writeFailureCode;
        diagnostic.message = "Cannot create the project file directory.";
        diagnostic.source.workbook = manifest.manifestPath;
        serialized.diagnostics.push_back(std::move(diagnostic));
        return serialized.diagnostics;
    }
#endif

    const std::string& text = *serialized.text;
    const QByteArray bytes(text.data(), static_cast<qsizetype>(text.size()));
    const auto written = writer.write(bytes, QIODevice::WriteOnly | QIODevice::Text);
    if (!written.committed) {
        Diagnostic diagnostic;
        diagnostic.code = writeFailureCode;
        diagnostic.message =
            "Cannot atomically save the project file: " + written.errorText.toStdString();
        diagnostic.fileError = written.fileError;
        diagnostic.source.workbook = manifest.manifestPath;
        serialized.diagnostics.push_back(std::move(diagnostic));
    }
    return serialized.diagnostics;
}

} // namespace regmap
