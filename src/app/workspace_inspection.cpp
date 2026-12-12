#include "workspace_inspection.hpp"
#include "regmap/core/model_inspection.hpp"
#include <QHash>
#include <QSet>
#include <algorithm>
#include <optional>

namespace regmap::ui {
namespace {
void inspectFieldResets(WorkspaceInspection& result, const Register& reg,
                        const std::vector<Field>& fields, std::uint64_t parentLsb)
{
    for (const auto& field : fields) {
        const auto lsb = parentLsb + field.lsb;
        if (field.msb < field.lsb || lsb + field.width() > reg.width) continue;
        auto it = result.find(QString::fromStdString(field.id));
        if (it != result.end()) {
            const std::uint64_t resetBits = reg.resetValue->bitWidth();
            const auto width = lsb < resetBits ? std::min(field.width(), resetBits - lsb) : 0;
            it->fieldReset = QString::fromStdString(reg.resetValue->slice(lsb, width).toHexString());
        }
        inspectFieldResets(result, reg, field.members, lsb);
    }
}

QString displayValue(const ObjectInspection& object, const QString& key, const WorkspaceInspection& objects)
{
    if (!object.properties.contains(key)) return QStringLiteral("<absent>");
    const QString value = object.properties.value(key).toString();
    if (key == "parent" && objects.contains(value)) return objects[value].path;
    return value.isEmpty() ? QStringLiteral("<empty>") : value;
}

QStringList propertyKeys(const ObjectInspection& before, const ObjectInspection& after)
{
    auto keys = before.properties.keys();
    keys.append(after.properties.keys());
    keys.removeDuplicates();
    keys.sort();
    return keys;
}

// Inserting or deleting a field renumbers its siblings. The handbook reviews
// actual order changes among fields that remain under the same parent.
QSet<QString> reorderedFieldParents(const WorkspaceInspection& before, const WorkspaceInspection& after)
{
    QHash<QString, std::vector<std::pair<int, int>>> positions;
    for (const auto& field : after) {
        if (field.kind != "field") continue;
        const auto old = before.constFind(field.id);
        const auto parent = field.properties.value("parent").toString();
        if (old == before.cend() || old->kind != "field" || old->properties.value("parent").toString() != parent)
            continue;
        positions[parent].emplace_back(old->properties.value("order").toString().toInt(),
                                       field.properties.value("order").toString().toInt());
    }
    QSet<QString> result;
    for (auto it = positions.begin(); it != positions.end(); ++it) {
        std::ranges::sort(it.value());
        if (!std::ranges::is_sorted(it.value(), {}, &std::pair<int, int>::second)) result.insert(it.key());
    }
    return result;
}
}

WorkspaceInspection inspectWorkspace(const Workspace& workspace)
{
    WorkspaceInspection result;
    for (const auto& [id, object] : inspectModel(workspace, SourceLocations::omit)) {
        ObjectInspection entry;
        entry.id = QString::fromStdString(id);
        entry.kind = QString::fromLatin1(workspaceStateKindToken(object.kind));
        for (const auto& [key, value] : object.properties)
            entry.properties.insert(QString::fromStdString(key), QString::fromStdString(value));
        result.insert(entry.id, entry);
    }
    for (auto entry = result.begin(); entry != result.end(); ++entry) {
        QStringList names;
        QSet<QString> visited;
        QString id = entry->id;
        while (result.contains(id) && !visited.contains(id)) {
            visited.insert(id);
            const auto& parent = result[id];
            names.prepend(parent.properties.value("name").toString());
            if (parent.kind == "block") entry->blockId = id;
            id = parent.properties.value("parent").toString();
        }
        entry->path = names.join(" / ");
    }
    // A field reset is a slice of the persisted register reset. Attribute changed
    // bits to their field rows while retaining register changes in uncovered bits.
    for (const auto& page : workspace.addressSpaces) for (const auto& block : page.blocks) {
        for (const auto& reg : block.registers) {
            if (!reg.resetValue || reg.fields.empty()) continue;
            inspectFieldResets(result, reg, reg.fields, 0);
            auto uncovered = *reg.resetValue;
            for (const auto& field : reg.fields) {
                const std::uint64_t resetBits = uncovered.bitWidth();
                if (field.msb >= reg.width || field.msb < field.lsb || field.lsb >= resetBits) continue;
                const auto width = std::min(field.width(), resetBits - field.lsb);
                if (auto cleared = uncovered.replacingSlice(field.lsb, width, UnsignedValue{}))
                    uncovered = std::move(*cleared);
            }
            const auto owner = result.find(QString::fromStdString(reg.id));
            if (owner != result.end()) owner->uncoveredRegisterReset = QString::fromStdString(uncovered.toHexString());
        }
    }
    return result;
}

std::vector<PropertyDifference> inspectDifferences(
    const Workspace& before, const Workspace& after, const QString& objectId)
{
    const auto oldObjects = inspectWorkspace(before);
    const auto newObjects = inspectWorkspace(after);
    QSet<QString> ids;
    if (!objectId.isEmpty()) ids.insert(objectId);
    else {
        for (auto it = oldObjects.begin(); it != oldObjects.end(); ++it) ids.insert(it.key());
        for (auto it = newObjects.begin(); it != newObjects.end(); ++it) ids.insert(it.key());
    }
    auto orderedIds = ids.values();
    orderedIds.sort();
    std::vector<PropertyDifference> result;
    for (const auto& id : orderedIds) {
        const auto oldObject = oldObjects.value(id);
        const auto newObject = newObjects.value(id);
        const QString path = newObjects.contains(id) ? newObject.path : oldObject.path;
        for (const auto& key : propertyKeys(oldObject, newObject)) {
            if (oldObject.properties.value(key) == newObject.properties.value(key)) continue;
            result.push_back({id, path, key, displayValue(oldObject, key, oldObjects),
                              displayValue(newObject, key, newObjects)});
        }
    }
    return result;
}

std::vector<HandbookChange> inspectHandbookChanges(const WorkspaceInspection& before,
                                                  const WorkspaceInspection& after)
{
    struct LocatedChange { std::vector<int> order; HandbookChange change; };
    std::vector<LocatedChange> located;
    std::optional<QSet<QString>> reordered;
    const auto append = [&](const ObjectInspection& object, bool removed) {
        const auto prior = before.constFind(object.id);
        if (prior != before.cend() && !removed && prior->kind == object.kind &&
            prior->properties == object.properties && prior->fieldReset == object.fieldReset) return;
        const auto& source = removed ? before : after;
        const bool added = prior == before.cend();
        HandbookChange change;
        change.objectId = object.id;
        change.path = object.path;
        if (removed || added) {
            QString summary = QStringLiteral("%1 %2 · %3")
                .arg(removed ? QStringLiteral("Removed") : QStringLiteral("Added"), object.kind,
                     object.properties.value("name").toString());
            if (object.kind == "field") {
                const auto high = object.properties.value("msb").toString();
                const auto low = object.properties.value("lsb").toString();
                summary += QStringLiteral(" [%1]").arg(high == low ? low : high + ":" + low);
            }
            change.differences << summary;
            if (removed || object.kind != "field") {
                if (!object.fieldReset.isEmpty()) change.differences << QStringLiteral("Reset %1").arg(object.fieldReset);
                const auto description = object.properties.value("description").toString();
                if (!description.isEmpty()) change.differences << description;
            }
        } else {
            const auto difference = [&](QString property, const QString& oldValue, const QString& newValue) {
                property.replace('_', ' ');
                property[0] = property[0].toUpper();
                change.differences << QStringLiteral("%1  %2 → %3").arg(property, oldValue, newValue);
            };
            if (prior->kind != object.kind) difference("Object type", prior->kind, object.kind);
            for (const auto& key : propertyKeys(*prior, object)) {
                if (prior->properties.value(key) == object.properties.value(key)) continue;
                if (key == "order" && object.kind == "field" && prior->kind == "field"
                    && prior->properties.value("parent") == object.properties.value("parent")) {
                    if (!reordered) reordered = reorderedFieldParents(before, after);
                    if (!reordered->contains(object.properties.value("parent").toString())) continue;
                }
                if (key == "reset" && !object.uncoveredRegisterReset.isEmpty() &&
                    object.uncoveredRegisterReset == prior->uncoveredRegisterReset) continue;
                difference(key, displayValue(*prior, key, before), displayValue(object, key, after));
            }
            if (prior->fieldReset != object.fieldReset) {
                difference("Reset", prior->fieldReset.isEmpty() ? QStringLiteral("<unset>") : prior->fieldReset,
                           object.fieldReset.isEmpty() ? QStringLiteral("<unset>") : object.fieldReset);
            }
        }
        if (change.differences.isEmpty()) return;
        std::vector<int> order;
        QSet<QString> visited;
        QString anchor;
        for (auto it = source.constFind(object.id); it != source.cend() && !visited.contains(it.key());
             it = source.constFind(it->properties.value("parent").toString())) {
            visited.insert(it.key());
            order.push_back(it->properties.value("order").toString().toInt());
            if (anchor.isEmpty() && after.contains(it.key())) anchor = it.key();
        }
        std::reverse(order.begin(), order.end());
        visited.clear();
        for (auto it = after.constFind(anchor); it != after.cend() && !visited.contains(it.key());
             it = after.constFind(it->properties.value("parent").toString())) {
            visited.insert(it.key());
            if (it->kind == "field" && change.fieldId.isEmpty()) change.fieldId = it.key();
            else if (it->kind == "register") change.registerId = it.key();
            else if (it->kind == "block") change.blockId = it.key();
            else if (it->kind == "address-space") change.pageId = it.key();
        }
        located.push_back({std::move(order), std::move(change)});
    };
    for (const auto& object : after) append(object, false);
    for (const auto& object : before) if (!after.contains(object.id)) append(object, true);
    std::stable_sort(located.begin(), located.end(), [](const auto& a, const auto& b) { return a.order < b.order; });
    std::vector<HandbookChange> changes;
    changes.reserve(located.size());
    for (auto& item : located) changes.push_back(std::move(item.change));
    return changes;
}
}
