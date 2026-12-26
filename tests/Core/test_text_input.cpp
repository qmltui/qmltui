#include <QTest>
#include <QSignalSpy>
#include <QObject>
#include <QRegularExpression>
#include <QQmlComponent>
#include <QQmlEngine>
#include <memory>
#include <QmlTui/Core/Items/TextArea.h>
#include <QmlTui/Core/Items/TextInput.h>
#include <QmlTui/Core/Items/TextEditorState.h>
#include <QmlTui/Core/Engine/KeyEvent.h>
#include <QmlTui/Core/Engine/MouseEvent.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include "../TestPaint.h"
#include <QmlTui/Core/Primitives/Color.h>

using namespace qmltui;
using qmltui::testing::paintItem;

class TestTextInput : public QObject {
    Q_OBJECT

private slots:
    void testKeyPress();
    void testBackspace();
    void testCursorMovement();
    void testSingleLineSanitizationAndLimit();
    void testGraphemeCursorInvariant();
    void testSelectionUndoRedo();
    void testNavigationSelection();
    void testWordEditing();
    void testHorizontalViewport();
    void testFieldPropertiesAndPasswordRendering();
    void testTerminalCursorCustomization();
    void testDoubleClickWordSelection();
    void testMouseSelectionRequiresLeftPress();
    void testTypingCoalescingAndUndoBudget();
    void testEditingFinishedOnReturnAndBlur();
    void testQmlSurface();
};

void TestTextInput::testKeyPress() {
    TextInput input;
    QCOMPARE(input.text(), QString(""));
    QCOMPARE(input.cursorPosition(), 0);

    KeyEvent ev1(Qt::Key_A, "a", 0);
    input.keyPressEvent(&ev1);

    QCOMPARE(input.text(), QString("a"));
    QCOMPARE(input.cursorPosition(), 1);

    KeyEvent ev2(Qt::Key_B, "b", 0);
    input.keyPressEvent(&ev2);

    QCOMPARE(input.text(), QString("ab"));
    QCOMPARE(input.cursorPosition(), 2);
}

void TestTextInput::testBackspace() {
    TextInput input;
    input.setText("abc");
    input.setCursorPosition(3);

    KeyEvent ev(Qt::Key_Backspace, "", 0);
    input.keyPressEvent(&ev);

    QCOMPARE(input.text(), QString("ab"));
    QCOMPARE(input.cursorPosition(), 2);

    input.setCursorPosition(0);
    input.keyPressEvent(&ev);
    QCOMPARE(input.text(), QString("ab")); // should not change
    QCOMPARE(input.cursorPosition(), 0);
}

void TestTextInput::testCursorMovement() {
    TextInput input;
    input.setText("hello");
    input.setCursorPosition(5);

    KeyEvent evLeft(Qt::Key_Left, "", 0);
    input.keyPressEvent(&evLeft);
    QCOMPARE(input.cursorPosition(), 4);

    KeyEvent evRight(Qt::Key_Right, "", 0);
    input.keyPressEvent(&evRight);
    QCOMPARE(input.cursorPosition(), 5);

    input.keyPressEvent(&evRight);       // try to go past end
    QCOMPARE(input.cursorPosition(), 5); // shouldn't go past length
}

void TestTextInput::testSingleLineSanitizationAndLimit() {
    TextInput input;
    input.setText("a\r\nb\tc");
    QCOMPARE(input.text(), QString("a b c"));

    input.setText("");
    input.setMaximumLength(3);
    KeyEvent paste(0, "ab\ncd", 0);
    input.keyPressEvent(&paste);

    QVERIFY(paste.isAccepted());
    QCOMPARE(input.text(), QString("ab "));
    QCOMPARE(input.cursorPosition(), 3);

    KeyEvent extra(Qt::Key_X, "x", 0);
    input.keyPressEvent(&extra);
    QCOMPARE(input.text(), QString("ab "));
}

void TestTextInput::testGraphemeCursorInvariant() {
    TextInput input;
    input.setText(QString::fromUtf8("😀x"));

    input.setCursorPosition(1); // Inside the emoji's UTF-16 surrogate pair.
    QCOMPARE(input.cursorPosition(), 0);

    KeyEvent deleteEvent(Qt::Key_Delete, "", 0);
    input.keyPressEvent(&deleteEvent);
    QCOMPARE(input.text(), QString("x"));
    QCOMPARE(input.cursorPosition(), 0);

    input.undo();
    QCOMPARE(input.text(), QString::fromUtf8("😀x"));
}

