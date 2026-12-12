#pragma once

#include <QIcon>
#include <QWidget>

class QLabel;
class QHBoxLayout;

enum class WorkspaceGlyph { folder, page, block, newProject, search, sun, moon };
QIcon workspaceIcon(WorkspaceGlyph glyph);

class WorkspaceHeader final : public QWidget {
public:
    WorkspaceHeader(QWidget* search, QLabel* matches, QWidget* theme, QWidget* parent);
    QSize sizeHint() const override;
    void setDocument(const QString& name, const QString& path, bool modified);
    QWidget* handbookTools() const { return tools_; }
    void setHandbookActions(QWidget* search, QWidget* menu);
    void setChangesButton(QWidget* button);
    void setHandbookMode(bool enabled);
    void setSearchExpanded(bool expanded);

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void arrange();
    QWidget* leading_;
    QWidget* search_;
    QLabel* matches_;
    QWidget* theme_;
    QLabel* document_;
    QWidget* tools_;
    QHBoxLayout* actions_;
    QWidget *searchButton_{}, *changesButton_{};
    bool handbook_{false};
    QString filename_;
    bool modified_{false};
};
