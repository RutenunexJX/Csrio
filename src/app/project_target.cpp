#include "project_target.hpp"
#include "regmap/core/project.hpp"
#include "regmap/core/validation.hpp"
#include "regmap/core/workspace_store.hpp"

#include <QFileInfo>
#include <QJsonArray>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <optional>

namespace regmap::workbench {
namespace {
struct ObjectSummary {
    QString id;
    QString name;
    QString kind;
    QString parentId;
};

QString fromUtf8(const std::string& value)
{
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

} // namespace

ProjectTarget parseProjectResourceUri(const QString& value, QString* error)
{
    if (error) error->clear();
    ProjectTarget target;
    target.uri = value;
    const QUrl uri(value, QUrl::StrictMode);
    const bool project = uri.host() == QStringLiteral("project");
    const bool reg = uri.host() == QStringLiteral("register");
    if (!uri.isValid() || uri.scheme() != QStringLiteral("regmap") || (error && !project && !reg)) {
        if (error) *error = QStringLiteral("Expected a regmap://project or regmap://register URI.");
        return target;
    }
    const QUrlQuery query(uri);
    target.projectPath = query.queryItemValue(QStringLiteral("file"), QUrl::FullyDecoded);
    if (reg) {
        target.registerId = uri.path(QUrl::FullyDecoded);
        while (target.registerId.startsWith('/')) target.registerId.remove(0, 1);
        target.fieldId = query.queryItemValue(QStringLiteral("field"), QUrl::FullyDecoded);
        target.objectId = target.fieldId.isEmpty() ? target.registerId : target.fieldId;
    } else if (project) {
        target.objectId = query.queryItemValue(QStringLiteral("object"), QUrl::FullyDecoded);
    }
    if (error) {
        const QString selector = project ? QStringLiteral("object") : QStringLiteral("field");
        if (uri.hasFragment() || !uri.userInfo().isEmpty() || uri.port() != -1 ||
            (project && !uri.path().isEmpty() && uri.path() != "/") ||
            (reg && target.registerId.isEmpty()) || target.projectPath.trimmed().isEmpty() ||
            query.allQueryItemValues("file").size() != 1 ||
            query.allQueryItemValues(selector).size() > 1 ||
            (query.hasQueryItem(selector) && query.queryItemValue(selector).isEmpty())) {
            *error = QStringLiteral("The regmap URI has a missing or ambiguous file or object identity.");
        }
        for (const auto& item : query.queryItems()) {
            if (item.first != "file" && item.first != selector)
                *error = QStringLiteral("Unexpected regmap URI parameter '%1'.").arg(item.first);
        }
    }
    return target;
}

ProjectTarget projectTarget(const QJsonObject& params)
{
    const QString resource = params.value(QStringLiteral("resourceUri")).toString();
    auto target = parseProjectResourceUri(resource.isEmpty() ? params.value(QStringLiteral("uri")).toString() : resource);
    const QJsonObject arguments =
        params.value(QStringLiteral("arguments")).toObject();
    if (!arguments.value(QStringLiteral("projectPath")).toString().isEmpty())
        target.projectPath =
            arguments.value(QStringLiteral("projectPath")).toString();
    if (!arguments.value(QStringLiteral("objectId")).toString().isEmpty())
        target.objectId =
            arguments.value(QStringLiteral("objectId")).toString();
    if (!arguments.value(QStringLiteral("registerId")).toString().isEmpty())
        target.registerId =
            arguments.value(QStringLiteral("registerId")).toString();
    if (!arguments.value(QStringLiteral("fieldId")).toString().isEmpty())
        target.fieldId =
            arguments.value(QStringLiteral("fieldId")).toString();
    if (!target.fieldId.isEmpty()) {
        target.objectId = target.fieldId;
    } else if (!target.registerId.isEmpty()) {
        target.objectId = target.registerId;
    }
    if (!target.projectPath.isEmpty())
        target.projectPath = QFileInfo(target.projectPath).absoluteFilePath();
    return target;
}

namespace {
std::optional<ObjectSummary> findFieldObject(
    const std::vector<Field>& fields,
    const QString& objectId,
    const QString& parentId)
{
    for (const Field& field : fields) {
        const QString id = fromUtf8(field.id);
        if (id == objectId)
            return ObjectSummary{id, fromUtf8(field.name),
                                 QStringLiteral("field"), parentId};
        for (const EnumValue& value : field.enumValues) {
            if (fromUtf8(value.id) == objectId) {
                return ObjectSummary{fromUtf8(value.id), fromUtf8(value.name),
                                     QStringLiteral("enum-value"), id};
            }
        }
        if (const auto member = findFieldObject(field.members, objectId, id))
            return member;
    }
    return std::nullopt;
}

std::optional<ObjectSummary> findObject(const Workspace& workspace,
                                        const QString& requestedId)
{
    const QString objectId = requestedId.isEmpty()
        ? fromUtf8(workspace.id) : requestedId;
    if (fromUtf8(workspace.id) == objectId) {
        return ObjectSummary{fromUtf8(workspace.id), fromUtf8(workspace.name),
                             QStringLiteral("workspace"), {}};
    }
    for (const AddressSpace& space : workspace.addressSpaces) {
        const QString spaceId = fromUtf8(space.id);
        if (spaceId == objectId) {
            return ObjectSummary{spaceId, fromUtf8(space.name),
                                 QStringLiteral("address-space"),
                                 fromUtf8(workspace.id)};
        }
        for (const RegisterBlock& block : space.blocks) {
            const QString blockId = fromUtf8(block.id);
            if (blockId == objectId) {
                return ObjectSummary{blockId, fromUtf8(block.name),
                                     QStringLiteral("register-block"), spaceId};
            }
            for (const Register& reg : block.registers) {
                const QString registerId = fromUtf8(reg.id);
                if (registerId == objectId) {
                    return ObjectSummary{registerId, fromUtf8(reg.name),
                                         QStringLiteral("register"), blockId};
                }
                for (const EnumValue& value : reg.enumValues) {
                    if (fromUtf8(value.id) == objectId) {
                        return ObjectSummary{fromUtf8(value.id),
                                             fromUtf8(value.name),
                                             QStringLiteral("enum-value"),
                                             registerId};
                    }
                }
                if (const auto field =
                        findFieldObject(reg.fields, objectId, registerId)) {
                    return field;
                }
            }
        }
    }
    return std::nullopt;
}

QJsonObject diagnosticJson(const Diagnostic& diagnostic)
{
    QString severity = QStringLiteral("error");
    if (diagnostic.severity == DiagnosticSeverity::warning)
        severity = QStringLiteral("warning");
    else if (diagnostic.severity == DiagnosticSeverity::information)
        severity = QStringLiteral("information");
    return {{QStringLiteral("code"), fromUtf8(diagnostic.code)},
            {QStringLiteral("severity"), severity},
            {QStringLiteral("message"), fromUtf8(diagnostic.message)},
            {QStringLiteral("objectId"), fromUtf8(diagnostic.objectId)}};
}

std::optional<ObjectSummary> resolveObject(const ProjectTarget& target, const Workspace& workspace, QString* reason)
{
    if (!target.registerId.isEmpty()) {
        const Register* reg = regmap::findRegister(workspace, target.registerId.toStdString());
        if (!reg) {
            if (reason) *reason = QStringLiteral("Register stable ID '%1' was not found.").arg(target.registerId);
            return std::nullopt;
        }
        if (!target.fieldId.isEmpty()) {
            const auto field = findFieldObject(reg->fields, target.fieldId, target.registerId);
            if (field && field->kind == QStringLiteral("field")) return field;
            if (reason) *reason = QStringLiteral("Field stable ID '%1' was not found under register '%2'.")
                .arg(target.fieldId, target.registerId);
            return std::nullopt;
        }
    }
    const auto object = findObject(workspace, target.objectId);
    if (!object && reason) *reason = QStringLiteral("Stable ID '%1' was not found in the register map.").arg(target.objectId);
    return object;
}
} // namespace

QString projectTargetError(const ProjectTarget& target, const Workspace& workspace)
{
    QString error;
    resolveObject(target, workspace, &error);
    return error;
}

QJsonObject resolvedProject(const ProjectTarget& target,
                            const Workspace* currentWorkspace,
                            QString* failureReason)
{
    const ProjectOpenResult opened = currentWorkspace == nullptr
        ? openProject(std::filesystem::path(target.projectPath.toStdWString()))
        : ProjectOpenResult{};
    if (currentWorkspace == nullptr && !opened.workspace.has_value()) {
        if (failureReason) {
            *failureReason = opened.diagnostics.empty()
                ? QStringLiteral("The register-map project could not be opened")
                : fromUtf8(opened.diagnostics.front().message);
        }
        return {};
    }

    const Workspace& workspace = currentWorkspace == nullptr
        ? *opened.workspace
        : *currentWorkspace;
    const std::vector<Diagnostic> currentDiagnostics =
        currentWorkspace == nullptr
        ? std::vector<Diagnostic>{}
        : validateWorkspace(workspace);
    const std::vector<Diagnostic>& modelDiagnostics =
        currentWorkspace == nullptr
        ? opened.diagnostics
        : currentDiagnostics;
    const auto object = resolveObject(target, workspace, failureReason);
    if (!object) return {};

    int blockCount = 0;
    int registerCount = 0;
    int fieldCount = 0;
    for (const AddressSpace& space : workspace.addressSpaces) {
        blockCount += static_cast<int>(space.blocks.size());
        for (const RegisterBlock& block : space.blocks) {
            registerCount += static_cast<int>(block.registers.size());
            for (const Register& reg : block.registers)
                fieldCount += static_cast<int>(reg.fields.size());
        }
    }

    QJsonArray diagnostics;
    for (const Diagnostic& diagnostic : modelDiagnostics)
        diagnostics.append(diagnosticJson(diagnostic));
    const QJsonObject objectJson{
        {QStringLiteral("id"), object->id},
        {QStringLiteral("name"), object->name},
        {QStringLiteral("kind"), object->kind},
        {QStringLiteral("parentId"), object->parentId},
    };
    return {
        {QStringLiteral("appId"), QStringLiteral("regmap")},
        {QStringLiteral("uri"), target.uri},
        {QStringLiteral("kind"), QStringLiteral("regmap-project")},
        {QStringLiteral("filePath"), target.projectPath},
        {QStringLiteral("title"), fromUtf8(workspace.name)},
        {QStringLiteral("workspaceId"), fromUtf8(workspace.id)},
        {QStringLiteral("registerId"), target.registerId},
        {QStringLiteral("fieldId"), target.fieldId},
        {QStringLiteral("valid"),
         std::ranges::none_of(
             modelDiagnostics,
             [](const Diagnostic& diagnostic) {
                 return diagnostic.severity == DiagnosticSeverity::error;
             })},
        {QStringLiteral("object"), objectJson},
        {QStringLiteral("addressSpaceCount"),
         static_cast<int>(workspace.addressSpaces.size())},
        {QStringLiteral("blockCount"), blockCount},
        {QStringLiteral("registerCount"), registerCount},
        {QStringLiteral("fieldCount"), fieldCount},
        {QStringLiteral("diagnostics"), diagnostics},
    };
}

} // namespace regmap::workbench
