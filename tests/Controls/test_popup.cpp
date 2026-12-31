#include <QTest>
#include <QObject>
#include <QSignalSpy>
#include <QQmlComponent>
#include <QQmlEngine>
#include <memory>

#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Items/Popup.h>
#include <QmlTui/Core/Items/Rectangle.h>
#include <QmlTui/Core/Items/Text.h>
#include <QmlTui/Core/Items/MouseArea.h>
#include <QmlTui/Core/Engine/KeyEvent.h>
#include <QmlTui/Core/Engine/MouseEvent.h>

#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Primitives/TerminalBackend.h>
#include <QScopeGuard>

using namespace qmltui;

class TestPopup : public QObject {
    Q_OBJECT

private slots:
    void testPopupRegistration();
    void testTerminalContextConnectionsSurviveClose();
    void testOwnerChangeUpdatesRenderedOrder();
    void testModalInputBlocking();
    void testClosePolicies();
    void testBaseVisibilityDispatchAndParentNotification();
    void testDynamicZAndPopupOrder();
    void testOwnedPopupCascade();
    void testAttachedToolTipOnFocus();
    void testCloseWhenNotOpenKeepsFocus();
    void testCloseWithoutTakingFocusLeavesFocusAlone();
    void testModalRestoresFocusClearedDuringOpen();
    void testAttachedToolTipFollowsTarget();
    void testUnpaintedPopupLeavesBackgroundIntact();
    void testTransparentInteriorClickAndOutsideDismissal();
    void testNestedOwnershipStackingAndFocusRestoration();
    void testDimBackgroundClearsBoldAndDarkensRgbBg();
    void testDimBackgroundSyncsOsc11();
    void testPopupQmlImportFromCoreModule();
    void testTerminalActiveModalCount();
};

void TestPopup::testPopupRegistration() {
    Terminal terminal;
    Popup* popup = new Popup(&terminal);

    QCOMPARE(terminal.activePopups().count(), 0);

    popup->open();
    QCOMPARE(terminal.activePopups().count(), 1);
    QCOMPARE(terminal.activePopups().first(), popup);

    popup->close();
    QCOMPARE(terminal.activePopups().count(), 0);
}

void TestPopup::testTerminalContextConnectionsSurviveClose() {
    Terminal terminal;
    Popup popup(&terminal);
    int closed = 0;
    connect(&popup, &Popup::closed, &terminal, [&] { ++closed; });
    for (int count = 1; count <= 2; ++count) {
        popup.open();
        popup.open(); // Raising an open popup must not affect connections.
        popup.close();
        QCOMPARE(closed, count);
    }
}

void TestPopup::testOwnerChangeUpdatesRenderedOrder() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(10, 4));
    Popup modal(&terminal);
    modal.setModal(true);
    modal.setDimBackground(false);
    modal.setWidth(4);
    modal.setHeight(2);
    Rectangle modalBg(&modal);
    modalBg.setWidth(4);
    modalBg.setHeight(2);
    modalBg.setColor(QStringLiteral("#ff0000"));
    Popup child(&terminal);
    child.setWidth(4);
    child.setHeight(2);
    Rectangle childBg(&child);
    childBg.setWidth(4);
    childBg.setHeight(2);
    childBg.setColor(QStringLiteral("#0000ff"));
    modal.open();
    child.open();
    QCOMPARE(terminal.orderedPopups().last(), &modal);
    child.setOwner(&modal);
    QCOMPARE(terminal.orderedPopups().last(), &child);
    QVERIFY(QMetaObject::invokeMethod(terminal.engine(), "renderFrame", Qt::DirectConnection));
    auto frame = terminal.engine()->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(0, 0).bgColor, 0xff0000ffu);
    child.setOwner(nullptr);
    QCOMPARE(terminal.orderedPopups().last(), &modal);
    QVERIFY(QMetaObject::invokeMethod(terminal.engine(), "renderFrame", Qt::DirectConnection));
    frame = terminal.engine()->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(0, 0).bgColor, 0xffff0000u);
}