void TestTextInput::testSelectionUndoRedo() {
    TextInput input;
    input.setText("abc");
    input.setCursorPosition(3);

    KeyEvent selectLeft(Qt::Key_Left, "", Qt::ShiftModifier);
    input.keyPressEvent(&selectLeft);
    QCOMPARE(input.selectionStart(), 2);
    QCOMPARE(input.selectionEnd(), 3);
    QCOMPARE(input.selectedText(), QString("c"));

    KeyEvent replace(Qt::Key_X, "X", 0);
    input.keyPressEvent(&replace);
    QCOMPARE(input.text(), QString("abX"));
    QCOMPARE(input.selectionStart(), 3);
    QCOMPARE(input.selectionEnd(), 3);
    QVERIFY(input.canUndo());

    input.undo();
    QCOMPARE(input.text(), QString("abc"));
    QCOMPARE(input.selectedText(), QString("c"));
    QVERIFY(input.canRedo());

    input.redo();
    QCOMPARE(input.text(), QString("abX"));
}

void TestTextInput::testNavigationSelection() {
    TextInput input;
    input.setText("one two");

    input.setCursorPosition(4);
    KeyEvent shiftHome(Qt::Key_Home, "", Qt::ShiftModifier);
    input.keyPressEvent(&shiftHome);
    QCOMPARE(input.selectionStart(), 0);
    QCOMPARE(input.selectionEnd(), 4);
    QCOMPARE(input.selectedText(), QString("one "));

    input.setCursorPosition(3);
    KeyEvent shiftEnd(Qt::Key_End, "", Qt::ShiftModifier);
    input.keyPressEvent(&shiftEnd);
    QCOMPARE(input.selectionStart(), 3);
    QCOMPARE(input.selectionEnd(), 7);
    QCOMPARE(input.selectedText(), QString(" two"));

    input.setCursorPosition(7);
    KeyEvent controlShiftLeft(Qt::Key_Left, "", Qt::ControlModifier | Qt::ShiftModifier);
    input.keyPressEvent(&controlShiftLeft);
    QCOMPARE(input.selectionStart(), 4);
    QCOMPARE(input.selectionEnd(), 7);
    QCOMPARE(input.selectedText(), QString("two"));

    KeyEvent collapseLeft(Qt::Key_Left, "", 0);
    input.keyPressEvent(&collapseLeft);
    QCOMPARE(input.cursorPosition(), 4);
    QCOMPARE(input.selectionStart(), input.selectionEnd());

    input.setCursorPosition(0);
    KeyEvent controlShiftRight(Qt::Key_Right, "", Qt::ControlModifier | Qt::ShiftModifier);
    input.keyPressEvent(&controlShiftRight);
    QCOMPARE(input.cursorPosition(), 3);
    QCOMPARE(input.selectedText(), QString("one"));

    input.keyPressEvent(&controlShiftRight);
    QCOMPARE(input.cursorPosition(), 7);
    QCOMPARE(input.selectedText(), QString("one two"));
}

void TestTextInput::testWordEditing() {
    TextInput input;
    input.setText("one two");
    input.setCursorPosition(input.text().size());

    KeyEvent wordLeft(Qt::Key_Left, "", Qt::ControlModifier);
    input.keyPressEvent(&wordLeft);
    QCOMPARE(input.cursorPosition(), 4);

    KeyEvent wordBackspace(Qt::Key_Backspace, "", Qt::ControlModifier);
    input.keyPressEvent(&wordBackspace);
    QCOMPARE(input.text(), QString("two"));
    QCOMPARE(input.cursorPosition(), 0);
}

void TestTextInput::testHorizontalViewport() {
    TextInput input;
    input.setWidth(4);
    input.setHeight(1);
    input.setText("abcdef");
    input.setCursorPosition(6);
    input.setActiveFocus(true);

    QCOMPARE(input.contentX(), 3);

    TextGridBuffer buffer;
    buffer.resize(4, 1);
    paintItem(input, buffer, 0, 0, ClipRect{0, 0, 4, 1});
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("d"));
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray("e"));
    QCOMPARE(buffer.cellAt(2, 0).character().toByteArray(), QByteArray("f"));
    QVERIFY((buffer.cellAt(3, 0).attributes & TextAttribute::Reversed) != TextAttribute::None);
}

