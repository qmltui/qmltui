#pragma once

// Internal: process-wide real and virtual time source for QmlTui timers and
// animations.

#include <QmlTui/Core/Engine/ClockTimer.h>
#include <QmlTui/Core/Primitives/QmlTuiExport.h>

#include <QList>
#include <QObject>
#include <atomic>

class QVariantAnimation;

namespace qmltui {

// Process-wide time source for QmlTui's own timers and animations. Real mode
// (the default) delegates to the system clock and adds no idle cost. Virtual
// mode freezes time entirely: it advances only through advanceTo(), which
// fires due ClockTimers in deadline order and steps the installed animation
// driver, so QML Timer and everything else on QUnifiedTimer share the same
// timeline. Main-thread only.
class QMLTUI_CORE_EXPORT Clock : public QObject {
    Q_OBJECT

public:
    static Clock* instance();
    static bool isVirtual();

    // Selects virtual mode for the whole process. Must run before any QmlTui
    // timer or animation exists; QMLTUI_RUNNER_CLOCK=virtual calls it when the
    // QCoreApplication is constructed. One-way: there is no way back to real
    // time, so a scenario can never observe a mixed timeline.
    static void setVirtual();

    // Milliseconds since process start (real) or since setVirtual() (virtual).
    qint64 elapsed() const;

    // Virtual mode: the earliest pending ClockTimer deadline, or -1.
    qint64 nextTimerDeadline() const;

    // Virtual mode only: moves time forward, fires every ClockTimer whose
    // deadline falls inside the window in deadline order (a handler may
    // restart timers into the same window), then advances the animation
    // driver so QML timers and animations reach the same instant.
    void advanceTo(qint64 timeMs);

private:
    friend class ClockTimer;
    explicit Clock();
    ~Clock() override;

    ClockTimer* takeNextDue(qint64 timeMs) const;

    std::atomic<bool> m_virtual{false};
    std::atomic<bool> m_timersExisted{false};
    qint64 m_virtualNow = 0;
    QList<ClockTimer*> m_timers;
    class VirtualAnimationDriver* m_driver = nullptr;
    QVariantAnimation* m_driverKeepalive = nullptr;
};

} // namespace qmltui
