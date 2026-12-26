// Behaviour of the controls that the reference pages state: StackView depth
// and page ownership, TabBar's index surviving declaration order, disabled
// controls ignoring input, Slider snapping clicks to stepSize, ProgressBar
// style glyphs, and the internals of RadioButton and BusyIndicator staying off
// the public API.
// Note: moc treats a # inside a raw string as a directive, so QML in this file
// uses named colours, never "#rrggbb".
#include <QTest>
#include <QAbstractListModel>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlError>
#include <QStringListModel>
#include <memory>

#include <QmlTui/Core/Engine/Clock_p.h>
#include <QmlTui/Core/Items/Item.h>
#include <QmlTui/Core/Items/Rectangle.h>
#include <QmlTui/Core/Primitives/Cell.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include "../TestHelpers.h"

using namespace qmltui;
using qmltui::testing::frameText;

namespace {
class CustomRoleListModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles {
        LabelRole = Qt::UserRole + 1,
        CodeRole = Qt::UserRole + 2,
    };

    struct Entry {
        QString label;
        QString code;
    };

    explicit CustomRoleListModel(QObject* parent = nullptr)
        : QAbstractListModel(parent),
          m_entries{{QStringLiteral("Production"), QStringLiteral("prod")},
                    {QStringLiteral("Staging"), QStringLiteral("stg")}} {}

    int rowCount(const QModelIndex& parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : static_cast<int>(m_entries.size());
    }

    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size()) return {};
        const Entry& entry = m_entries.at(index.row());
        if (role == LabelRole || role == Qt::DisplayRole) return entry.label;
        if (role == CodeRole) return entry.code;
        return {};
    }

    QHash<int, QByteArray> roleNames() const override {
        return {
            {LabelRole, "label"},
            {CodeRole, "code"},
        };
    }

    void renameRow(int row, const QString& newLabel) {
        if (row < 0 || row >= m_entries.size()) return;
        m_entries[row].label = newLabel;
        const QModelIndex idx = index(row, 0);
        emit dataChanged(idx, idx, {LabelRole, Qt::DisplayRole});
    }

    void appendEntry(const QString& label, const QString& code) {
        const int row = static_cast<int>(m_entries.size());
        beginInsertRows(QModelIndex(), row, row);
        m_entries.push_back({label, code});
        endInsertRows();
    }

private:
    QList<Entry> m_entries;
};

std::unique_ptr<QObject> load(QQmlEngine& qml, const char* source, Terminal** terminal) {
    QString err;
    auto object = qmltui::testing::createFromQml<Terminal>(
        qml, QByteArray("import QtQml\nimport QmlTui\nimport QmlTui.Controls\n") + source, &err);
    if (!object) qWarning() << err;
    *terminal = object.get();
    return object;
}

void advanceVirtual(int durationMs, int maxStepMs = 16) {
    Clock* clock = Clock::instance();
    const qint64 target = clock->elapsed() + durationMs;
    while (clock->elapsed() < target) {
        qint64 next = (std::min)(clock->elapsed() + maxStepMs, target);
        const qint64 deadline = clock->nextTimerDeadline();
        if (deadline > clock->elapsed() && deadline < next) next = deadline;
        clock->advanceTo(next);
        QCoreApplication::processEvents(QEventLoop::AllEvents);
    }
}
} // namespace