void TestTextInput::testFieldPropertiesAndPasswordRendering() {
    TextInput input;
    input.setValidator(QRegularExpression("[0-9]+"));
    QVERIFY(!input.acceptableInput());
    input.setText("12");
    QVERIFY(input.acceptableInput());
    input.setText("12a");
    QVERIFY(!input.acceptableInput());

    input.setWidth(4);
    input.setHeight(1);
    input.setText("secret");
    input.setEchoMode(TextInput::Password);
    input.setCursorPosition(0);

    TextGridBuffer buffer;
    buffer.resize(4, 1);
    paintItem(input, buffer, 0, 0, ClipRect{0, 0, 4, 1});
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("*"));
    QVERIFY(buffer.cellAt(0, 0).character().toByteArray() != QByteArray("s"));

    input.setReadOnly(true);
    KeyEvent typed(Qt::Key_X, "x", 0);
    input.keyPressEvent(&typed);
    QCOMPARE(input.text(), QString("secret"));
}

void TestTextInput::testTerminalCursorCustomization() {
    TextInput input;
    input.setText("hello");
    input.setActiveFocus(true);

    QCOMPARE(input.cursorShape(), TextInput::Block);
    QCOMPARE(input.cursorBlinking(), false);
    QCOMPARE(input.cursorVisible(), true);

    input.setCursorShape(TextInput::Beam);
    QCOMPARE(input.cursorShape(), TextInput::Beam);

    input.setCursorColor(Color("cyan"));
    QCOMPARE(input.cursorColor(), QString("cyan"));

    input.setCursorBlinking(true);
    QCOMPARE(input.cursorBlinking(), true);

    input.setCursorBlinkRate(250);
    QCOMPARE(input.cursorBlinkRate(), 250);

    input.setCursorDelegate("▋");
    QCOMPARE(input.cursorDelegate(), QString("▋"));

    // Test cursor at position 0 (over character 'h') - character 'h' must be preserved!
    input.setCursorPosition(0);
    TextGridBuffer buffer;
    buffer.resize(10, 1);
    paintItem(input, buffer, 0, 0, ClipRect{0, 0, 10, 1});

    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("h"));
    QCOMPARE(Color::toArgb(buffer.cellAt(0, 0).fgColor),
             static_cast<uint32_t>(0xFF00FFFF)); // cyan cursor via reverse video
    QVERIFY((buffer.cellAt(0, 0).attributes & TextAttribute::Reversed) != TextAttribute::None);

    // Test cursor at position 5 (end of text) - delegate glyph "▋" rendered at empty position
    input.setCursorPosition(5);
    buffer = TextGridBuffer();
    buffer.resize(10, 1);
    paintItem(input, buffer, 0, 0, ClipRect{0, 0, 10, 1});

    QCOMPARE(buffer.cellAt(5, 0).character().toByteArray(), QByteArray("▋"));
    QCOMPARE(Color::toArgb(buffer.cellAt(5, 0).fgColor), static_cast<uint32_t>(0xFF00FFFF));

    input.setSelectionColor(Color("blue"));
    input.setSelectedTextColor(Color("yellow"));
    QCOMPARE(input.selectionColor(), QString("blue"));
    QCOMPARE(input.selectedTextColor(), QString("yellow"));

    input.select(0, 3);
    paintItem(input, buffer, 0, 0, ClipRect{0, 0, 10, 1});

    QCOMPARE(Color::toArgb(buffer.cellAt(1, 0).bgColor),
             static_cast<uint32_t>(0xFF0000FF)); // blue ARGB
    QCOMPARE(Color::toArgb(buffer.cellAt(1, 0).fgColor),
             static_cast<uint32_t>(0xFFFFFF00)); // yellow ARGB

    // Test clear(), placeholderColor(), and overwriteMode()
    input.setWidth(15);
    input.setHeight(1);
    input.setPlaceholderText("Enter name...");
    input.setPlaceholderColor(Color("gray"));
    QCOMPARE(input.placeholderColor(), QString("gray"));

    input.clear();
    QCOMPARE(input.text(), QString(""));
    QCOMPARE(input.cursorPosition(), 0);

    input.setActiveFocus(false);
    TextGridBuffer placeholderBuf;
    placeholderBuf.resize(15, 1);
    paintItem(input, placeholderBuf, 0, 0, ClipRect{0, 0, 15, 1});
    QString placeholderRendered;
    for (int x = 0; x < 13; ++x)
        placeholderRendered += QString::fromUtf8(placeholderBuf.cellAt(x, 0).character());
    QCOMPARE(placeholderRendered, QStringLiteral("Enter name..."));
    QCOMPARE(placeholderBuf.cellAt(0, 0).fgColor, Color::fromString("gray").paintedArgb32());
    input.setActiveFocus(true);

    input.setOverwriteMode(true);
    QCOMPARE(input.overwriteMode(), true);
    input.setText("abcd");
    input.setCursorPosition(1);

    KeyEvent overwriteEv(Qt::Key_X, "x", 0);
    input.keyPressEvent(&overwriteEv);
    QCOMPARE(input.text(), QString("axcd"));
    QCOMPARE(input.cursorPosition(), 2);
}

