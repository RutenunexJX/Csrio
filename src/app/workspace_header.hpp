#pragma once

#include <QIcon>
#include <QWidget>

class QLabel;
class QMenuBar;

enum class WorkspaceGlyph { folder, page, block, newProject, search };
QIcon workspaceIcon(WorkspaceGlyph glyph);

class WorkspaceHeader final : public QWidget {
public:
    WorkspaceHeader(QMenuBar* menu, QWidget* search, QWidget* parent);
    QSize sizeHint() const override;
    void setDocument(const QString& name, const QString& path, bool modified);

protected:
    bool event(QEvent* event) override;

private:
    void arrange();
    QWidget* leading_;
    QWidget* search_;
    QLabel* document_;
    QString filename_;
    bool modified_{false};
};
