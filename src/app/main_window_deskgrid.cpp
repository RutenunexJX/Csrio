#include "main_window.hpp"
#include "project_target.hpp"
#include "regmap/core/project.hpp"

#include <QAction>
#include <QMenu>
#include <QScrollBar>
#include <QTableView>
#include "register_handbook.hpp"
#include <QToolButton>

bool MainWindow::openDeskGridProject(const regmap::workbench::ProjectTarget& target,
                                     QString& code, QString& reason, const QString& recoveryOwner)
{
    code = QStringLiteral("invalid_project");
    auto snapshot = regmap::loadProjectSnapshot(std::filesystem::path(target.projectPath.toStdWString()));
    if (!snapshot.manifest() || !snapshot.workspace()) {
        reason = snapshot.loadDiagnostics().empty() ? QStringLiteral("Cannot open the register project.")
            : QString::fromStdString(snapshot.loadDiagnostics().front().message);
        return false;
    }
    const auto unambiguous = [&](const std::vector<regmap::Diagnostic>& issues) {
        for (const auto& issue : issues) {
            if (issue.code == "RM3001") {
                code = QStringLiteral("ambiguous_identity");
                reason = QString::fromStdString(issue.message);
                return false;
            }
        }
        return true;
    };
    if (!target.objectId.isEmpty()) {
        if (!unambiguous(snapshot.modelDiagnostics())) return false;
        reason = regmap::workbench::projectTargetError(target, *snapshot.workspace());
        if (!reason.isEmpty()) {
            code = QStringLiteral("object_not_found");
            return false;
        }
    }
    // Adopt the very snapshot whose object ownership was checked.
    const auto workspaceId = snapshot.workspace()->id;
    // Older hosts identify a target but cannot distinguish two nodes at the same target.
    const QString owner = recoveryOwner.isEmpty() ? QStringLiteral("target:") + target.objectId
                                                  : QStringLiteral("node:") + recoveryOwner;
    const bool opened = controller_.openProjectSnapshot(std::move(snapshot), owner);
    finalizeProjectReplacement(opened);
    const auto* current = currentWorkspaceForSuite(target.projectPath);
    if (!opened || !current || current->id != workspaceId) {
        reason = QStringLiteral("Csrio could not open the requested register project.");
        for (const auto& issue : controller_.diagnostics())
            if (issue.severity == regmap::DiagnosticSeverity::error) {
                reason = QString::fromStdString(issue.code + ": " + issue.message);
                break;
            }
        return false;
    }
    if (!target.objectId.isEmpty()) {
        if (!navigateToObject(target.objectId.toStdString(), true) ||
            (target.objectId != QString::fromStdString(workspaceId) && selectedSessionObjectId() != target.objectId)) {
            code = QStringLiteral("object_not_found");
            if (reason.isEmpty()) reason = QStringLiteral("Cannot select stable ID '%1'.").arg(target.objectId);
            return false;
        }
    }
    return true;
}

QWidget* MainWindow::deskGridFocusTarget() const
{
    if (lastCommandView_ && lastCommandView_ != handbook_ && lastCommandView_->isVisibleTo(this))
        return lastCommandView_;
    return handbook_->focusProxy() ? handbook_->focusProxy() : handbook_;
}

QJsonObject MainWindow::deskGridState() const
{
    const auto* model = controller_.workspace();
    QJsonObject result{{"project", QString::fromStdWString(controller_.manifestPath().wstring())},
        {"workspaceId", model ? QString::fromStdString(model->id) : QString{}},
        {"selectedId", selectedSessionObjectId()}, {"registerId", QString::fromStdString(selectedRegisterId_)},
        {"fieldId", QString::fromStdString(selectedFieldId_)}, {"dirty", controller_.isDirty()},
        {"activeEditor", hasActiveGuiEditor()}};
    if (const auto* view = qobject_cast<QAbstractItemView*>(deskGridFocusTarget()))
        result.insert("scroll", QJsonObject{{"x", view->horizontalScrollBar()->value()},
                                            {"y", view->verticalScrollBar()->value()}});
    return result;
}

void MainWindow::offerDeskGridRecovery()
{
    promptRecoveryDraft();
}

void MainWindow::leaveDeskGrid(bool lostNativeWindow)
{
    if (lostNativeWindow) {
        // Rebuild QWidget's native backing after the host destroyed its child HWND.
        hide();
        destroy();
        create();
    }
    deskGridManaged_ = false;
    setAcceptDrops(true);
    newProjectAction_->setEnabled(true);
    openProjectAction_->setEnabled(true);
    recentProjectsMenu_->setEnabled(true);
    installWorkspaceHeader();
    updateResponsiveLayout();
}