void TestTextInput::testDoubleClickWordSelection() {
    TextInput input;
    input.setWidth(20);
    input.setHeight(1);
    input.setText(QStringLiteral("hello world test"));

    MouseEvent press1(MouseEvent::Type::Press, 7, 0, 0);
    input.mousePressEvent(&press1);
    QCOMPARE(input.selectedText(), QString());

    MouseEvent press2(MouseEvent::Type::Press, 7, 0, 0);
    input.mousePressEvent(&press2);
    QCOMPARE(input.selectedText(), QStringLiteral("world"));
}

void TestTextInput::testMouseSelectionRequiresLeftPress() {
    // TextInput: mouse move without an active left-button press must not select.
    TextInput input;
    input.setWidth(20);
    input.setHeight(1);
    input.setText(QStringLiteral("hello world test"));

    MouseEvent strayMove(MouseEvent::Type::Move, 8, 0, 0);
    input.mouseMoveEvent(&strayMove);
    QCOMPARE(input.selectedText(), QString());
    QCOMPARE(input.cursorPosition(), 0);

    // Left press -> drag selects -> release stops selection -> subsequent move ignored.
    MouseEvent press(MouseEvent::Type::Press, 2, 0, 0);
    input.mousePressEvent(&press);
    MouseEvent drag(MouseEvent::Type::Move, 7, 0, 0);
    input.mouseMoveEvent(&drag);
    QCOMPARE(input.selectedText(), QStringLiteral("llo w"));

    MouseEvent release(MouseEvent::Type::Release, 7, 0, 0);
    input.mouseReleaseEvent(&release);
    MouseEvent postReleaseMove(MouseEvent::Type::Move, 14, 0, 0);
    input.mouseMoveEvent(&postReleaseMove);
    QCOMPARE(input.selectedText(), QStringLiteral("llo w"));

    // TextArea: same invariant across multi-line text.
    TextArea area;
    area.setWidth(24);
    area.setHeight(4);
    area.setText(QStringLiteral("SELECT 1;\nSELECT 2;\nSELECT 3;"));

    MouseEvent areaStrayMove(MouseEvent::Type::Move, 6, 1, 0);
    area.mouseMoveEvent(&areaStrayMove);
    QCOMPARE(area.selectedText(), QString());
    QCOMPARE(area.cursorPosition(), 0);

    MouseEvent areaRightPress(MouseEvent::Type::Press, 3, 0, 2);
    area.mousePressEvent(&areaRightPress);
    MouseEvent areaRightDrag(MouseEvent::Type::Move, 8, 0, 2);
    area.mouseMoveEvent(&areaRightDrag);
    QCOMPARE(area.selectedText(), QString());

    MouseEvent areaLeftPress(MouseEvent::Type::Press, 0, 1, 0);
    area.mousePressEvent(&areaLeftPress);
    MouseEvent areaLeftDrag(MouseEvent::Type::Move, 6, 1, 0);
    area.mouseMoveEvent(&areaLeftDrag);
    QCOMPARE(area.selectedText(), QStringLiteral("SELECT"));

    MouseEvent areaLeftRelease(MouseEvent::Type::Release, 6, 1, 0);
    area.mouseReleaseEvent(&areaLeftRelease);
    MouseEvent areaAfterRelease(MouseEvent::Type::Move, 8, 2, 0);
    area.mouseMoveEvent(&areaAfterRelease);
    QCOMPARE(area.selectedText(), QStringLiteral("SELECT"));
}

