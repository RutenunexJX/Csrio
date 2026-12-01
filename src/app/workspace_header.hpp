#pragma once

#include <QIcon>
#include <QWidget>

class QLabel;

enum class WorkspaceGlyph { folder, page, block, newProject, search, undo, redo, sun, moon };
QIcon workspaceIcon(WorkspaceGlyph glyph);

class WorkspaceHeader final : public QWidget {
public:
    WorkspaceHeader(QWidget* tools, QWidget* search, QWidget* theme, QWidget* parent);
    QSize sizeHint() const override;
    void setDocument(const QString& name, const QString& path, bool modified);

protected:
    bool event(QEvent* event) override;

private:
    void arrange();
    QWidget* leading_;
    QWidget* search_;
    QWidget* theme_;
    QLabel* document_;
    QString filename_;
    bool modified_{false};
};
