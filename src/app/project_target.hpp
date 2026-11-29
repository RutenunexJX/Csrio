#pragma once

#include "regmap/core/model.hpp"
#include <QJsonObject>

namespace regmap::workbench {

struct ProjectTarget {
    QString uri;
    QString projectPath;
    QString objectId;
    QString registerId;
    QString fieldId;

    [[nodiscard]] bool isValid() const
    {
        return !projectPath.trimmed().isEmpty();
    }
};

ProjectTarget projectTarget(const QJsonObject& params);
// An exact node locator also rejects ambiguous or malformed URI components.
ProjectTarget parseProjectResourceUri(const QString& uri, QString* error = nullptr);
QString projectTargetError(const ProjectTarget& target, const Workspace& workspace);
QJsonObject resolvedProject(const ProjectTarget& target, const Workspace* currentWorkspace,
                            QString* failureReason = nullptr);

} // namespace regmap::workbench
