#include "regmap/core/references.hpp"
#include "regmap/core/consistency.hpp"

#include <QString>
#include <algorithm>
#include <set>

namespace regmap {
namespace {
bool identifierCharacter(QChar character)
{
    const auto value = character.unicode();
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
        (value >= '0' && value <= '9') || value == '_';
}

bool bounded(QStringView text, qsizetype start, qsizetype length)
{
    return (start == 0 || !identifierCharacter(text.at(start - 1)) || !identifierCharacter(text.at(start))) &&
        (start + length == text.size() || !identifierCharacter(text.at(start + length)) || !identifierCharacter(text.at(start + length - 1)));
}

bool hasQualifierBefore(QStringView text, qsizetype position)
{
    if (position > 0 && text.at(position - 1) == '.') return true;
    // Readable paths may use " / ". A period followed by whitespace ends a sentence.
    while (position > 0 && text.at(position - 1).isSpace()) --position;
    return position > 0 && text.at(position - 1) == '/';
}

// Walk a single real ancestry chain. A moved object may have two valid chains,
// and a renamed parent may still use its old spelling in partially updated text.
bool matchesQualifiedPath(const InspectedModel& path, const InspectedModel& other,
                          const ObjectId& candidate, QStringView text, qsizetype position, qsizetype length)
{
    if (!path.contains(candidate)) return false;
    auto parent = inspectedProperty(path.at(candidate), "parent");
    std::set<qsizetype> positions{position};
    while (!positions.empty() && !parent.empty() && path.contains(parent)) {
        const auto& ancestor = path.at(parent);
        const auto name = QString::fromStdString(inspectedProperty(ancestor, "name"));
        const auto alternate = other.contains(parent)
            ? QString::fromStdString(inspectedProperty(other.at(parent), "name")) : name;
        std::set<qsizetype> next;
        for (const auto end : positions) {
            for (const auto separator : {QStringView(u"."), QStringView(u"/"), QStringView(u" / ")}) {
                const auto split = end - separator.size();
                if (split < 0 || text.sliced(split, separator.size()) != separator) continue;
                const auto matches = [&](QStringView spelling) {
                    const auto start = split - spelling.size();
                    if (spelling.isEmpty() || start < 0 || text.sliced(start, spelling.size()) != spelling) return false;
                    if (!hasQualifierBefore(text, start)) return bounded(text, start, position + length - start);
                    next.insert(start);
                    return false;
                };
                if (matches(name) || (alternate != name && matches(alternate))) return true;
            }
        }
        positions = std::move(next);
        parent = inspectedProperty(ancestor, "parent");
    }
    return false;
}

std::vector<ObjectId> resolveName(const InspectedModel& symbols, const InspectedModel& sources,
    const ObjectId& source, const std::vector<ObjectId>& named, const QString& text, qsizetype position, qsizetype length)
{
    if (hasQualifierBefore(text, position)) {
        std::vector<ObjectId> matches;
        for (const auto& candidate : named) {
            if (matchesQualifiedPath(symbols, sources, candidate, text, position, length) ||
                (&symbols != &sources && matchesQualifiedPath(sources, symbols, candidate, text, position, length)))
                matches.push_back(candidate);
        }
        return matches;
    }
    for (auto scope = source; !scope.empty();) {
        std::vector<ObjectId> matches;
        for (const auto& candidate : named)
            if (candidate == scope || inspectedProperty(symbols.at(candidate), "parent") == scope) matches.push_back(candidate);
        if (!matches.empty()) return matches;
        for (const auto& candidate : named) {
            for (auto parent = inspectedProperty(symbols.at(candidate),"parent");
                 !parent.empty() && symbols.contains(parent); parent = inspectedProperty(symbols.at(parent),"parent")) {
                if (parent == scope) { matches.push_back(candidate); break; }
            }
        }
        if (!matches.empty()) return matches;
        const auto found = sources.find(scope);
        scope = found == sources.end() ? std::string{} : inspectedProperty(found->second,"parent");
    }
    return named; // Cross-scope unqualified names remain explicitly ambiguous.
}

std::vector<ReferenceFinding> scan(const InspectedModel& symbols, const InspectedModel& sources,
    const std::vector<ObjectId>& targets)
{
    std::vector<ReferenceFinding> result;
    const std::set<ObjectId> selected(targets.begin(),targets.end());
    struct TargetName { QString text; std::vector<ObjectId> ids; };
    std::map<std::string,TargetName,std::less<>> byName;
    for (const auto& id : selected) {
        const auto target = symbols.find(id);
        if (target != symbols.end()) {
            const auto name = inspectedProperty(target->second,"name");
            byName.try_emplace(name, TargetName{QString::fromStdString(name), {}});
        }
    }
    for (const auto& [id, object] : symbols) {
        auto group = byName.find(inspectedProperty(object,"name"));
        if (group != byName.end()) group->second.ids.push_back(id);
    }
    const auto finding = [&](const ObjectId& target, const ObjectId& source, const char* kind,
                             const char* property, const std::string& snippet, const std::vector<ObjectId>& candidates) {
        ReferenceFinding entry;
        entry.targetId = target; entry.targetPath = inspectedPath(symbols,target);
        entry.targetName = inspectedProperty(symbols.at(target),"name"); entry.change = "inspect";
        entry.objectId = source; entry.path = inspectedPath(sources,source);
        entry.property = property; entry.kind = kind; entry.status = "present"; entry.snippet = snippet;
        entry.candidates = candidates; entry.ambiguous = candidates.size() > 1;
        return entry;
    };
    for (const auto& [id, object] : sources) {
        const auto parent = inspectedProperty(object,"parent");
        if (selected.contains(parent)) result.push_back(finding(parent,id,"structured","parent",parent,{parent}));
        const auto text = QString::fromStdString(inspectedProperty(object,"description"));
        if (text.isEmpty()) continue;
        for (const auto& targetName : byName) {
            const auto& [needle, named] = targetName.second;
            if (needle.isEmpty()) continue;
            qsizetype position = 0;
            while ((position = text.indexOf(needle,position)) >= 0) {
                const auto current = position;
                position += needle.size();
                if (!bounded(text,current,needle.size())) continue;
                const auto candidates = resolveName(symbols,sources,id,named,text,current,needle.size());
                const auto start = std::max<qsizetype>(0,current - 40);
                const auto snippet = text.sliced(start,std::min<qsizetype>(text.size()-start,needle.size()+80)).toStdString();
                for (const auto& target : candidates)
                    if (target != id && selected.contains(target)) result.push_back(finding(target,id,"text","description",snippet,candidates));
            }
        }
    }
    return result;
}
}

std::vector<ReferenceFinding> findReferences(const Workspace& workspace, const std::vector<ObjectId>& targets)
{
    return findReferences(inspectModel(workspace, SourceLocations::omit),targets);
}

std::vector<ReferenceFinding> findReferences(const InspectedModel& model, const std::vector<ObjectId>& targets)
{
    return scan(model,model,targets);
}

std::vector<ReferenceFinding> checkReferenceChanges(const Workspace& before, const Workspace& after)
{
    if (sameOrderedObjectNames(before, after)) return {};
    auto original = inspectModel(before, SourceLocations::omit);
    const auto current = inspectModel(after, SourceLocations::omit);
    std::vector<ObjectId> targets;
    for (const auto& [id, object] : original)
        if (!current.contains(id) || inspectedProperty(object,"name") != inspectedProperty(current.at(id),"name")) targets.push_back(id);
    if (targets.empty()) return {};
    auto previous = scan(original,original,targets);
    for (const auto& [id, object] : current) original.try_emplace(id,object);
    auto remaining = scan(original,current,targets);
    for (auto& entry : remaining) {
        entry.change = current.contains(entry.targetId) ? "rename" : "delete";
        entry.status = entry.kind == "structured" ? "preserved" : "remaining";
    }
    for (auto& entry : previous) {
        const bool stillPresent = std::ranges::any_of(remaining,[&](const ReferenceFinding& item) {
            return item.targetId == entry.targetId && item.objectId == entry.objectId && item.property == entry.property;
        });
        if (stillPresent) continue;
        entry.change = current.contains(entry.targetId) ? "rename" : "delete";
        entry.status = current.contains(entry.objectId) ? "resolved" : "source_removed";
        remaining.push_back(std::move(entry));
    }
    return remaining;
}
} // namespace regmap