void TestPopup::testModalInputBlocking() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(80, 24));

    // Add a normal mouse area in the background
    MouseArea* bgMouseArea = new MouseArea(&terminal);
    bgMouseArea->setX(0);
    bgMouseArea->setY(0);
    bgMouseArea->setWidth(10);
    bgMouseArea->setHeight(10);

    bool bgClicked = false;
    connect(bgMouseArea, &MouseArea::clicked, [&]() { bgClicked = true; });

    // Add a modal popup on top
    Popup* popup = new Popup(&terminal);
    popup->setX(20);
    popup->setY(5);
    popup->setWidth(15);
    popup->setHeight(5);
    popup->setModal(true);

    MouseArea* popupMouseArea = new MouseArea(popup);
    popupMouseArea->setX(0);
    popupMouseArea->setY(0);
    popupMouseArea->setWidth(5);
    popupMouseArea->setHeight(2);

    bool popupClicked = false;
    connect(popupMouseArea, &MouseArea::clicked, [&]() { popupClicked = true; });

    TerminalEngine* engine = terminal.engine();

    // Open popup
    popup->open();

    // 1. Simulate mouse click inside popup MouseArea (at absolute 20, 5)
    engine->handleMouseInput(0, 21, 6, false); // press
    engine->handleMouseInput(0, 21, 6, true);  // release

    QVERIFY(popupClicked);
    QVERIFY(!bgClicked); // modal blocks background

    // Reset
    popupClicked = false;
    bgClicked = false;

    // 2. Simulate mouse click outside popup (at 2, 2)
    // Click outside should close the popup due to CloseOnOutsideClick policy (default)
    // and should NOT trigger the background click (since it's blocked by the modal popup)
    engine->handleMouseInput(0, 2, 2, false);
    engine->handleMouseInput(0, 2, 2, true);

    QVERIFY(!popupClicked);
    QVERIFY(!bgClicked);
    QVERIFY(!popup->visible()); // closed!
}

void TestPopup::testClosePolicies() {
    Terminal terminal;
    Popup* popup = new Popup(&terminal);
    popup->setModal(true);
    popup->open();

    TerminalEngine* engine = terminal.engine();

    // Test Escape key closes popup
    QVERIFY(popup->visible());
    engine->handleKeyInput(Qt::Key_Escape, "", 0);
    QVERIFY(!popup->visible()); // closed!

    // Reset
    popup->setClosePolicy(Popup::NoAutoClose);
    popup->open();

    // Escape should NOT close it now
    engine->handleKeyInput(Qt::Key_Escape, "", 0);
    QVERIFY(popup->visible());
}

void TestPopup::testBaseVisibilityDispatchAndParentNotification() {
    Terminal firstTerminal;
    Terminal secondTerminal;
    Popup popup(&firstTerminal);
    QSignalSpy parentSpy(&popup, &Item::parentChanged);

    Item* base = &popup;
    base->setVisible(true);
    QCOMPARE(firstTerminal.activePopups().size(), 1);

    base->setParentItem(&secondTerminal);
    QCOMPARE(parentSpy.size(), 1);
    QCOMPARE(firstTerminal.activePopups().size(), 0);
    QCOMPARE(secondTerminal.activePopups().size(), 1);

    base->setVisible(false);
    QCOMPARE(secondTerminal.activePopups().size(), 0);
}

void TestPopup::testDynamicZAndPopupOrder() {
    Terminal terminal;
    Item low(&terminal);
    Item high(&terminal);
    high.setZ(5.0);
    QCOMPARE(terminal.stackingChildren().last(), &high);
    low.setZ(10.0);
    QCOMPARE(terminal.stackingChildren().last(), &low);

    Popup first(&terminal);
    Popup second(&terminal);
    first.open();
    second.open();
    QCOMPARE(terminal.orderedPopups().last(), &second);
    first.open();
    QCOMPARE(terminal.orderedPopups().last(), &first);
    second.setZ(2.0);
    QCOMPARE(terminal.orderedPopups().last(), &second);
}

void TestPopup::testOwnedPopupCascade() {
    Terminal terminal;
    Popup owner(&terminal);
    owner.setModal(true);
    Popup child(&terminal);
    child.setOwner(&owner);
    Popup unrelated(&terminal);
    unrelated.setZ(100);
    owner.open();
    unrelated.open();
    child.open();
    QCOMPARE(child.parentPopup(), &owner);
    QVERIFY(child.isDescendantOfPopup(&owner));
    QCOMPARE(terminal.orderedPopups().last(), &child);
    owner.close();
    QVERIFY(!owner.visible());
    QVERIFY(!child.visible());
}

