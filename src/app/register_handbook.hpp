#pragma once

#include <QHash>
#include <QWidget>
#include <functional>
#include <optional>

class HandbookFields;
class ProjectController;
class QComboBox;
class QBoxLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QTableWidget;
class QVBoxLayout;

class RegisterHandbook final : public QWidget {
    Q_OBJECT
public:
    explicit RegisterHandbook(ProjectController* controller, QWidget* parent = nullptr);
    void refresh();
    void locateObject(const QString& id);
    QString selectedObjectId() const;
    void requestNavigation(std::function<void()> continuation);
    bool commitEditor();
    bool hasActiveEditor() const;
    QPushButton* changesButton() const { return changes_; }

signals:
    void selectionChanged(const QString& id);
    void editorStateChanged();
    void openRequested();
    void firstRegisterRequested();
    void workbenchRequested();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Position {
        QString reg, field;
        bool initialized{}, addressExpanded{};
        int scroll{};
    };
    struct ViewState {
        QString page, explicitSelection;
        QHash<QString, QString> lastBlock;
        QHash<QString, Position> positions;
    };
    ProjectController* controller_;
    ViewState view_;
    std::optional<ViewState> beforeReview_;
    QString reviewId_, workspaceId_, projectPath_;
    std::size_t reviewOrdinal_{};
    int detailRow_{-1};
    int measuredWidth_{-1};
    bool refreshPending_{}, refreshQueued_{};
    std::optional<bool> darkPaper_;
    void updatePaper();
    QLabel *sources_, *empty_;
    QWidget *emptyActions_, *scope_;
    QPushButton *first_, *open_;
    QPushButton *changes_, *base_;
    QComboBox *pages_, *blocks_;
    QWidget *blockStrip_, *detail_{}, *reviewHost_;
    QHBoxLayout *blockButtons_, *selectors_;
    QBoxLayout* scopeLayout_;
    QBoxLayout* reviewLayout_{};
    QVBoxLayout* body_;
    QTableWidget* table_;
    HandbookFields* fields_{};
    QString blockId() const;
    void rememberScroll();
    void navigateTo(const QString& page, const QString& block);
    void render();
    void renderReview(QWidget* bar, std::size_t index);
    void selectReview(const QString& key, const QString& focus = {});
    void finishReview();
    void focusInReview(const QString& focus);
    void resizeContent();
    void resizeDetail();
    void announce();
};
