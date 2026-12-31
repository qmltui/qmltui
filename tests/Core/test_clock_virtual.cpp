// ClockTimer semantics on the virtual clock: deadline ordering, single-shot
// versus repeating, and mutation from inside a timeout handler.
#include <QmlTui/Core/Engine/Clock_p.h>
#include <QmlTui/Core/Engine/InputRouter_p.h>
#include <QmlTui/Core/Engine/MouseEvent.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Items/MouseArea.h>
#include <QmlTui/Core/Items/Terminal.h>

#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace qmltui;

class TestClockVirtual : public QObject {
    Q_OBJECT

private slots:
    void virtualTimeIsFrozen();
    void firesInDeadlineOrder();
    void singleShotVersusRepeating();
    void restartDuringDelivery();
    void stopDuringDelivery();
    void reportsNextDeadline();
    void mouseAreaDoubleClickUsesVirtualClock();
};

void TestClockVirtual::virtualTimeIsFrozen() {
    QVERIFY(Clock::isVirtual());
    const qint64 before = Clock::instance()->elapsed();
    QTest::qWait(25);
    QCOMPARE(Clock::instance()->elapsed(), before);
}

void TestClockVirtual::firesInDeadlineOrder() {
    Clock* clock = Clock::instance();
    QStringList order;
    ClockTimer late;
    late.setSingleShot(true);
    connect(&late, &ClockTimer::timeout, this, [&order] { order << QStringLiteral("late"); });
    ClockTimer early;
    early.setSingleShot(true);
    connect(&early, &ClockTimer::timeout, this, [&order] { order << QStringLiteral("early"); });

    // Registration order (late first) must not beat deadline order.
    late.start(50);
    early.start(20);
    clock->advanceTo(clock->elapsed() + 100);
    QCOMPARE(order, (QStringList{QStringLiteral("early"), QStringLiteral("late")}));
}

void TestClockVirtual::singleShotVersusRepeating() {
    Clock* clock = Clock::instance();
    int repeats = 0;
    ClockTimer repeating;
    repeating.setInterval(10);
    connect(&repeating, &ClockTimer::timeout, this, [&repeats] { ++repeats; });
    int onceCount = 0;
    ClockTimer once;
    once.setSingleShot(true);
    connect(&once, &ClockTimer::timeout, this, [&onceCount] { ++onceCount; });

    repeating.start();
    once.start(10);
    clock->advanceTo(clock->elapsed() + 35);
    QCOMPARE(repeats, 3); // 10, 20, 30
    QCOMPARE(onceCount, 1);
    QVERIFY(repeating.isActive());
    QVERIFY(!once.isActive());
    repeating.stop();
}

void TestClockVirtual::restartDuringDelivery() {
    Clock* clock = Clock::instance();
    int fired = 0;
    ClockTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(10);
    connect(&timer, &ClockTimer::timeout, this, [&fired, &timer] {
        if (++fired == 1) timer.start(); // rearm inside the same advance window
    });
    timer.start();
    clock->advanceTo(clock->elapsed() + 25);
    QCOMPARE(fired, 2);
    QVERIFY(!timer.isActive());
}

void TestClockVirtual::stopDuringDelivery() {
    Clock* clock = Clock::instance();
    int fired = 0;
    ClockTimer timer;
    timer.setInterval(10);
    connect(&timer, &ClockTimer::timeout, this, [&fired, &timer] {
        ++fired;
        timer.stop(); // a handler's stop must beat the automatic repetition
    });
    timer.start();
    clock->advanceTo(clock->elapsed() + 50);
    QCOMPARE(fired, 1);
    QVERIFY(!timer.isActive());
}

void TestClockVirtual::reportsNextDeadline() {
    Clock* clock = Clock::instance();
    QCOMPARE(clock->nextTimerDeadline(), -1);
    ClockTimer far;
    far.setSingleShot(true);
    far.start(300);
    ClockTimer near;
    near.setSingleShot(true);
    near.start(100);
    QCOMPARE(clock->nextTimerDeadline(), clock->elapsed() + 100);
    clock->advanceTo(clock->elapsed() + 100);
    QCOMPARE(clock->nextTimerDeadline(), clock->elapsed() + 200);
    far.stop();
    QCOMPARE(clock->nextTimerDeadline(), -1);
}