void TestPopup::testAttachedToolTipOnFocus() {
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QmlTui
        import QmlTui.Controls
        Terminal {
            width: 40; height: 10
            Item {
                id: target
                objectName: "target"
                width: 4; height: 1; focusPolicy: Qt.StrongFocus
                ToolTip.text: "Helpful"
                ToolTip.delay: 0
            }
        }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto* terminal = qobject_cast<Terminal*>(object.get());
    QVERIFY(terminal);
    QVERIFY(terminal->hasMouseMotionRequests());
    auto* target = terminal ? terminal->findChild<Item*>(QStringLiteral("target")) : nullptr;
    QVERIFY(target);
    terminal->setFocusedItem(target);
    QTRY_COMPARE(terminal->activePopups().size(), 1);
    QCOMPARE(terminal->activePopups().first()->owner(), target);
    delete target;
    QTRY_COMPARE(terminal->activePopups().size(), 0);
    QTRY_VERIFY(!terminal->hasMouseMotionRequests());
}

void TestPopup::testCloseWhenNotOpenKeepsFocus() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(40, 10));
    Item* field = new Item(&terminal);
    field->setWidth(4);
    field->setHeight(1);
    field->setFocusPolicy(Qt::StrongFocus);
    terminal.setFocusedItem(field);
    QCOMPARE(terminal.focusedItem(), field);

    Popup* popup = new Popup(&terminal);
    popup->setWidth(10);
    popup->setHeight(3);
    popup->close(); // never opened: nothing to restore
    QCOMPARE(terminal.focusedItem(), field);

    popup->open();
    popup->close();
    QCOMPARE(terminal.focusedItem(), field); // restored once
    popup->close();                          // second close is a no-op
    QCOMPARE(terminal.focusedItem(), field);
}

// A popup with nothing to focus (a tooltip) must not touch focus: neither
// when it opens nor when it closes, even if focus moved while it was open.
void TestPopup::testCloseWithoutTakingFocusLeavesFocusAlone() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(40, 10));
    Item* first = new Item(&terminal);
    first->setFocusPolicy(Qt::StrongFocus);
    Item* second = new Item(&terminal);
    second->setFocusPolicy(Qt::StrongFocus);
    terminal.setFocusedItem(first);

    Popup* popup = new Popup(&terminal);
    popup->setModal(false);
    popup->open();
    QCOMPARE(terminal.focusedItem(), first); // opening took nothing

    terminal.setFocusedItem(second);
    popup->close();
    QCOMPARE(terminal.focusedItem(), second); // closing must not yank it back
}

// An application binding reacting to the popup's `visible` may clear the
// focused item during open(); close() must still restore the pre-open focus.
void TestPopup::testModalRestoresFocusClearedDuringOpen() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(40, 10));
    Item* field = new Item(&terminal);
    field->setFocusPolicy(Qt::StrongFocus);
    terminal.setFocusedItem(field);

    Popup* popup = new Popup(&terminal);
    popup->setModal(true);
    connect(popup, &Item::visibleChanged, &terminal, [&]() {
        if (popup->visible()) terminal.setFocusedItem(nullptr);
    });
    popup->open();
    QCOMPARE(terminal.focusedItem(), nullptr);
    popup->close();
    QCOMPARE(terminal.focusedItem(), field);
}

// The tip must follow its target: a pinned tip opens before Row/Column have
// placed the target, and the target may move while the tip is visible.
void TestPopup::testAttachedToolTipFollowsTarget() {
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QmlTui
        import QmlTui.Controls
        Terminal {
            width: 40; height: 10
            Item {
                id: target
                objectName: "target"
                x: 5; y: 2; width: 4; height: 1
                ToolTip.text: "Tip"
                ToolTip.visible: true
                ToolTip.timeout: 0
            }
        }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto* terminal = qobject_cast<Terminal*>(object.get());
    QVERIFY(terminal);
    terminal->engine()->setTestViewportSize(QSize(40, 10));
    auto* target = terminal->findChild<Item*>(QStringLiteral("target"));
    QVERIFY(target);
    QTRY_COMPARE(terminal->activePopups().size(), 1);
    Popup* tip = terminal->activePopups().first();
    QCOMPARE(tip->x(), 5);
    QCOMPARE(tip->y(), 3);

    target->setX(20);
    target->setY(6);
    QCOMPARE(tip->x(), 20);
    QCOMPARE(tip->y(), 7);
}

