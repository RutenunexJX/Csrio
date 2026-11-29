#pragma once

#include "startup_options.hpp"

#include <QAbstractNativeEventFilter>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <QWindow>
#include <memory>

class MainWindow;

namespace regmap::workbench {
class DeskGridSession final : public QObject, private QAbstractNativeEventFilter {
public:
    DeskGridSession(MainWindow& window, StartupOptions options);
    ~DeskGridSession() override;

private:
    enum class Phase { waiting, suspended, active, released, closed };
    void receive();
    void dispatch(const QJsonObject& message);
    void attach(const QJsonObject& message);
    void layout();
    void activate();
    void focusContent(QWidget* preferred = nullptr);
    void suspend();
    void closeWindow();
    void release(bool disconnected);
    void restoreDialogs();
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void send(const QJsonObject& message);
    void sendState(const QString& event);
    void fail(const QString& code, const QString& reason);

    MainWindow& window_;
    StartupOptions options_;
    QLocalSocket socket_;
    QTimer timeout_;
    std::unique_ptr<QWindow> surface_;
    WId child_{};
    Phase phase_{Phase::waiting};
    bool recoveryOffered_{false};
    bool closing_{false};
    bool detaching_{false};
    Qt::WindowFlags originalFlags_;
    QSize originalMinimum_;
    QPointer<QWidget> focus_;
    QList<WId> dialogs_;
    QList<std::pair<QPointer<QScrollBar>, int>> scroll_;
};
}