void TestClockVirtual::mouseAreaDoubleClickUsesVirtualClock() {
    Clock* clock = Clock::instance();
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(40, 10));

    MouseArea area(&terminal);
    area.setX(2);
    area.setY(2);
    area.setWidth(20);
    area.setHeight(5);
    area.setAcceptedButtons(Qt::LeftButton | Qt::RightButton);
    QCOMPARE(area.doubleClickInterval(), 400);

    InputRouter router(&terminal);

    auto click = [&](int button, int screenX, int screenY) {
        router.routeMouse(button, screenX, screenY, false, false);
        router.routeMouse(button, screenX, screenY, true, false);
    };

    // 1. Backwards compatibility: when doubleClicked is unconnected, two fast clicks
    // emit two clicked() signals.
    int clicks = 0;
    connect(&area, &MouseArea::clicked, this, [&](MouseEvent*) { ++clicks; });
    click(0, 5, 4);
    clock->advanceTo(clock->elapsed() + 100);
    click(0, 5, 4);
    QCOMPARE(clicks, 2);

    // 2. When doubleClicked is connected and accepted (default), the second press
    // within doubleClickInterval emits doubleClicked and suppresses the second clicked.
    int doubleClicks = 0;
    int releases = 0;
    int lastDoubleX = -1;
    int lastDoubleY = -1;
    Qt::MouseButton lastDoubleButton = Qt::NoButton;
    bool rejectDoubleClick = false;
    connect(&area, &MouseArea::released, this, [&](MouseEvent*) { ++releases; });
    connect(&area, &MouseArea::doubleClicked, this, [&](MouseEvent* ev) {
        ++doubleClicks;
        lastDoubleX = ev->x();
        lastDoubleY = ev->y();
        lastDoubleButton = ev->button();
        if (rejectDoubleClick) ev->setAccepted(false);
    });

    clock->advanceTo(clock->elapsed() + 1000);
    clicks = 0;
    releases = 0;
    doubleClicks = 0;

    click(0, 5, 4);
    clock->advanceTo(clock->elapsed() + 400); // exact upper boundary
    click(0, 5, 4);
    QCOMPARE(clicks, 1);
    QCOMPARE(doubleClicks, 1);
    QCOMPARE(releases, 2);
    QCOMPARE(lastDoubleX, 3);
    QCOMPARE(lastDoubleY, 2);
    QCOMPARE(lastDoubleButton, Qt::LeftButton);

    // 3. A third rapid click immediately after doubleClicked starts a fresh sequence
    // (no duplicate doubleClicked on triple-click).
    clock->advanceTo(clock->elapsed() + 50);
    click(0, 5, 4);
    QCOMPARE(clicks, 2);
    QCOMPARE(doubleClicks, 1);

    // 4. Exceeding doubleClickInterval (401 ms) produces two single clicks.
    clock->advanceTo(clock->elapsed() + 1000);
    clicks = 0;
    doubleClicks = 0;
    click(0, 5, 4);
    clock->advanceTo(clock->elapsed() + 401);
    click(0, 5, 4);
    QCOMPARE(clicks, 2);
    QCOMPARE(doubleClicks, 0);

    // 5. Different cell or different button does not trigger doubleClicked.
    clock->advanceTo(clock->elapsed() + 1000);
    clicks = 0;
    doubleClicks = 0;
    click(0, 5, 4);
    clock->advanceTo(clock->elapsed() + 50);
    click(0, 6, 4); // different cell
    clock->advanceTo(clock->elapsed() + 50);
    click(2, 6, 4); // different button (right)
    QCOMPARE(clicks, 3);
    QCOMPARE(doubleClicks, 0);

    // Right-button double-click at same cell works when RightButton is accepted.
    clock->advanceTo(clock->elapsed() + 50);
    click(2, 6, 4);
    QCOMPARE(doubleClicks, 1);
    QCOMPARE(lastDoubleButton, Qt::RightButton);
    QCOMPARE(clicks, 3);

    // 6. Rejecting event in doubleClicked lets the second clicked() fire.
    clock->advanceTo(clock->elapsed() + 1000);
    clicks = 0;
    doubleClicks = 0;
    rejectDoubleClick = true;
    click(0, 5, 4);
    clock->advanceTo(clock->elapsed() + 50);
    click(0, 5, 4);
    QCOMPARE(doubleClicks, 1);
    QCOMPARE(clicks, 2);
    rejectDoubleClick = false;

    // 7. Dragging outside before release cancels the click and clears double-click state.
    clock->advanceTo(clock->elapsed() + 1000);
    clicks = 0;
    doubleClicks = 0;
    click(0, 5, 4);
    clock->advanceTo(clock->elapsed() + 50);
    router.routeMouse(0, 5, 4, false,
                      false); // press triggers doubleClick on previously armed click
    router.routeMouse(0, 35, 9, false, true);
    router.routeMouse(0, 35, 9, true, false);
    QCOMPARE(doubleClicks, 1);

    clock->advanceTo(clock->elapsed() + 1000);
    clicks = 0;
    doubleClicks = 0;
    router.routeMouse(0, 5, 4, false, false);
    router.routeMouse(0, 35, 9, false, true);
    router.routeMouse(0, 35, 9, true, false); // cancelled click
    clock->advanceTo(clock->elapsed() + 50);
    click(0, 5, 4);
    QCOMPARE(clicks, 1);
    QCOMPARE(doubleClicks, 0);

    // 8. Hiding and showing the MouseArea resets pending click tracking (no phantom double-click).
    area.setVisible(false);
    area.setVisible(true);
    clock->advanceTo(clock->elapsed() + 50);
    click(0, 5, 4);
    QCOMPARE(clicks, 2);
    QCOMPARE(doubleClicks, 0);

    // 9. Setting doubleClickInterval <= 0 disables double-click detection.
    QSignalSpy intervalSpy(&area, &MouseArea::doubleClickIntervalChanged);
    area.setDoubleClickInterval(0);
    QCOMPARE(intervalSpy.count(), 1);
    click(0, 5, 4);
    clock->advanceTo(clock->elapsed() + 10);
    click(0, 5, 4);
    QCOMPARE(doubleClicks, 0);
}

int main(int argc, char* argv[]) {
    // Selected before the QCoreApplication exists, exactly as the Runner's
    // startup hook does it.
    qputenv("QMLTUI_RUNNER_CLOCK", "virtual");
    QCoreApplication app(argc, argv);
    TestClockVirtual test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_clock_virtual.moc"