void TestPopup::testUnpaintedPopupLeavesBackgroundIntact() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(10, 4));
    Rectangle bg(&terminal);
    bg.setWidth(10);
    bg.setHeight(4);
    bg.setColor(QStringLiteral("#334455"));

    Popup popup(&terminal);
    popup.setX(1);
    popup.setY(1);
    popup.setWidth(6);
    popup.setHeight(2);
    popup.setModal(false);
    popup.setDimBackground(false);
    popup.open();

    QVERIFY(QMetaObject::invokeMethod(terminal.engine(), "renderFrame", Qt::DirectConnection));
    auto frame = terminal.engine()->currentFrame();
    QVERIFY(frame);
    // Because popup is unpainted and dimBackground is false, the cells within popup bounds remain
    // unchanged
    QCOMPARE(frame->cellAt(2, 2).bgColor, 0xff334455u);

    // Composing an opaque surface occludes the background
    Rectangle childBg(&popup);
    childBg.setWidth(6);
    childBg.setHeight(2);
    childBg.setColor(QStringLiteral("#aabbcc"));

    QVERIFY(QMetaObject::invokeMethod(terminal.engine(), "renderFrame", Qt::DirectConnection));
    frame = terminal.engine()->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(2, 2).bgColor, 0xffaabbccu);
}

void TestPopup::testTransparentInteriorClickAndOutsideDismissal() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(80, 24));

    MouseArea bgMouseArea(&terminal);
    bgMouseArea.setX(0);
    bgMouseArea.setY(0);
    bgMouseArea.setWidth(80);
    bgMouseArea.setHeight(24);
    int bgClicks = 0;
    connect(&bgMouseArea, &MouseArea::clicked, [&] { ++bgClicks; });

    Popup modal(&terminal);
    modal.setX(20);
    modal.setY(5);
    modal.setWidth(20);
    modal.setHeight(10);
    modal.setModal(true);
    modal.setClosePolicy(Popup::CloseOnOutsideClick);

    MouseArea innerArea(&modal);
    innerArea.setX(2);
    innerArea.setY(2);
    innerArea.setWidth(4);
    innerArea.setHeight(2);
    int innerClicks = 0;
    connect(&innerArea, &MouseArea::clicked, [&] { ++innerClicks; });

    modal.open();
    QVERIFY(modal.visible());

    TerminalEngine* engine = terminal.engine();

    // 1. Click on transparent interior of modal popup: absolute (30, 10)
    // Within popup bounds (20..40, 5..15), but outside innerArea (22..26, 7..9).
    engine->handleMouseInput(0, 30, 10, false);
    engine->handleMouseInput(0, 30, 10, true);

    QCOMPARE(innerClicks, 0);
    QCOMPARE(bgClicks, 0);    // Blocked by modal popup!
    QVERIFY(modal.visible()); // Not dismissed, click was inside popup bounds!

    // 2. Click on child item inside popup: absolute (23, 8)
    engine->handleMouseInput(0, 23, 8, false);
    engine->handleMouseInput(0, 23, 8, true);

    QCOMPARE(innerClicks, 1);
    QCOMPARE(bgClicks, 0);
    QVERIFY(modal.visible());

    // 3. Click outside popup: absolute (5, 5)
    engine->handleMouseInput(0, 5, 5, false);
    engine->handleMouseInput(0, 5, 5, true);

    QCOMPARE(bgClicks, 0);     // Swallowed by modal outside-click dismissal
    QVERIFY(!modal.visible()); // Dismissed by outside click!
}

void TestPopup::testNestedOwnershipStackingAndFocusRestoration() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(40, 10));

    Item bgField(&terminal);
    bgField.setFocusPolicy(Qt::StrongFocus);
    terminal.setFocusedItem(&bgField);
    QCOMPARE(terminal.focusedItem(), &bgField);

    Popup parentPopup(&terminal);
    parentPopup.setModal(true);
    Rectangle parentBg(&parentPopup);
    parentBg.setWidth(20);
    parentBg.setHeight(8);
    parentBg.setColor(QStringLiteral("#111111"));
    Item parentField(&parentPopup);
    parentField.setFocusPolicy(Qt::StrongFocus);
    parentPopup.setInitialFocusItem(&parentField);

    Popup childPopup(&terminal);
    childPopup.setModal(true);
    childPopup.setOwner(&parentPopup);
    Rectangle childBg(&childPopup);
    childBg.setWidth(10);
    childBg.setHeight(4);
    childBg.setColor(QStringLiteral("#222222"));
    Item childField(&childPopup);
    childField.setFocusPolicy(Qt::StrongFocus);
    childPopup.setInitialFocusItem(&childField);

    parentPopup.open();
    QCOMPARE(terminal.focusedItem(), &parentField);

    childPopup.open();
    QCOMPARE(terminal.focusedItem(), &childField);
    QCOMPARE(terminal.orderedPopups().last(), &childPopup);

    childPopup.close();
    QCOMPARE(terminal.focusedItem(), &parentField);

    parentPopup.close();
    QCOMPARE(terminal.focusedItem(), &bgField);
}