class TestControlsBehaviour : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { Clock::setVirtual(); }

    void stackViewDepthAndOwnership() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property Component page: Component { Rectangle { } }
    Item { id: keeper; objectName: "keeper"; visible: false }
    StackView { id: stack; objectName: "stack"; anchors.fill: parent }
    function pushTwo() { stack.push(page); stack.push(page) }
    function pushKeeper() { stack.push(keeper) }
    function popOne() { stack.pop() }
    function clearAll() { stack.clear() }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* stack = terminal->findChild<Item*>("stack");
        QVERIFY(stack);
        QCOMPARE(stack->property("depth").toInt(), 0);
        QMetaObject::invokeMethod(terminal, "pushTwo");
        QCOMPARE(stack->property("depth").toInt(), 2);
        QMetaObject::invokeMethod(terminal, "popOne");
        QCOMPARE(stack->property("depth").toInt(), 1);
        QPointer<Item> keeper = terminal->findChild<Item*>("keeper");
        QVERIFY(keeper);
        QMetaObject::invokeMethod(terminal, "pushKeeper");
        QCOMPARE(stack->property("depth").toInt(), 2);
        QVERIFY(keeper->visible());
        QMetaObject::invokeMethod(terminal, "popOne");
        QCOMPARE(stack->property("depth").toInt(), 1);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(keeper, "a page handed in as an Item must survive pop()");
        QVERIFY(!keeper->visible());
        QMetaObject::invokeMethod(terminal, "clearAll");
        QCOMPARE(stack->property("depth").toInt(), 0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(keeper);
    }

    void tabBarIndexBeforeTabs() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    TabBar { objectName: "bar"; width: 40; height: 1; currentIndex: 2; tabs: ["A", "B", "C"] }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* bar = terminal->findChild<Item*>("bar");
        QVERIFY(bar);
        QCOMPARE(bar->property("currentIndex").toInt(), 2);
        bar->setProperty("tabs", QVariantList{"A", "B"});
        QCOMPARE(bar->property("currentIndex").toInt(), 1); // clamped to the new range
        bar->setProperty("tabs", QVariantList{});
        bar->setProperty("currentIndex", 5);
        bar->setProperty("tabs", QVariantList{"A", "B", "C"});
        QCOMPARE(bar->property("currentIndex").toInt(), 2);
    }

    void disabledControlsIgnoreInput() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property int clicks: 0
    Button { objectName: "button"; x: 0; y: 0; text: "Go"; enabled: false; onClicked: root.clicks++ }
    Slider { objectName: "slider"; x: 0; y: 4; width: 20; showValue: false; enabled: false; value: 50 }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(40, 10));
        engine->handleMouseInput(0, 2, 1, false);
        engine->handleMouseInput(0, 2, 1, true);
        QCOMPARE(terminal->property("clicks").toInt(), 0);
        auto* slider = terminal->findChild<Item*>("slider");
        engine->handleMouseInput(0, 2, 4, false);
        engine->handleMouseInput(0, 2, 4, true);
        QCOMPARE(slider->property("value").toDouble(), 50.0);
        QCOMPARE(slider->focusPolicy(), Qt::NoFocus);
    }

    void sliderClickSnapsToStep() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Slider { objectName: "slider"; x: 0; y: 0; width: 20; showValue: false; from: 0; to: 100; stepSize: 10 }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(40, 10));
        auto* slider = terminal->findChild<Item*>("slider");
        engine->handleMouseInput(0, 4, 0, false); // 4 of 20 cells = 20%
        engine->handleMouseInput(0, 4, 0, true);
        QCOMPARE(slider->property("value").toDouble(), 20.0);
        QTRY_VERIFY(engine->frameSequence() > 0);
        const auto frame20 = engine->currentFrame();
        QVERIFY(frame20.has_value());
        QCOMPARE(frame20->cellAt(4, 0).character().toByteArray(), QByteArray("●"));
        engine->handleMouseInput(0, 5, 0, false); // 25% snaps to a step
        engine->handleMouseInput(0, 5, 0, true);
        QCOMPARE(slider->property("value").toDouble(), 30.0);
        engine->handleMouseInput(0, 19, 0, false); // never past `to`
        engine->handleMouseInput(0, 19, 0, true);
        QCOMPARE(slider->property("value").toDouble(), 100.0);
        const quint64 seq100 = engine->frameSequence();
        engine->requestRender();
        QTRY_VERIFY(engine->frameSequence() > seq100);
        const auto frame100 = engine->currentFrame();
        QVERIFY(frame100.has_value());
        QCOMPARE(frame100->cellAt(19, 0).character().toByteArray(), QByteArray("●"));
    }

    void progressBarStyles() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Column {
        ProgressBar { width: 10; value: 0.5 }
        ProgressBar { width: 10; value: 0.5; style: "segmented" }
        ProgressBar { width: 10; value: 0.5; style: "line"; color: "cyan"; trackColor: "gray" }
        ProgressBar { width: 10; value: 0.5; style: "pill" }
        ProgressBar { width: 10; value: 0.5; style: "dot" }
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(20, 7));
        QTRY_VERIFY(engine->frameSequence() > 0);
        const QString text = frameText(engine);
        QVERIFY2(text.contains(QStringLiteral("█████░░░░░")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("▉▉▉▉▉░░░░░")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("━━━━━─────")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("▮▮▮▮▮▯▯▯▯▯")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("●●●●●○○○○○")), qPrintable(text));

        // Non-gradient bars dim their empty portion by default, or paint `trackColor` when set.
        const auto grid = engine->currentFrame();
        QVERIFY(grid.has_value());
        QVERIFY((grid->cellAt(0, 0).attributes & TextAttribute::Bold) != TextAttribute::None);
        QVERIFY((grid->cellAt(5, 0).attributes & TextAttribute::Dim) != TextAttribute::None);
        QCOMPARE(grid->cellAt(0, 2).fgColor, 0xff00ffffu);
        QCOMPARE(grid->cellAt(5, 2).fgColor, 0xff808080u);
        QVERIFY((grid->cellAt(5, 2).attributes & TextAttribute::Dim) == TextAttribute::None);
    }

    void mouseAreaHover() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    MouseArea { objectName: "area"; x: 2; y: 2; width: 4; height: 2; hoverEnabled: true
        property int enters: 0
        property int exits: 0
        onEntered: enters++
        onExited: exits++
        Item { objectName: "inner"; width: 1; height: 1 }
    }
    MouseArea { objectName: "plain"; x: 10; y: 2; width: 4; height: 2 }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(40, 10));
        auto* area = terminal->findChild<Item*>("area");
        auto* plain = terminal->findChild<Item*>("plain");
        QVERIFY(terminal->hasMouseMotionRequests());
        QVERIFY(!area->property("containsMouse").toBool());
        engine->handleMouseInput(3, 2, 2, false, true); // motion, no button, over the inner child
        QVERIFY(area->property("containsMouse").toBool());
        QCOMPARE(area->property("enters").toInt(), 1);
        engine->handleMouseInput(3, 4, 3, false, true); // still inside: no second entered()
        QCOMPARE(area->property("enters").toInt(), 1);
        engine->handleMouseInput(3, 11, 2, false, true); // over the area without hover
        QVERIFY(!area->property("containsMouse").toBool());
        QCOMPARE(area->property("exits").toInt(), 1);
        QVERIFY(!plain->property("containsMouse").toBool());
        engine->handleMouseInput(3, 3, 3, false, true);
        QVERIFY(area->property("containsMouse").toBool());
        area->setProperty("hoverEnabled", false); // opting out clears the state
        QVERIFY(!area->property("containsMouse").toBool());
        QCOMPARE(area->property("exits").toInt(), 2);
        QVERIFY(!terminal->hasMouseMotionRequests());
    }

    void buttonHover() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Button { objectName: "plain"; x: 0; y: 0; text: "Go" }
    Button { objectName: "hover"; x: 0; y: 4; text: "Go"; hoverEnabled: true }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(40, 10));
        auto* hover = terminal->findChild<Item*>("hover");
        QVERIFY(terminal->hasMouseMotionRequests()); // the opt-in button asked for motion
        engine->handleMouseInput(3, 2, 5, false, true);
        QVERIFY(hover->property("hovered").toBool());
        engine->handleMouseInput(3, 2, 1, false, true); // over the button that did not opt in
        QVERIFY(!hover->property("hovered").toBool());
        QVERIFY(!terminal->findChild<Item*>("plain")->property("hovered").toBool());
    }

    // AbstractButton template: custom items are adopted, laid out and sized.
    void buttonCustomItems() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Button {
        id: filled; objectName: "filled"; x: 0; y: 0; text: "Filled"
        background: Rectangle { objectName: "bg"; color: "lime"; border.style: Border.None }
        contentItem: Text { objectName: "label"; text: filled.text; color: "black"
                            horizontalAlignment: Qt.AlignHCenter; verticalAlignment: Qt.AlignVCenter }
    }
    Button { objectName: "wide"; x: 0; y: 4; width: 20; text: "Go" }
    Button { objectName: "short"; x: 0; y: 8; height: 1; text: "Row" }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 10));
        auto* filled = terminal->findChild<Item*>("filled");
        auto* bg = terminal->findChild<Item*>("bg");
        auto* label = terminal->findChild<Item*>("label");
        QVERIFY(filled && bg && label);
        QCOMPARE(bg->parentItem(), filled); // adopted as a visual child
        QVERIFY(filled->childItems().contains(bg));
        QCOMPARE(filled->width(), 6 + 4); // label + horizontal paddings
        QCOMPARE(filled->height(), 1);    // Border.None background drops vertical padding
        QCOMPARE(QSize(bg->width(), bg->height()), QSize(10, 1));
        QCOMPARE(QPoint(label->x(), label->y()), QPoint(2, 0));
        QCOMPARE(QSize(label->width(), label->height()), QSize(6, 1));
        QCOMPARE(bg->z(), -1.0);
        QTRY_VERIFY(engine->frameSequence() > 0);
        const QString text = frameText(engine);
        QVERIFY2(text.contains("Filled"), qPrintable(text));
        // The filled button occupies a single row with no border corners.
        const QStringList rows = text.split('\n');
        QVERIFY2(!rows.isEmpty() && rows[0].left(10) == QStringLiteral("  Filled  "),
                 qPrintable(text));
        // Switching the custom background to a visible border restores 3-row height.
        auto* bgRect = qobject_cast<Rectangle*>(bg);
        QVERIFY(bgRect);
        bgRect->border()->setStyle(Border::Single);
        QCOMPARE(filled->height(), 3);
        QCOMPARE(QSize(bg->width(), bg->height()), QSize(10, 3));
        QCOMPARE(QPoint(label->x(), label->y()), QPoint(2, 1));
        auto* wide = terminal->findChild<Item*>("wide");
        QCOMPARE(wide->property("availableWidth").toInt(), 16);
        QVERIFY2(rows.size() > 5 && rows[5].left(20) == QStringLiteral("│        Go        │"),
                 qPrintable(text));
        auto* shortButton = terminal->findChild<Item*>("short");
        QCOMPARE(shortButton->property("availableHeight").toInt(), 0);
        QVERIFY2(text.contains("Row"), qPrintable(text)); // centred despite no padded room
    }

    void abstractButtonStates() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property int clicks: 0
    property int toggles: 0
    property bool lastState: false
    Button { objectName: "toggle"; x: 0; y: 0; width: 10; height: 3; text: "Pin"; checkable: true
        onClicked: root.clicks++
        onToggled: checked => { root.toggles++; root.lastState = checked } }
    Button { objectName: "styled"; x: 0; y: 4; width: 10; height: 3; text: "Down"; down: true }
    RadioButton { id: a; objectName: "a"; x: 0; y: 8; text: "A"; checked: true }
    ButtonGroup { buttons: [a] }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 12));
        auto* toggle = terminal->findChild<Item*>("toggle");
        engine->handleMouseInput(0, 2, 1, false);
        QVERIFY(toggle->property("pressed").toBool());
        QVERIFY(toggle->property("down").toBool()); // down follows pressed
        engine->handleMouseInput(0, 2, 1, true);
        QVERIFY(!toggle->property("pressed").toBool());
        QVERIFY(toggle->property("checked").toBool()); // checkable: click toggled
        QCOMPARE(terminal->property("toggles").toInt(), 1);
        QVERIFY(terminal->property("lastState").toBool());
        QCOMPARE(terminal->property("clicks").toInt(), 1); // clicked() follows toggled()
        toggle->setProperty("checked", false);             // assignment emits nothing
        QCOMPARE(terminal->property("toggles").toInt(), 1);
        QMetaObject::invokeMethod(toggle, "toggle");
        QVERIFY(toggle->property("checked").toBool());
        QCOMPARE(terminal->property("toggles").toInt(), 2);
        QCOMPARE(terminal->property("clicks").toInt(), 1); // toggle() alone does not click
        auto* styled = terminal->findChild<Item*>("styled");
        QVERIFY(styled->property("down").toBool()); // explicit down overrides the binding
        QVERIFY(!styled->property("pressed").toBool());
        auto* a = terminal->findChild<Item*>("a");
        QMetaObject::invokeMethod(a, "toggle");
        QVERIFY(a->property("checked").toBool()); // autoExclusive: stays checked
    }

    // A held mouse button shows as reverse video on the label; focus stays a
    // double border, so the two never look alike.
    void buttonPressFeedback() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Button { objectName: "go"; x: 0; y: 0; text: "Go" }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(20, 5));
        QTRY_VERIFY(engine->frameSequence() > 0);
        auto reversedAt = [&](int x, int y) {
            const auto frame = engine->currentFrame();
            return frame && (frame->cellAt(x, y).attributes & TextAttribute::Reversed) !=
                                TextAttribute::None;
        };
        auto cornerAt = [&](int x, int y) {
            const auto frame = engine->currentFrame();
            return frame ? QString::fromUtf8(frame->cellAt(x, y).character().toByteArray())
                         : QString();
        };
        QVERIFY(!reversedAt(2, 1));
        QCOMPARE(cornerAt(0, 0), QStringLiteral(u"┌")); // unfocused: single border
        quint64 seq = engine->frameSequence();
        engine->handleMouseInput(0, 2, 1, false); // press and hold
        QTRY_VERIFY(engine->frameSequence() > seq);
        QVERIFY2(reversedAt(2, 1), "label should be reversed while down");
        QCOMPARE(cornerAt(0, 0), QStringLiteral(u"╔")); // the press also focused it
        seq = engine->frameSequence();
        engine->handleMouseInput(0, 2, 1, true); // release
        QTRY_VERIFY(engine->frameSequence() > seq);
        QVERIFY2(!reversedAt(2, 1), "release must clear the press look");
        QCOMPARE(cornerAt(0, 0), QStringLiteral(u"╔")); // focus remains, as a double border
    }

    // Focus on a Slider is visible: heavy track, inverted readout.
    void sliderFocusLook() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Slider { objectName: "a"; x: 0; y: 0; width: 12; value: 50; focus: true }
    Slider { objectName: "b"; x: 0; y: 2; width: 12; value: 50 }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(20, 4));
        QTRY_VERIFY(engine->frameSequence() > 0);
        const QStringList rows = frameText(engine).split('\n');
        QVERIFY(rows.size() > 2);
        QVERIFY2(rows[0].contains(QChar(0x2501)) && !rows[0].contains(QChar(0x2500)),
                 qPrintable(rows[0])); // heavy track
        QVERIFY2(rows[2].contains(QChar(0x2500)) && !rows[2].contains(QChar(0x2501)),
                 qPrintable(rows[2])); // light track
        const auto frame = engine->currentFrame();
        QVERIFY(frame);
        const int readout = rows[0].indexOf('[');
        QVERIFY(readout > 0);
        QVERIFY((frame->cellAt(readout, 0).attributes & TextAttribute::Reversed) !=
                TextAttribute::None);
        QVERIFY((frame->cellAt(readout, 2).attributes & TextAttribute::Reversed) ==
                TextAttribute::None);
        terminal->findChild<Item*>("b")->setFocus(true); // focus moves, so does the look
        QTRY_VERIFY(frameText(engine).split('\n')[2].contains(QChar(0x2501)));
        QVERIFY(frameText(engine).split('\n')[0].contains(QChar(0x2500)));
    }

    void internalsAreNotPublic() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    ButtonGroup { id: group; buttons: [a, b] }
    RadioButton { id: a; objectName: "a"; text: "A"; checked: true }
    RadioButton { id: b; objectName: "b"; text: "B"; y: 1 }
    BusyIndicator { id: busy; objectName: "busy"; y: 2; interval: 10 }
    property bool radioHelperHidden: typeof a._uncheckGroup === "undefined"
    property bool busyStateHidden: typeof busy._frameIndex === "undefined"
                                && typeof busy._frames === "undefined"
                                && typeof busy._currentSymbol === "undefined"
    function checkB() { b.toggle() }
}
)",
                           &terminal);
        QVERIFY(terminal);
        QVERIFY(terminal->property("radioHelperHidden").toBool());
        QVERIFY(terminal->property("busyStateHidden").toBool());
        auto* a = terminal->findChild<Item*>("a");
        auto* b = terminal->findChild<Item*>("b");
        QMetaObject::invokeMethod(terminal, "checkB");
        QVERIFY(b->property("checked").toBool());
        QVERIFY(!a->property("checked").toBool()); // exclusivity still works
        auto* busy = terminal->findChild<Item*>("busy");
        const QString first = busy->property("text").toString();
        advanceVirtual(40, 5);
        QVERIFY(busy->property("text").toString() != first); // still animates
    }

    void panelBorderSlotsAndAlignment() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property bool footerClicked: false
    Panel {
        id: p1
        objectName: "p1"
        x: 0; y: 0; width: 30; height: 3
        border.style: Border.Rounded
        title: Row {
            spacing: 1
            Text { text: "Speed" }
            Text { text: "[active]" }
        }
        titleTrailing: Text { text: "0.0 km/h" }
        footer: Text {
            text: "0"
            MouseArea {
                anchors.fill: parent
                onClicked: root.footerClicked = true
            }
        }
        footerTrailing: Text { text: "250" }
    }
    Panel {
        id: p2
        objectName: "p2"
        x: 0; y: 4; width: 25; height: 3
        border.style: Border.Rounded
        title: Text { text: "LongTitle" }
        titleAlignment: Qt.AlignHCenter
        titleTrailing: Text { text: "Right" }
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 8));
        QTRY_VERIFY(engine->frameSequence() > 0);
        const QStringList rows = frameText(engine).split('\n');
        QVERIFY(rows.size() >= 7);

        // p1 top row: rounded corners, composite Row title + badge, trailing
        QCOMPARE(rows[0], QString::fromUtf8("╭─ Speed [active]  0.0 km/h ─╮"));
        // p1 middle row: rounded vertical borders
        QCOMPARE(rows[1], QString::fromUtf8("│                            │"));
        // p1 bottom row: rounded corners, footer, footerTrailing (total 30 chars)
        QCOMPARE(rows[2], QString::fromUtf8("╰─ 0 ────────────────── 250 ─╯"));

        // p2 top row: centered title clamped to avoid colliding with trailing text
        // Ideal center for 11 chars in width 25 is x=7, but trailing starts at x=16,
        // so title is clamped to x=5:
        QCOMPARE(rows[4].left(25), QString::fromUtf8("╭──── LongTitle  Right ─╮"));

        // Clicking on the footer item ("0" at x=3, y=2) triggers its child MouseArea:
        QCOMPARE(terminal->property("footerClicked").toBool(), false);
        engine->handleMouseInput(0, 3, 2, false);
        engine->handleMouseInput(0, 3, 2, true);
        QCOMPARE(terminal->property("footerClicked").toBool(), true);
    }

    void busyIndicatorFramesBehaviour() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    BusyIndicator { id: b1; objectName: "b1"; x: 0; y: 0; interval: 10 }
    BusyIndicator { id: b2; objectName: "b2"; x: 0; y: 1; frames: ["A", "B", "C"]; interval: 10; running: false }
    BusyIndicator { id: b3; objectName: "b3"; x: 0; y: 2; frames: ["X", "Y"]; interval: 10 }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(10, 4));
        auto* b1 = terminal->findChild<Item*>("b1");
        auto* b2 = terminal->findChild<Item*>("b2");
        auto* b3 = terminal->findChild<Item*>("b3");
        QVERIFY(b1 && b2 && b3);

        // b1 defaults to 10-frame braille spinner and advances deterministically on virtual clock
        const QStringList defaultBraille = {
            QStringLiteral(u"⠋"), QStringLiteral(u"⠙"), QStringLiteral(u"⠹"), QStringLiteral(u"⠸"),
            QStringLiteral(u"⠼"), QStringLiteral(u"⠴"), QStringLiteral(u"⠦"), QStringLiteral(u"⠧"),
            QStringLiteral(u"⠇"), QStringLiteral(u"⠏")};
        QCOMPARE(b1->property("frames").toStringList(), defaultBraille);
        QCOMPARE(b1->property("text").toString(), QStringLiteral(u"⠋"));
        QCOMPARE(b2->property("frames").toStringList(),
                 QStringList({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")}));
        QCOMPARE(b2->property("text").toString(), QStringLiteral("A"));
        QCOMPARE(b3->property("frames").toStringList(),
                 QStringList({QStringLiteral("X"), QStringLiteral("Y")}));

        advanceVirtual(30, 5);
        QVERIFY(b1->property("text").toString() != QStringLiteral(u"⠋"));
        QCOMPARE(b2->property("text").toString(), QStringLiteral("A")); // paused
        QVERIFY(b3->property("text").toString() == QStringLiteral("X") ||
                b3->property("text").toString() == QStringLiteral("Y"));

        const QString b1BeforeResume = b1->property("text").toString();
        b2->setProperty("running", true);
        advanceVirtual(30, 5);
        QVERIFY(b1->property("text").toString() != b1BeforeResume);
        QVERIFY(b2->property("text").toString() != QStringLiteral("A"));

        QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
        const auto frame = engine->currentFrame();
        QVERIFY(frame.has_value());
        QCOMPARE(QString::fromUtf8(frame->cellAt(0, 0).character().toByteArray()),
                 b1->property("text").toString());
        QCOMPARE(QString::fromUtf8(frame->cellAt(0, 1).character().toByteArray()),
                 b2->property("text").toString());
        QCOMPARE(QString::fromUtf8(frame->cellAt(0, 2).character().toByteArray()),
                 b3->property("text").toString());
    }

    void radioButtonGroupForwardReferenceNoNullWarning() {
        QQmlEngine qml;
        QList<QQmlError> warnings;
        connect(&qml, &QQmlEngine::warnings, this,
                [&warnings](const QList<QQmlError>& errs) { warnings.append(errs); });
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    ButtonGroup {
        id: profileGroup
        buttons: [debugRadio, releaseRadio, sizeRadio]
    }
    Column {
        RadioButton {
            id: debugRadio
            objectName: "debugRadio"
            text: "Debug"
            buttonGroup: profileGroup
            checked: true
        }
        RadioButton {
            id: releaseRadio
            objectName: "releaseRadio"
            text: "Release"
            buttonGroup: profileGroup
        }
        RadioButton {
            id: sizeRadio
            objectName: "sizeRadio"
            text: "MinSizeRel"
            buttonGroup: profileGroup
        }
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        QVERIFY2(warnings.isEmpty(),
                 qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
        auto* debugRadio = terminal->findChild<Item*>("debugRadio");
        auto* releaseRadio = terminal->findChild<Item*>("releaseRadio");
        auto* sizeRadio = terminal->findChild<Item*>("sizeRadio");
        QVERIFY(debugRadio && releaseRadio && sizeRadio);
        QVERIFY(debugRadio->property("checked").toBool());
        QVERIFY(!releaseRadio->property("checked").toBool());
        QVERIFY(!sizeRadio->property("checked").toBool());

        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 6));
        QTRY_VERIFY(engine->frameSequence() > 0);
        const QString text = frameText(engine);
        QVERIFY2(text.contains(QStringLiteral("(*) Debug")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("( ) Release")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("( ) MinSizeRel")), qPrintable(text));
    }

    void comboBoxBehaviour() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property int lastActivated: -1
    ComboBox {
        objectName: "combo"
        x: 0; y: 0; width: 20
        focus: true
        model: ["Alpha", "Beta", "Gamma"]
        onActivated: index => root.lastActivated = index
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 10));
        auto* combo = terminal->findChild<Item*>("combo");
        QVERIFY(combo);
        QCOMPARE(combo->property("count").toInt(), 3);
        QCOMPARE(combo->property("currentIndex").toInt(), 0);
        QCOMPARE(combo->property("currentText").toString(), QStringLiteral("Alpha"));
        QVERIFY(!combo->property("opened").toBool());

        // Down arrow when closed steps currentIndex and emits activated
        engine->handleKeyInput(Qt::Key_Down, QString(), Qt::NoModifier);
        QCOMPARE(combo->property("currentIndex").toInt(), 1);
        QCOMPARE(combo->property("currentText").toString(), QStringLiteral("Beta"));
        QCOMPARE(terminal->property("lastActivated").toInt(), 1);

        // Enter opens the popup; Down moves to index 2; Enter accepts and closes
        quint64 seq = engine->frameSequence();
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QVERIFY(combo->property("opened").toBool());
        QTRY_VERIFY(engine->frameSequence() > seq);
        {
            const auto frame = engine->currentFrame();
            QVERIFY(frame);
            // Popup sits at y=1..5 with border at x=0 and x=19; inner option rows are x=1..18.
            // Row index 1 ("▸ Beta") is at y=3 and must be reversed across the full row width.
            for (int x = 1; x <= 18; ++x) {
                QVERIFY2((frame->cellAt(x, 3).attributes & TextAttribute::Reversed) !=
                             TextAttribute::None,
                         qPrintable(QStringLiteral("Expected Reversed at x=%1").arg(x)));
                QVERIFY2((frame->cellAt(x, 2).attributes & TextAttribute::Reversed) ==
                             TextAttribute::None,
                         qPrintable(QStringLiteral("Unexpected Reversed at x=%1 on row 0").arg(x)));
            }
        }
        engine->handleKeyInput(Qt::Key_Down, QString(), Qt::NoModifier);
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QVERIFY(!combo->property("opened").toBool());
        QCOMPARE(combo->property("currentIndex").toInt(), 2);
        QCOMPARE(combo->property("currentText").toString(), QStringLiteral("Gamma"));
        QCOMPARE(terminal->property("lastActivated").toInt(), 2);
    }

    void spinBoxBehaviour() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property int modifications: 0
    SpinBox {
        objectName: "spin"
        x: 0; y: 0; width: 16
        from: 10; to: 30; stepSize: 5; value: 20
        suffix: " ms"
        focus: true
        onValueModified: root.modifications++
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 6));
        auto* spin = terminal->findChild<Item*>("spin");
        QVERIFY(spin);
        QCOMPARE(spin->property("value").toInt(), 20);
        QCOMPARE(spin->property("displayText").toString(), QStringLiteral("20 ms"));

        engine->handleKeyInput(Qt::Key_Up, QString(), Qt::NoModifier);
        QCOMPARE(spin->property("value").toInt(), 25);
        QCOMPARE(terminal->property("modifications").toInt(), 1);

        engine->handleKeyInput(Qt::Key_Up, QString(), Qt::NoModifier);
        QCOMPARE(spin->property("value").toInt(), 30);
        engine->handleKeyInput(Qt::Key_Up, QString(), Qt::NoModifier);
        QCOMPARE(spin->property("value").toInt(), 30); // clamped at `to`

        // Click left half decreases, right half increases
        engine->handleMouseInput(0, 1, 0, false);
        engine->handleMouseInput(0, 1, 0, true);
        QCOMPARE(spin->property("value").toInt(), 25);
        QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
        QVERIFY2(frameText(engine).contains(QStringLiteral("25 ms")),
                 qPrintable(frameText(engine)));
        engine->handleMouseInput(0, 14, 0, false);
        engine->handleMouseInput(0, 14, 0, true);
        QCOMPARE(spin->property("value").toInt(), 30);
        QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
        QVERIFY2(frameText(engine).contains(QStringLiteral("30 ms")),
                 qPrintable(frameText(engine)));
    }

    void comboBoxAbstractItemModel() {
        QQmlEngine qml;
        CustomRoleListModel customModel;
        QStringListModel stringModel({QStringLiteral("One"), QStringLiteral("Two")});
        qml.rootContext()->setContextProperty(QStringLiteral("cppCustomModel"), &customModel);
        qml.rootContext()->setContextProperty(QStringLiteral("cppStringModel"), &stringModel);

        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    ComboBox {
        objectName: "customCombo"
        x: 0; y: 0; width: 24
        focus: true
        model: cppCustomModel
        textRole: "label"
    }
    ComboBox {
        objectName: "stringCombo"
        x: 0; y: 2; width: 20
        model: cppStringModel
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(32, 12));

        auto* customCombo = terminal->findChild<Item*>("customCombo");
        auto* stringCombo = terminal->findChild<Item*>("stringCombo");
        QVERIFY(customCombo);
        QVERIFY(stringCombo);

        QCOMPARE(customCombo->property("count").toInt(), 2);
        QCOMPARE(customCombo->property("currentText").toString(), QStringLiteral("Production"));
        QCOMPARE(stringCombo->property("count").toInt(), 2);
        QCOMPARE(stringCombo->property("currentText").toString(), QStringLiteral("One"));

        QVariant foundIndex;
        QVERIFY(QMetaObject::invokeMethod(customCombo, "find", Q_RETURN_ARG(QVariant, foundIndex),
                                          Q_ARG(QVariant, QStringLiteral("Staging"))));
        QCOMPARE(foundIndex.toInt(), 1);

        // Live dataChanged updates currentText
        customModel.renameRow(0, QStringLiteral("Prod-EU"));
        QCOMPARE(customCombo->property("currentText").toString(), QStringLiteral("Prod-EU"));

        // Live rowsInserted updates count and popup options
        customModel.appendEntry(QStringLiteral("Development"), QStringLiteral("dev"));
        QCOMPARE(customCombo->property("count").toInt(), 3);

        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QVERIFY(customCombo->property("opened").toBool());
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("Development")));
        engine->handleKeyInput(Qt::Key_Down, QString(), Qt::NoModifier);
        engine->handleKeyInput(Qt::Key_Down, QString(), Qt::NoModifier);
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QVERIFY(!customCombo->property("opened").toBool());
        QCOMPARE(customCombo->property("currentIndex").toInt(), 2);
        QCOMPARE(customCombo->property("currentText").toString(), QStringLiteral("Development"));
    }

    void comboBoxAndSpinBoxCustomization() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    ComboBox {
        id: customCombo
        objectName: "customCombo"
        x: 0; y: 0; width: 22
        focus: true
        model: ["Alpha", "Beta"]
        contentItem: Text {
            text: ">> " + customCombo.currentText
        }
        indicator: Text {
            text: customCombo.opened ? "▲" : "▼"
        }
        delegate: Text {
            required property int index
            required property var modelData
            width: 20
            height: 1
            text: "* " + String(modelData)
        }
    }
    SpinBox {
        id: customSpin
        objectName: "customSpin"
        x: 0; y: 2; width: 16
        value: 42
        downIndicator: Text { text: "◄" }
        contentItem: Text {
            text: "<" + customSpin.displayText + ">"
            horizontalAlignment: Qt.AlignHCenter
        }
        upIndicator: Text { text: "►" }
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 10));
        QTRY_VERIFY(engine->frameSequence() > 0);
        QString text = frameText(engine);
        QVERIFY2(text.contains(QStringLiteral(">> Alpha")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("▼")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("◄")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("<42>")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("►")), qPrintable(text));

        // Open custom ComboBox to verify custom delegate rendering
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("* Alpha")));
        QVERIFY2(frameText(engine).contains(QStringLiteral("* Beta")),
                 qPrintable(frameText(engine)));
    }

    void fullBoxHitAreas() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property int compactClicks: 0
    property int borderedClicks: 0
    Button {
        objectName: "compactBtn"
        x: 0; y: 0; width: 8; height: 1
        padding: 2
        text: "OK"
        onClicked: root.compactClicks++
    }
    Button {
        objectName: "borderedBtn"
        x: 10; y: 0; width: 10; height: 3
        text: "Save"
        onClicked: root.borderedClicks++
    }
    ComboBox {
        objectName: "borderedCombo"
        x: 0; y: 4; width: 16; height: 3
        border.style: Border.Single
        model: ["One", "Two"]
    }
    SpinBox {
        objectName: "borderedSpin"
        x: 20; y: 4; width: 14; height: 3
        border.style: Border.Single
        value: 5
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(40, 12));
        QTRY_VERIFY(engine->frameSequence() > 0);

        // 1-row Button padding cell (x=0, y=0) and 3-row Button outer border cells fire clicked()
        engine->handleMouseInput(0, 0, 0, false);
        engine->handleMouseInput(0, 0, 0, true);
        QCOMPARE(terminal->property("compactClicks").toInt(), 1);

        engine->handleMouseInput(0, 10, 0, false); // top-left corner border
        engine->handleMouseInput(0, 10, 0, true);
        QCOMPARE(terminal->property("borderedClicks").toInt(), 1);

        engine->handleMouseInput(0, 19, 2, false); // bottom-right corner border
        engine->handleMouseInput(0, 19, 2, true);
        QCOMPARE(terminal->property("borderedClicks").toInt(), 2);

        // Clicking top border of bordered ComboBox opens popup; close it afterward
        auto* combo = terminal->findChild<Item*>("borderedCombo");
        QVERIFY(combo);
        engine->handleMouseInput(0, 2, 4, false);
        engine->handleMouseInput(0, 2, 4, true);
        QVERIFY(combo->property("opened").toBool());
        engine->handleKeyInput(Qt::Key_Escape, QString(), Qt::NoModifier);
        QVERIFY(!combo->property("opened").toBool());

        // Clicking top-right border of bordered SpinBox increments value
        auto* spin = terminal->findChild<Item*>("borderedSpin");
        QVERIFY(spin);
        engine->handleMouseInput(0, 33, 4, false);
        engine->handleMouseInput(0, 33, 4, true);
        QCOMPARE(spin->property("value").toInt(), 6);
    }

    void sparklineNegativeInvertedAndTransparent() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Text { x: 0; y: 0; text: "ZZZZ" }
    Sparkline {
        objectName: "negSpark"
        x: 0; y: 0; width: 3; height: 2
        filled: true
        from: -10; to: 0
        values: [-10, -5, 0]
    }
    Sparkline {
        objectName: "invSpark"
        x: 6; y: 0; width: 3; height: 1
        from: 10; to: 5
        values: [2, 6, 10]
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(16, 4));
        QTRY_VERIFY(engine->frameSequence() > 0);
        const auto grid = engine->currentFrame();
        QVERIFY(grid.has_value());

        // Transparent Sparkline leaves upper row at x=0 (-10 -> bottom-only bar) untouched ("Z")
        QCOMPARE(grid->cellAt(0, 0).character(), QByteArrayView("Z"));
        // And x=3 (past width=3) stays "Z"
        QCOMPARE(grid->cellAt(3, 0).character(), QByteArrayView("Z"));
        // Negative range scales -10 < -5 < 0 instead of clamping all values to 0
        QCOMPARE(grid->cellAt(2, 0).character(), QByteArrayView("█"));
        QCOMPARE(grid->cellAt(2, 1).character(), QByteArrayView("█"));

        // Inverted range (from >= to) auto-scales [2, 6, 10]
        QCOMPARE(grid->cellAt(6, 0).character(), QByteArrayView("▁"));
        QCOMPARE(grid->cellAt(8, 0).character(), QByteArrayView("█"));
    }

    void toolTipWordWrapAndTimeoutReset() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Item {
        id: host
        objectName: "host"
        readonly property bool tipVisible: ToolTip.visible
        x: 0; y: 0; width: 6; height: 1
        ToolTip.timeout: 40
        ToolTip.text: "alpha beta gamma"
        ToolTip.visible: true
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        // Narrow 14-column viewport triggers WordWrap inside ToolTip's label
        engine->setTestViewportSize(QSize(14, 10));
        auto* host = terminal->findChild<Item*>("host");
        QVERIFY(host);
        QVERIFY(host->property("tipVisible").toBool());
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("alpha")));
        const QString wrappedFrame = frameText(engine);
        const QStringList tipRows = wrappedFrame.split('\n');
        int alphaRow = -1;
        int gammaRow = -1;
        for (int r = 0; r < tipRows.size(); ++r) {
            if (tipRows[r].contains(QStringLiteral("alpha"))) alphaRow = r;
            if (tipRows[r].contains(QStringLiteral("gamma"))) gammaRow = r;
        }
        QVERIFY2(alphaRow >= 0 && gammaRow >= 0, qPrintable(wrappedFrame));
        QVERIFY2(gammaRow > alphaRow,
                 qPrintable(QStringLiteral("Expected ToolTip to wrap across rows (alpha=%1, "
                                           "gamma=%2):\n%3")
                                .arg(alphaRow)
                                .arg(gammaRow)
                                .arg(wrappedFrame)));

        // Advance virtual clock past ToolTip.timeout (40 ms) to hide the tip deterministically
        Clock::instance()->advanceTo(Clock::instance()->elapsed() + 45);
        QVERIFY(!host->property("tipVisible").toBool());
        QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
        QVERIFY(!frameText(engine).contains(QStringLiteral("alpha")));

        // Moving the mouse over the parent must NOT re-open an explicit non-hover ToolTip
        engine->handleMouseInput(3, 1, 0, false, true);
        QCoreApplication::processEvents();
        QVERIFY(!host->property("tipVisible").toBool());
    }

    void comboBoxOpaquePopupAndFlipUp() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Text { x: 0; y: 2; text: "UNDERNEATH_NOISE_TEXT" }
    ComboBox {
        objectName: "topCombo"
        x: 0; y: 0; width: 16
        model: ["Hi", "Lo"]
    }
    ComboBox {
        objectName: "bottomCombo"
        x: 0; y: 8; width: 16
        model: ["North", "South", "East"]
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(28, 10));
        QTRY_VERIFY(engine->frameSequence() > 0);

        auto* topCombo = terminal->findChild<Item*>("topCombo");
        auto* bottomCombo = terminal->findChild<Item*>("bottomCombo");
        QVERIFY(topCombo && bottomCombo);

        QVERIFY(QMetaObject::invokeMethod(topCombo, "open"));
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("Lo")));
        const auto grid1 = engine->currentFrame();
        QVERIFY(grid1.has_value());
        // Cell x=10, y=2 is inside topCombo's popup (x=0..15) after "▸ Hi": must occlude noise
        QCOMPARE(grid1->cellAt(10, 2).character(), QByteArrayView(" "));
        QVERIFY(QMetaObject::invokeMethod(topCombo, "close"));

        // Opening bottomCombo at y=8 in a 10-row viewport flips popup upward so options fit
        QVERIFY(QMetaObject::invokeMethod(bottomCombo, "open"));
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("East")));
        QVERIFY2(frameText(engine).contains(QStringLiteral("South")),
                 qPrintable(frameText(engine)));
    }

    void radioButtonGroupSelfRegistration() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    ButtonGroup { id: grp; objectName: "grp" }
    Column {
        RadioButton { objectName: "r1"; text: "A"; buttonGroup: grp; checked: true }
        RadioButton { objectName: "r2"; text: "B"; buttonGroup: grp }
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(20, 6));
        QTRY_VERIFY(engine->frameSequence() > 0);

        auto* r1 = terminal->findChild<Item*>("r1");
        auto* r2 = terminal->findChild<Item*>("r2");
        QVERIFY(r1 && r2);
        QVERIFY(r1->property("checked").toBool());
        QVERIFY(!r2->property("checked").toBool());

        // Clicking r2 checks r2 and unchecks r1 through self-registered ButtonGroup
        engine->handleMouseInput(0, 1, 1, false);
        engine->handleMouseInput(0, 1, 1, true);
        QVERIFY(r2->property("checked").toBool());
        QVERIFY(!r1->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
        const QString rendered = frameText(engine);
        QVERIFY2(rendered.contains(QStringLiteral("( ) A")), qPrintable(rendered));
        QVERIFY2(rendered.contains(QStringLiteral("(*) B")), qPrintable(rendered));
    }

    void progressBarSmoothGradient() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    ProgressBar {
        width: 5
        value: 1.0
        gradient: Gradient {
            GradientStop { position: 0.0; color: QmlTui.rgba(1, 0, 0, 1) }
            GradientStop { position: 1.0; color: QmlTui.rgba(0, 0, 1, 1) }
        }
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(10, 3));
        QTRY_VERIFY(engine->frameSequence() > 0);
        const auto grid = engine->currentFrame();
        QVERIFY(grid.has_value());

        const uint32_t c0 = grid->cellAt(0, 0).fgColor;
        const uint32_t c2 = grid->cellAt(2, 0).fgColor;
        const uint32_t c4 = grid->cellAt(4, 0).fgColor;
        QCOMPARE(c0, 0xffff0000u);
        QCOMPARE(c4, 0xff0000ffu);
        // Middle cell is smoothly interpolated (both red and blue channels > 64)
        QVERIFY(((c2 >> 16) & 0xffu) > 64u);
        QVERIFY((c2 & 0xffu) > 64u);
    }

    void stackViewInitialReplaceAndFocusRestore() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Component {
        id: firstPage
        FocusScope {
            objectName: "page1"
            Button { objectName: "page1Btn"; text: "First"; focus: true }
        }
    }
    Component {
        id: secondPage
        FocusScope {
            objectName: "page2"
            Button { objectName: "page2Btn"; text: "Second"; focus: true }
        }
    }
    Component {
        id: replacedPage
        Text { objectName: "pageReplaced"; text: "Replaced" }
    }
    StackView {
        id: stack
        objectName: "stack"
        anchors.fill: parent
        focus: true
        initialItem: firstPage
    }
    function pushSecond() { stack.push(secondPage); }
    function popTop() { stack.pop(); }
    function replaceTop() { stack.replace(replacedPage); }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 8));
        QTRY_VERIFY(engine->frameSequence() > 0);

        auto* stack = terminal->findChild<Item*>("stack");
        auto* page1Btn = terminal->findChild<Item*>("page1Btn");
        QVERIFY(stack && page1Btn);
        QCOMPARE(stack->property("depth").toInt(), 1);
        QVERIFY(page1Btn->activeFocus());
        QVERIFY(frameText(engine).contains(QStringLiteral("First")));

        QVERIFY(QMetaObject::invokeMethod(terminal, "pushSecond"));
        QCOMPARE(stack->property("depth").toInt(), 2);
        auto* page2Btn = terminal->findChild<Item*>("page2Btn");
        QVERIFY(page2Btn && page2Btn->activeFocus());
        QVERIFY(!page1Btn->activeFocus());

        // Popping page 2 restores active focus to page1Btn
        QVERIFY(QMetaObject::invokeMethod(terminal, "popTop"));
        QCOMPARE(stack->property("depth").toInt(), 1);
        QVERIFY(page1Btn->activeFocus());

        // replace() swaps the current top without growing depth
        QVERIFY(QMetaObject::invokeMethod(terminal, "replaceTop"));
        QCOMPARE(stack->property("depth").toInt(), 1);
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("Replaced")));
    }

    void tabBarClipImplicitWidthAndFocus() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Item {
        x: 0; y: 0; width: 6; height: 1
        clip: true
        TabBar {
            objectName: "tabs"
            tabs: ["Alpha", "Beta"]
            focus: true
        }
    }
    TabBar {
        objectName: "emptyTabs"
        y: 2
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(24, 4));
        QTRY_VERIFY(engine->frameSequence() > 0);

        auto* tabs = terminal->findChild<Item*>("tabs");
        auto* emptyTabs = terminal->findChild<Item*>("emptyTabs");
        QVERIFY(tabs && emptyTabs);
        QVERIFY(tabs->implicitWidth() > 6);
        QCOMPARE(emptyTabs->implicitWidth(), 0);

        const auto grid = engine->currentFrame();
        QVERIFY(grid.has_value());
        // Active focus adds Underline on active tab cells inside clipRect (x < 6)
        QVERIFY((grid->cellAt(1, 0).attributes & TextAttribute::Underline) != TextAttribute::None);
        // Clip container (width: 6) prevents TabBar from painting at x >= 6
        QCOMPARE(grid->cellAt(6, 0).character(), QByteArrayView(" "));
        QCOMPARE(grid->cellAt(10, 0).character(), QByteArrayView(" "));
    }

    void panelClipSliderRightmostAndDialogWrap() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Panel {
        x: 0; y: 0; width: 8; height: 3
        title: Text { text: "VeryLongPanelTitle" }
    }
    Slider {
        objectName: "zeroStepSlider"
        x: 0; y: 4; width: 10
        showValue: false
        from: 0; to: 100; stepSize: 0
    }
    Dialog {
        objectName: "dlg"
        width: 20
        title: "Notice"
        message: "This dialog message wraps cleanly onto multiple lines"
        textColor: "yellow"
        visible: true
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(30, 14));
        QTRY_VERIFY(engine->frameSequence() > 0);

        // Close modal dialog first to inspect Panel & click Slider
        auto* dlg = terminal->findChild<Item*>("dlg");
        QVERIFY(dlg);
        const QString dialogFrame = frameText(engine);
        QVERIFY2(dialogFrame.contains(QStringLiteral("cleanly")), qPrintable(dialogFrame));
        QVERIFY2(dialogFrame.contains(QStringLiteral("lines")), qPrintable(dialogFrame));
        dlg->setProperty("visible", false);
        QTRY_VERIFY(!frameText(engine).contains(QStringLiteral("cleanly")));

        const auto grid = engine->currentFrame();
        QVERIFY(grid.has_value());
        // Panel top-right border corner at x=7, y=0 is preserved despite long title
        const QByteArray corner = grid->cellAt(7, 0).character().toByteArray();
        QVERIFY2(corner == "┐" || corner == "╮", corner.constData());

        // Clicking rightmost cell (x=9) of width-10 Slider reaches `to` (100.0) without NaN
        auto* slider = terminal->findChild<Item*>("zeroStepSlider");
        QVERIFY(slider);
        engine->handleMouseInput(0, 9, 4, false);
        engine->handleMouseInput(0, 9, 4, true);
        QCOMPARE(slider->property("value").toDouble(), 100.0);
    }

    void buttonColorAndBorderColorSurviveFocusAndDisabled() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Button {
        objectName: "styledBtn"
        width: 8
        height: 3
        text: "OK"
        color: "navy"
        borderColor: "cyan"
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(20, 6));
        QTRY_VERIFY(engine->frameSequence() > 0);

        auto* btn = terminal->findChild<Item*>("styledBtn");
        QVERIFY(btn);
        const uint32_t expectedBg = Color(QStringLiteral("navy")).argb32();
        const uint32_t expectedBorder = Color(QStringLiteral("cyan")).argb32();

        const auto initial = engine->currentFrame();
        QVERIFY(initial.has_value());
        QCOMPARE(initial->cellAt(0, 0).fgColor, expectedBorder);
        QCOMPARE(initial->cellAt(0, 0).bgColor, expectedBg);
        QCOMPARE(initial->cellAt(1, 1).bgColor, expectedBg);

        btn->forceActiveFocus();
        engine->requestRender();
        const int seqFocus = engine->frameSequence();
        QTRY_VERIFY(engine->frameSequence() > seqFocus);
        const auto focused = engine->currentFrame();
        QVERIFY(focused.has_value());
        QCOMPARE(focused->cellAt(0, 0).fgColor, expectedBorder);
        QCOMPARE(focused->cellAt(0, 0).character().toByteArray(), QByteArray("╔"));

        btn->setEnabled(false);
        const int seqDisabled = engine->frameSequence();
        QTRY_VERIFY(engine->frameSequence() > seqDisabled);
        const auto disabled = engine->currentFrame();
        QVERIFY(disabled.has_value());
        QCOMPARE(disabled->cellAt(0, 0).fgColor, expectedBorder);
        QVERIFY((disabled->cellAt(0, 0).attributes & TextAttribute::Dim) != TextAttribute::None);
    }

    void comboBoxSelectionColorOverrides() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    ComboBox {
        objectName: "combo"
        x: 0; y: 0; width: 18
        focus: true
        model: ["Alpha", "Beta"]
        popupColor: "navy"
        selectedTextColor: "yellow"
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(24, 8));
        auto* combo = terminal->findChild<Item*>("combo");
        QVERIFY(combo);

        quint64 seq = engine->frameSequence();
        QVERIFY(QMetaObject::invokeMethod(combo, "open"));
        QTRY_VERIFY(engine->frameSequence() > seq);
        {
            const auto frame = engine->currentFrame();
            QVERIFY(frame.has_value());
            // Highlighted row 0 is at y=2, x=1..16: selectedTextColor alone must NOT reverse fg/bg
            QCOMPARE(frame->cellAt(3, 2).fgColor, Color(QStringLiteral("yellow")).argb32());
            QCOMPARE(frame->cellAt(3, 2).bgColor, Color(QStringLiteral("navy")).argb32());
            QVERIFY((frame->cellAt(3, 2).attributes & TextAttribute::Reversed) ==
                    TextAttribute::None);
            // Non-highlighted row 1 at y=3 keeps default textColor and popupColor
            QCOMPARE(frame->cellAt(3, 3).fgColor, 0u);
            QCOMPARE(frame->cellAt(3, 3).bgColor, Color(QStringLiteral("navy")).argb32());
        }

        // Explicit selectionColor: "default" (QmlTui.defaultColor) also disables reverse video
        seq = engine->frameSequence();
        combo->setProperty("selectedTextColor", QVariant::fromValue(Color(Color::Invalid)));
        combo->setProperty("selectionColor", QVariant::fromValue(Color(Color::Default)));
        QTRY_VERIFY(engine->frameSequence() > seq);
        {
            const auto frame = engine->currentFrame();
            QVERIFY(frame.has_value());
            QCOMPARE(frame->cellAt(3, 2).fgColor, 0u);
            QCOMPARE(frame->cellAt(3, 2).bgColor, 0u);
            QVERIFY((frame->cellAt(3, 2).attributes & TextAttribute::Reversed) ==
                    TextAttribute::None);
        }

        // Clearing selectionColor back to invalidColor restores SGR reverse video
        seq = engine->frameSequence();
        combo->setProperty("selectionColor", QVariant::fromValue(Color(Color::Invalid)));
        QTRY_VERIFY(engine->frameSequence() > seq);
        {
            const auto frame = engine->currentFrame();
            QVERIFY(frame.has_value());
            QVERIFY((frame->cellAt(3, 2).attributes & TextAttribute::Reversed) !=
                    TextAttribute::None);
        }
    }

    void comboBoxPreservesCurrentIndexBindingAndDisabledClosesPopup() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property var items: []
    property int selectedIdx: 2
    property int activatedCount: 0
    ComboBox {
        objectName: "boundCombo"
        x: 0; y: 0; width: 20
        currentIndex: root.selectedIdx
        model: root.items
    }
    ComboBox {
        objectName: "defaultCombo"
        x: 0; y: 2; width: 20
        model: ["Alpha", "Beta", "Gamma"]
        onActivated: root.activatedCount++
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(28, 10));
        QTRY_VERIFY(engine->frameSequence() > 0);

        auto* boundCombo = terminal->findChild<Item*>("boundCombo");
        auto* defaultCombo = terminal->findChild<Item*>("defaultCombo");
        QVERIFY(boundCombo && defaultCombo);

        // Bound currentIndex survives empty model at startup and subsequent model updates
        QCOMPARE(boundCombo->property("currentIndex").toInt(), 2);
        QCOMPARE(boundCombo->property("currentText").toString(), QString());

        quint64 seq = engine->frameSequence();
        terminal->setProperty("items", QVariantList{"Alpha", "Beta", "Gamma"});
        QTRY_VERIFY(engine->frameSequence() > seq);
        QCOMPARE(boundCombo->property("currentIndex").toInt(), 2);
        QCOMPARE(boundCombo->property("currentText").toString(), QStringLiteral("Gamma"));
        QVERIFY2(frameText(engine).contains(QStringLiteral("Gamma")),
                 qPrintable(frameText(engine)));

        seq = engine->frameSequence();
        terminal->setProperty("selectedIdx", 1);
        QTRY_VERIFY(engine->frameSequence() > seq);
        QCOMPARE(boundCombo->property("currentIndex").toInt(), 1);
        QCOMPARE(boundCombo->property("currentText").toString(), QStringLiteral("Beta"));
        QVERIFY2(frameText(engine).contains(QStringLiteral("Beta")), qPrintable(frameText(engine)));

        // Clearing and repopulating model must still preserve external binding on currentIndex
        terminal->setProperty("items", QVariantList{});
        QCOMPARE(boundCombo->property("currentText").toString(), QString());
        terminal->setProperty("items", QVariantList{"One", "Two", "Three"});
        terminal->setProperty("selectedIdx", 0);
        QCOMPARE(boundCombo->property("currentIndex").toInt(), 0);
        QCOMPARE(boundCombo->property("currentText").toString(), QStringLiteral("One"));

        // Default unbound ComboBox keeps default clamping after selectIndex()
        QVERIFY(QMetaObject::invokeMethod(defaultCombo, "selectIndex", Q_ARG(QVariant, 2)));
        QCOMPARE(defaultCombo->property("currentIndex").toInt(), 2);
        defaultCombo->setProperty("model", QVariantList{"Only"});
        QCOMPARE(defaultCombo->property("currentIndex").toInt(), 0);
        defaultCombo->setProperty("model", QVariantList{});
        QCOMPARE(defaultCombo->property("currentIndex").toInt(), -1);
        defaultCombo->setProperty("model", QVariantList{"First", "Second"});
        QCOMPARE(defaultCombo->property("currentIndex").toInt(), 0);

        // Disabling an open ComboBox immediately closes its dropdown popup
        seq = engine->frameSequence();
        QVERIFY(QMetaObject::invokeMethod(defaultCombo, "open"));
        QVERIFY(defaultCombo->property("opened").toBool());
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("Second")));

        seq = engine->frameSequence();
        defaultCombo->setEnabled(false);
        QVERIFY(!defaultCombo->property("opened").toBool());
        QTRY_VERIFY(engine->frameSequence() > seq);
        QVERIFY2(!frameText(engine).contains(QStringLiteral("Second")),
                 qPrintable(frameText(engine)));
    }

    void progressBarGradientTrackDimmingAndTrackColorDefault() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    Column {
        ProgressBar {
            objectName: "gradBar"
            width: 10
            value: 0.5
            color: "cyan"
            thresholds: [
                { value: 0.5, color: "red" },
                { value: 1.0, color: "lime" }
            ]
        }
        ProgressBar {
            objectName: "plainBar"
            width: 10
            value: 0.5
            color: "cyan"
            trackColor: "default"
        }
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(16, 4));
        QTRY_VERIFY(engine->frameSequence() > 0);

        auto* gradBar = terminal->findChild<Item*>("gradBar");
        QVERIFY(gradBar);
        const uint32_t cyanArgb = Color(QStringLiteral("cyan")).argb32();
        const uint32_t redArgb = Color(QStringLiteral("red")).argb32();

        {
            const auto grid = engine->currentFrame();
            QVERIFY(grid.has_value());
            // Gradient bar with explicit `color` and unset `trackColor` dims empty cells in `color`
            QCOMPARE(grid->cellAt(0, 0).fgColor, redArgb);
            QCOMPARE(grid->cellAt(6, 0).fgColor, cyanArgb);
            QVERIFY((grid->cellAt(6, 0).attributes & TextAttribute::Dim) != TextAttribute::None);

            // Plain bar with explicit `trackColor: "default"` paints empty cells in default ink,
            // undimmed
            QCOMPARE(grid->cellAt(0, 1).fgColor, cyanArgb);
            QCOMPARE(grid->cellAt(6, 1).fgColor, 0u);
            QVERIFY((grid->cellAt(6, 1).attributes & TextAttribute::Dim) == TextAttribute::None);
        }

        // Setting `trackColor: QmlTui.defaultColor` on gradient bar overrides `color` to default
        // ink, undimmed
        quint64 seq = engine->frameSequence();
        gradBar->setProperty("trackColor", QVariant::fromValue(Color(Color::Default)));
        QTRY_VERIFY(engine->frameSequence() > seq);
        {
            const auto grid = engine->currentFrame();
            QVERIFY(grid.has_value());
            QCOMPARE(grid->cellAt(6, 0).fgColor, 0u);
            QVERIFY((grid->cellAt(6, 0).attributes & TextAttribute::Dim) == TextAttribute::None);
        }
    }

    void dialogEnterGuardsAcceptButton() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    property int acceptedCount: 0
    Dialog {
        objectName: "dlg"
        title: "Confirm"
        message: "Proceed?"
        showRejectButton: false
        onAccepted: root.acceptedCount++
    }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(40, 12));

        auto* dlg = terminal->findChild<Item*>("dlg");
        QVERIFY(dlg);

        // Locate acceptButton inside the Dialog
        Item* acceptBtn = nullptr;
        for (Item* btn : dlg->findChildren<Item*>()) {
            if (btn->property("text").toString() == QStringLiteral("OK")) {
                acceptBtn = btn;
                break;
            }
        }
        QVERIFY(acceptBtn);

        QVERIFY(QMetaObject::invokeMethod(dlg, "open"));
        QTRY_VERIFY(frameText(engine).contains(QStringLiteral("Proceed?")));

        // 1. Disabled acceptButton must ignore Enter
        acceptBtn->setEnabled(false);
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        engine->handleKeyInput(Qt::Key_Enter, QStringLiteral("\r"), Qt::NoModifier);
        QCOMPARE(terminal->property("acceptedCount").toInt(), 0);
        QVERIFY(dlg->visible());

        // 2. Hidden acceptButton must ignore Enter
        acceptBtn->setEnabled(true);
        acceptBtn->setVisible(false);
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QCOMPARE(terminal->property("acceptedCount").toInt(), 0);
        QVERIFY(dlg->visible());

        // 3. Disabled Dialog must ignore Enter
        acceptBtn->setVisible(true);
        dlg->setEnabled(false);
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QCOMPARE(terminal->property("acceptedCount").toInt(), 0);
        QVERIFY(dlg->visible());

        // 4. Restoring enabled + visible allows Enter to accept and close Dialog
        dlg->setEnabled(true);
        quint64 seq = engine->frameSequence();
        engine->handleKeyInput(Qt::Key_Return, QStringLiteral("\r"), Qt::NoModifier);
        QCOMPARE(terminal->property("acceptedCount").toInt(), 1);
        QVERIFY(!dlg->visible());
        QTRY_VERIFY(engine->frameSequence() > seq);
        QVERIFY2(!frameText(engine).contains(QStringLiteral("Proceed?")),
                 qPrintable(frameText(engine)));
    }

    void panelResizeSliderPaddingGroupRemovalAndCustomBackground() {
        QQmlEngine qml;
        Terminal* terminal = nullptr;
        auto object = load(qml, R"(
Terminal {
    id: root
    Panel {
        id: resizablePanel
        objectName: "resizablePanel"
        x: 0; y: 0; width: 24; height: 3
        title: Rectangle {
            objectName: "customTitle"
            width: 10; height: 1
            color: "blue"
        }
    }
    Slider {
        objectName: "paddedSlider"
        x: 0; y: 4; width: 14; height: 3
        leftPadding: 2; rightPadding: 2
        showValue: false
        from: 0; to: 100; stepSize: 10
    }
    ButtonGroup { id: dynGroup; objectName: "dynGroup"; buttons: [rb1, rb2] }
    RadioButton { id: rb1; objectName: "rb1"; x: 0; y: 8; text: "R1"; checked: true }
    RadioButton { id: rb2; objectName: "rb2"; x: 0; y: 9; text: "R2" }
    ComboBox {
        objectName: "bgCombo"
        x: 16; y: 0; width: 14; height: 3
        model: ["One", "Two"]
        background: Rectangle { objectName: "comboBg"; color: "navy"; border.style: Border.Single }
    }
    SpinBox {
        objectName: "bgSpin"
        x: 16; y: 4; width: 14; height: 3
        value: 7
        background: Rectangle { objectName: "spinBg"; color: "navy"; border.style: Border.Single }
    }
    function detachRb2() { dynGroup.buttons = [rb1]; }
}
)",
                           &terminal);
        QVERIFY(terminal);
        auto* engine = terminal->engine();
        engine->setTestViewportSize(QSize(34, 12));
        QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));

        // 1. Panel shrinking below explicit slot width then regrowing restores original width (10).
        auto* panel = terminal->findChild<Item*>("resizablePanel");
        auto* title = terminal->findChild<Item*>("customTitle");
        QVERIFY(panel && title);
        QCOMPARE(title->width(), 10);
        panel->setWidth(8);
        QCOMPARE(title->width(), 3);
        panel->setWidth(24);
        QCOMPARE(title->width(), 10);

        // 2. Slider with left/right padding maps clicks within inner padded track [2..11].
        auto* slider = terminal->findChild<Item*>("paddedSlider");
        QVERIFY(slider);
        engine->handleMouseInput(0, 2, 5, false); // left edge of inner track -> 0
        engine->handleMouseInput(0, 2, 5, true);
        QCOMPARE(slider->property("value").toDouble(), 0.0);
        engine->handleMouseInput(0, 11, 5, false); // right edge of inner track -> 100
        engine->handleMouseInput(0, 11, 5, true);
        QCOMPARE(slider->property("value").toDouble(), 100.0);

        // 3. Removing a RadioButton from ButtonGroup.buttons unregisters it so checking it
        // no longer unchecks the remaining member.
        auto* rb1 = terminal->findChild<Item*>("rb1");
        auto* rb2 = terminal->findChild<Item*>("rb2");
        QVERIFY(rb1 && rb2);
        QVERIFY(QMetaObject::invokeMethod(terminal, "detachRb2"));
        rb2->setProperty("checked", true);
        QVERIFY(rb1->property("checked").toBool());
        QVERIFY(rb2->property("checked").toBool());

        // 4. ComboBox and SpinBox custom background preserves border and fills control rect.
        auto* comboBg = terminal->findChild<Rectangle*>("comboBg");
        auto* spinBg = terminal->findChild<Rectangle*>("spinBg");
        QVERIFY(comboBg && spinBg);
        QCOMPARE(comboBg->border()->style(), Border::Single);
        QCOMPARE(QSize(comboBg->width(), comboBg->height()), QSize(14, 3));
        QCOMPARE(spinBg->border()->style(), Border::Single);
        QCOMPARE(QSize(spinBg->width(), spinBg->height()), QSize(14, 3));
    }
};

QTEST_MAIN(TestControlsBehaviour)
#include "test_controls_behaviour.moc"