void TestTextInput::testTypingCoalescingAndUndoBudget() {
    TextInput input;
    for (const QChar ch : QStringLiteral("hello world")) {
        KeyEvent ev(Qt::Key_Any, QString(ch), Qt::NoModifier);
        input.keyPressEvent(&ev);
    }
    QCOMPARE(input.text(), QStringLiteral("hello world"));

    // "world" coalesced into one undo step; space and "hello" are separate steps.
    input.undo();
    QCOMPARE(input.text(), QStringLiteral("hello "));
    input.undo();
    QCOMPARE(input.text(), QStringLiteral("hello"));
    input.undo();
    QCOMPARE(input.text(), QString());
    QVERIFY(!input.canUndo());

    input.redo();
    QCOMPARE(input.text(), QStringLiteral("hello"));
    input.redo();
    QCOMPARE(input.text(), QStringLiteral("hello "));
    input.redo();
    QCOMPARE(input.text(), QStringLiteral("hello world"));

    // Explicit paste always starts its own undo step even for a single character.
    input.paste(QStringLiteral("!"));
    QCOMPARE(input.text(), QStringLiteral("hello world!"));
    input.undo();
    QCOMPARE(input.text(), QStringLiteral("hello world"));

    // Verify total retained undo UTF-16 budget (~4 MiB) caps memory on large buffers.
    TextEditorState editor;
    editor.setText(QString(200 * 1024, QLatin1Char('x')));
    for (int i = 0; i < 30; ++i) {
        editor.moveCursor(i % 64);
        editor.replaceSelection(QStringLiteral("!\n"));
    }
    QVERIFY(editor.canUndo());
    QVERIFY2(editor.retainedUndoChars() <= TextEditorState::MaxUndoTotalChars,
             qPrintable(QString::number(editor.retainedUndoChars())));

    const QString afterEdits = editor.text();
    editor.undo();
    QVERIFY(editor.text() != afterEdits);
    editor.redo();
    QCOMPARE(editor.text(), afterEdits);
}

void TestTextInput::testEditingFinishedOnReturnAndBlur() {
    TextInput input;
    QSignalSpy finishedSpy(&input, &TextInput::editingFinished);
    QSignalSpy acceptedSpy(&input, &TextInput::accepted);

    // Gaining focus must not emit editingFinished.
    input.setActiveFocus(true);
    QCOMPARE(finishedSpy.count(), 0);

    // Pressing Return emits both accepted and editingFinished.
    KeyEvent ret(Qt::Key_Return, QStringLiteral("\r"), 0);
    input.keyPressEvent(&ret);
    QCOMPARE(acceptedSpy.count(), 1);
    QCOMPARE(finishedSpy.count(), 1);

    // Losing active focus emits editingFinished without emitting accepted.
    input.setActiveFocus(false);
    QCOMPARE(acceptedSpy.count(), 1);
    QCOMPARE(finishedSpy.count(), 2);

    // Redundant false write does not emit again.
    input.setActiveFocus(false);
    QCOMPARE(finishedSpy.count(), 2);
}

void TestTextInput::testQmlSurface() {
    qmlRegisterType<TextInput>("QmlTuiTextInputTest", 1, 0, "TextInput");
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQml
        import QmlTuiTextInputTest 1.0

        TextInput {
            text: "123"
            maximumLength: 2
            placeholderText: "digits"
            echoMode: TextInput.Password
            validator: /[0-9]+/
        }
    )",
                      QUrl());

    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    TextInput* input = qobject_cast<TextInput*>(object.get());
    QVERIFY(input);
    QCOMPARE(input->text(), QString("12"));
    QCOMPARE(input->placeholderText(), QString("digits"));
    QCOMPARE(input->echoMode(), TextInput::Password);
    QVERIFY(input->acceptableInput());
}

QTEST_MAIN(TestTextInput)
#include "test_text_input.moc"