void TestPopup::testDimBackgroundClearsBoldAndDarkensRgbBg() {
    Terminal terminal;
    terminal.engine()->setTestViewportSize(QSize(20, 6));

    // Row 0: explicit RGB background + bold/italic foreground text.
    Rectangle rgbRow(&terminal);
    rgbRow.setX(0);
    rgbRow.setY(0);
    rgbRow.setWidth(10);
    rgbRow.setHeight(1);
    rgbRow.setColor(QStringLiteral("#2a4068"));

    Text rgbText(&rgbRow);
    rgbText.setText(QStringLiteral("BOLD"));
    rgbText.setColor(QStringLiteral("#e6edf5"));
    rgbText.setBold(true);
    rgbText.setItalic(true);

    // Row 1: ANSI-indexed background must remain an ANSI palette entry.
    Rectangle ansiRow(&terminal);
    ansiRow.setX(0);
    ansiRow.setY(1);
    ansiRow.setWidth(10);
    ansiRow.setHeight(1);
    ansiRow.setColor(QStringLiteral("ansi:darkgray"));

    // Row 2: terminal-default background + bold text.
    Text defaultText(&terminal);
    defaultText.setX(0);
    defaultText.setY(2);
    defaultText.setText(QStringLiteral("DEF"));
    defaultText.setBold(true);

    // Modal popup with dimBackground: true (default).
    Popup popup(&terminal);
    popup.setX(10);
    popup.setY(1);
    popup.setWidth(8);
    popup.setHeight(4);
    popup.setModal(true);
    popup.setDimBackground(true);

    Rectangle popupBg(&popup);
    popupBg.setWidth(8);
    popupBg.setHeight(4);
    popupBg.setColor(QStringLiteral("#2a4068"));

    Text popupText(&popupBg);
    popupText.setText(QStringLiteral("POP"));
    popupText.setColor(QStringLiteral("#ffffff"));
    popupText.setBold(true);

    popup.open();
    QVERIFY(QMetaObject::invokeMethod(terminal.engine(), "renderFrame", Qt::DirectConnection));
    const auto frame = terminal.engine()->currentFrame();
    QVERIFY(frame);

    // RGB background attenuated to 60% (#2a4068 -> #19263e), fg untouched,
    // Bold stripped, Dim added, Italic preserved.
    const Cell& rgbCell = frame->cellAt(0, 0);
    QCOMPARE(rgbCell.bgColor, 0xff19263eu);
    QCOMPARE(rgbCell.fgColor, 0xffe6edf5u);
    QVERIFY((rgbCell.attributes & TextAttribute::Dim) != TextAttribute::None);
    QVERIFY((rgbCell.attributes & TextAttribute::Bold) == TextAttribute::None);
    QVERIFY((rgbCell.attributes & TextAttribute::Italic) != TextAttribute::None);

    // ANSI palette background stays indexed (not converted to RGB) and gets Dim.
    const Cell& ansiCell = frame->cellAt(0, 1);
    QCOMPARE(ansiCell.bgColor, Color::fromAnsiIndex(8).argb32());
    QVERIFY((ansiCell.attributes & TextAttribute::Dim) != TextAttribute::None);

    // Terminal-default background stays default, Bold stripped, Dim added.
    const Cell& defCell = frame->cellAt(0, 2);
    QCOMPARE(defCell.bgColor, Color::DefaultTag);
    QVERIFY((defCell.attributes & TextAttribute::Dim) != TextAttribute::None);
    QVERIFY((defCell.attributes & TextAttribute::Bold) == TextAttribute::None);

    // Popup interior painted after dimBuffer retains full color and Bold.
    const Cell& popCell = frame->cellAt(10, 1);
    QCOMPARE(popCell.bgColor, 0xff2a4068u);
    QCOMPARE(popCell.fgColor, 0xffffffffu);
    QVERIFY((popCell.attributes & TextAttribute::Dim) == TextAttribute::None);
    QVERIFY((popCell.attributes & TextAttribute::Bold) != TextAttribute::None);
}

