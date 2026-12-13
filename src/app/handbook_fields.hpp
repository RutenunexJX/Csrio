#pragma once

#include <QHash>
#include <QPointer>
#include <QWidget>
#include <functional>

class ProjectController;
class QLabel;
class QCheckBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

class HandbookFields final : public QWidget {
    Q_OBJECT
public:
    HandbookFields(ProjectController& controller, const QString& registerId, QWidget* parent = nullptr);
    QString selectedField() const { return selected_; }
    void selectField(const QString& fieldId);
    QWidget* requestAdjacentField(int step);
    void editDescription();
    QLineEdit* nameEditor(const QString& fieldId);
    bool editing() const { return editor_ != nullptr; }
    bool applyEditor();
    void cancelEditor();
    void requestNavigation(std::function<void()> continuation);
    void setReviewWidget(const QString& fieldId, QWidget* widget);
    void setChangeMarks(const QHash<QString, QString>& marks);
    // Prepare the one-line or stacked field grid before the containing table measures its detail row.
    void prepareLayoutWidth(int width);

signals:
    void fieldRequested(const QString& fieldId);
    void menuRequested(const QString& fieldId, const QPoint& globalPosition);
    void editorStateChanged();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    class Row;
    ProjectController& controller_;
    QString registerId_;
    QString selected_;
    QVBoxLayout* layout_{};
    int preparedWidth_{-1};
    Row* heading_{};
    QHash<QString, Row*> rows_;
    QPointer<QWidget> review_;
    QWidget* ruler_{};
    QWidget* editor_{};
    QLineEdit* reset_{};
    QPlainTextEdit* description_{};
    QLabel* error_{};
    QPushButton* apply_{};
    QPushButton* cancel_{};
    QPushButton* stay_{};
    QCheckBox* initializeReset_{};
    QString originalReset_;
    QString originalDescription_;
    QString initialEditorText_;
    [[nodiscard]] QString editedDescription() const;
    quint64 editRevision_{};
    std::function<void()> pending_;
    void beginEdit();
    void clearPending();
    void resolveNavigation(bool apply);
};
