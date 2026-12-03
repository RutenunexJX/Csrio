#pragma once

#include "regmap/core/model.hpp"
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <vector>

namespace regmap::ui {
struct ObjectInspection {
    QString id;
    QString kind;
    QString path;
    QString blockId;
    QJsonObject properties;
    QString fieldReset;
    QString uncoveredRegisterReset;
};
using WorkspaceInspection = QMap<QString, ObjectInspection>;
struct PropertyDifference {
    QString objectId;
    QString path;
    QString property;
    QString before;
    QString after;
};
struct HandbookChange {
    QString objectId, pageId, blockId, registerId, fieldId, path;
    QStringList differences;
};
WorkspaceInspection inspectWorkspace(const Workspace& workspace);
std::vector<HandbookChange> inspectHandbookChanges(
    const WorkspaceInspection& before, const WorkspaceInspection& after);
std::vector<PropertyDifference> inspectDifferences(
    const Workspace& before, const Workspace& after, const QString& objectId = {});
}