void TestPopup::testDimBackgroundSyncsOsc11() {
    class CaptureBackend final : public TerminalBackend {
    public:
        std::string written;
        bool enterRawMode() override { return true; }
        bool leaveRawMode() override { return true; }
        WriteStatus writeSome(const char* data, size_t size, size_t& offset) override {
            written.append(data + offset, size - offset);
            offset = size;
            return WriteStatus::Done;
        }
        bool writeAll(std::string& pending, int) override {
            written.append(pending);
            pending.clear();
            return true;
        }
        bool supportsAsyncOutput() const override { return true; }
        bool setNonBlockingOutput(bool) override { return true; }
        void setWritableNotifications(bool) override {}
        QSize size() const override { return QSize(20, 6); }
        bool isInteractive() const override { return true; }
        void startInput() override {}
        void stopInput() override {}
    };

    CaptureBackend* backend = nullptr;
    TerminalBackend::setFactory([&](int) {
        auto ptr = std::make_unique<CaptureBackend>();
        backend = ptr.get();
        return ptr;
    });
    const auto restoreFactory = qScopeGuard([] { TerminalBackend::setFactory(nullptr); });

    Terminal terminal;
    auto* engine = terminal.engine();
    engine->setTerminalOutputEnabled(true);
    terminal.setColor(Color("#181d26"));

    Popup popup(&terminal);
    popup.setX(4);
    popup.setY(1);
    popup.setWidth(10);
    popup.setHeight(4);
    popup.setModal(true);
    popup.setDimBackground(true);

    // 1. Initial frame without popup: OSC 11 matches undimmed Terminal.color.
    QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
    QVERIFY(backend != nullptr);
    QCOMPARE(engine->appliedBackgroundColor(), Color("#181d26"));
    QVERIFY(backend->written.find("\033]11;#181d26\a") != std::string::npos);

    // 2. Opening a dimming modal popup attenuates OSC 11 to match dimmed edge cells (#0e1117).
    backend->written.clear();
    popup.open();
    QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
    QCOMPARE(terminal.effectiveBackgroundColor(), Color("#0e1117"));
    QCOMPARE(engine->appliedBackgroundColor(), Color("#0e1117"));
    QVERIFY(backend->written.find("\033]11;#0e1117\a") != std::string::npos);
    auto frame = engine->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(0, 0).bgColor, 0xff0e1117u);

    // 3. Changing Terminal.color while dimmed updates OSC 11 to the dimmed new color (#959596).
    backend->written.clear();
    terminal.setColor(Color("#f8f9fa"));
    QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
    QCOMPARE(engine->appliedBackgroundColor(), Color("#959596"));
    QVERIFY(backend->written.find("\033]11;#959596\a") != std::string::npos);
    frame = engine->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(0, 0).bgColor, 0xff959596u);

    // 4. Disabling dimBackground while still open restores undimmed OSC 11 (#f8f9fa).
    backend->written.clear();
    popup.setDimBackground(false);
    QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
    QCOMPARE(engine->appliedBackgroundColor(), Color("#f8f9fa"));
    QVERIFY(backend->written.find("\033]11;#f8f9fa\a") != std::string::npos);

    // 5. Re-enabling dimBackground then closing the popup dims and restores OSC 11 cleanly.
    backend->written.clear();
    popup.setDimBackground(true);
    QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
    QCOMPARE(engine->appliedBackgroundColor(), Color("#959596"));
    QVERIFY(backend->written.find("\033]11;#959596\a") != std::string::npos);

    backend->written.clear();
    popup.close();
    QVERIFY(QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection));
    QCOMPARE(engine->appliedBackgroundColor(), Color("#f8f9fa"));
    QVERIFY(backend->written.find("\033]11;#f8f9fa\a") != std::string::npos);
    frame = engine->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(0, 0).bgColor, 0xfff8f9fau);

    engine->stop();
}

