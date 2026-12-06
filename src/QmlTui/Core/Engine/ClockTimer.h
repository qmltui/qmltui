#pragma once

#include <QmlTui/Core/Primitives/QmlTuiExport.h>

#include <QObject>
#include <QTimer>

namespace qmltui {

class Clock;

// The subset of QTimer QmlTui uses, on the Clock's timeline. In real mode it
// wraps a QTimer, so behaviour and idle cost are unchanged; in virtual mode
// it fires only when Runner advances the virtual clock past its deadline.
// Main-thread only.
class QMLTUI_CORE_EXPORT ClockTimer : public QObject {
    Q_OBJECT

public:
    explicit ClockTimer(QObject* parent = nullptr);
    ~ClockTimer() override;

    void setInterval(int intervalMs);
    int interval() const { return m_interval; }
    void setSingleShot(bool singleShot);
    bool isSingleShot() const { return m_singleShot; }
    void setTimerType(Qt::TimerType type) { m_timer.setTimerType(type); }
    bool isActive() const;
    void start();
    void start(int intervalMs);
    void stop();

signals:
    void timeout();

private:
    friend class Clock;
    void fire();

    QTimer m_timer;
    int m_interval = 0;
    qint64 m_deadline = 0;
    bool m_singleShot = false;
    bool m_active = false;
};

} // namespace qmltui