void TestPopup::testPopupQmlImportFromCoreModule() {
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QmlTui
        Terminal {
            width: 20; height: 6
            Popup {
                id: overlay
                objectName: "corePopup"
                x: 2; y: 1; width: 10; height: 3
                closePolicy: Popup.CloseOnEscape
                Rectangle {
                    anchors.fill: parent
                    color: "#223344"
                    border.style: Border.Single
                    Text {
                        x: 1; y: 1
                        text: "CORE POP"
                    }
                }
            }
        }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto* terminal = qobject_cast<Terminal*>(object.get());
    QVERIFY(terminal);
    terminal->engine()->setTestViewportSize(QSize(20, 6));
    auto* popup = terminal->findChild<Popup*>(QStringLiteral("corePopup"));
    QVERIFY(popup);
    popup->open();
    QVERIFY(QMetaObject::invokeMethod(terminal->engine(), "renderFrame", Qt::DirectConnection));
    const auto frame = terminal->engine()->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(3, 2).character(), QStringLiteral("C"));
    QCOMPARE(frame->cellAt(10, 2).character(), QStringLiteral("P"));
}

void TestPopup::testTerminalActiveModalCount() {
    Terminal terminal;
    Terminal otherTerminal;
    terminal.engine()->setTestViewportSize(QSize(20, 6));
    terminal.setColor(Color("#2a4068"));

    QSignalSpy countSpy(&terminal, &Terminal::activeModalCountChanged);
    QSignalSpy otherSpy(&otherTerminal, &Terminal::activeModalCountChanged);
    QCOMPARE(terminal.activeModalCount(), 0);

    // Non-modal popup does not change activeModalCount.
    Popup nonModal(&terminal);
    nonModal.setModal(false);
    nonModal.open();
    QCOMPARE(terminal.activeModalCount(), 0);
    QCOMPARE(countSpy.count(), 0);
    nonModal.close();
    QCOMPARE(terminal.activeModalCount(), 0);
    QCOMPARE(countSpy.count(), 0);

    // Opening modal popups increments activeModalCount; raising an open modal does not
    // double-count.
    Popup first(&terminal);
    first.setModal(true);
    first.setDimBackground(true);
    first.setX(10);
    first.setY(1);
    first.setWidth(6);
    first.setHeight(3);
    first.open();
    QCOMPARE(terminal.activeModalCount(), 1);
    QCOMPARE(countSpy.count(), 1);
    first.open();
    QCOMPARE(terminal.activeModalCount(), 1);
    QCOMPARE(countSpy.count(), 1);

    // Toggling modal while visible updates activeModalCount and background dimming immediately.
    first.setModal(false);
    QCOMPARE(terminal.activeModalCount(), 0);
    QCOMPARE(countSpy.count(), 2);
    QVERIFY(QMetaObject::invokeMethod(terminal.engine(), "renderFrame", Qt::DirectConnection));
    auto frame = terminal.engine()->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(0, 0).bgColor, 0xff2a4068u);

    first.setModal(true);
    QCOMPARE(terminal.activeModalCount(), 1);
    QCOMPARE(countSpy.count(), 3);
    QVERIFY(QMetaObject::invokeMethod(terminal.engine(), "renderFrame", Qt::DirectConnection));
    frame = terminal.engine()->currentFrame();
    QVERIFY(frame);
    QCOMPARE(frame->cellAt(0, 0).bgColor, 0xff19263eu);

    // Stacking a second modal and reparenting it updates both terminals.
    Popup second(&terminal);
    second.setModal(true);
    second.open();
    QCOMPARE(terminal.activeModalCount(), 2);
    QCOMPARE(countSpy.count(), 4);

    second.setParentItem(&otherTerminal);
    QCOMPARE(terminal.activeModalCount(), 1);
    QCOMPARE(countSpy.count(), 5);
    QCOMPARE(otherTerminal.activeModalCount(), 1);
    QCOMPARE(otherSpy.count(), 1);
    second.close();
    QCOMPARE(otherTerminal.activeModalCount(), 0);
    QCOMPARE(otherSpy.count(), 2);

    // Destroying an open modal decrements activeModalCount cleanly.
    auto* dynamicModal = new Popup(&terminal);
    dynamicModal->setModal(true);
    dynamicModal->open();
    QCOMPARE(terminal.activeModalCount(), 2);
    QCOMPARE(countSpy.count(), 6);
    delete dynamicModal;
    QCOMPARE(terminal.activeModalCount(), 1);
    QCOMPARE(countSpy.count(), 7);

    first.close();
    QCOMPARE(terminal.activeModalCount(), 0);
    QCOMPARE(countSpy.count(), 8);
}

QTEST_MAIN(TestPopup)
#include "test_popup.moc"
