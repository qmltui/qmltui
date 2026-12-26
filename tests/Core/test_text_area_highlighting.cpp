#include <QTest>
#include <QSignalSpy>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QElapsedTimer>
#include <QmlTui/Core/Items/TextArea.h>
#include <QmlTui/Core/Primitives/HighlightRange.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include <QmlTui/Core/Engine/KeyEvent.h>
#include "../TestPaint.h"
#include <climits>
#include <memory>

using namespace qmltui;

static TextGridBuffer frame(TextArea& area, int width = 40, int height = 10) {
    TextGridBuffer buffer;
    buffer.resize(width, height);
    area.setWidth(width);
    area.setHeight(height);
    testing::paintItem(area, buffer, 0, 0);
    return buffer;
}

class TestTextAreaHighlighting : public QObject {
    Q_OBJECT
private slots:
    void valuesAndResets();
    void qmlStructuredValue();
    void validationAndRejection();
    void layerPrecedence();
    void graphemeSnapping();
    void textEditInvalidation();
    void rendering();
    void scrolledRendering();
    void transparentHighlights();
    void cursorPropertiesAndRendering();
    void acceptedSignal();
    void tabHandling();
    void showWhitespaceRendering();
    void selectPasteUndo();
    void largeDocumentLineIndexScaling();
    void placeholderColorTabStopsAltKeysAndResize();
    void cachedRepaintConsistencyAndTiming();
};

void TestTextAreaHighlighting::valuesAndResets() {
    HighlightRange r;
    QCOMPARE(r.start(), 0);
    QCOMPARE(r.length(), 0);
    QVERIFY(!r.color().isValid());
    QVERIFY(!r.backgroundColor().isValid());
    QVERIFY(!r.hasBold());

    r.setStart(5);
    r.setLength(10);
    r.setColor(Color("#ff0000"));
    r.setBackgroundColor(Color("#00ff00"));
    r.setBold(true);
    r.setItalic(true);
    r.setUnderline(true);
    r.setDim(true);
    r.setReversed(true);

    QCOMPARE(r.start(), 5);
    QCOMPARE(r.length(), 10);
    QCOMPARE(r.color(), Color("#ff0000"));
    QCOMPARE(r.backgroundColor(), Color("#00ff00"));
    QVERIFY(r.bold());
    QVERIFY(r.hasBold());
    QVERIFY(r.italic());
    QVERIFY(r.underline());
    QVERIFY(r.dim());
    QVERIFY(r.reversed());

    HighlightRange copy = r;
    QCOMPARE(copy, r);

    r.resetColor();
    r.resetBackgroundColor();
    r.resetBold();
    r.resetItalic();
    r.resetUnderline();
    r.resetDim();
    r.resetReversed();

    QVERIFY(!r.color().isValid());
    QVERIFY(!r.backgroundColor().isValid());
    QVERIFY(!r.hasBold());
    QVERIFY(!r.hasItalic());
    QVERIFY(!r.hasUnderline());
    QVERIFY(!r.hasDim());
    QVERIFY(!r.hasReversed());
    QVERIFY(copy != r);
}

void TestTextAreaHighlighting::qmlStructuredValue() {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        pragma ComponentBehavior: Bound
        import QmlTui
        TextArea {
            text: "Hello world QML"
            function applyHighlights(): bool {
                return setHighlightLayer("syntax", [
                    { start: 0, length: 5, color: "#ff0000", bold: true },
                    { start: 6, length: 5, backgroundColor: "#0000ff" }
                ], textRevision)
            }
        }
    )",
                      QUrl());

    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto* area = qobject_cast<TextArea*>(object.get());
    QVERIFY(area);

    bool result = false;
    QVERIFY(QMetaObject::invokeMethod(area, "applyHighlights", Q_RETURN_ARG(bool, result)));
    QVERIFY(result);

    auto buffer = frame(*area);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, 0xffff0000u);
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Bold);
    QCOMPARE(buffer.cellAt(6, 0).bgColor, 0xff0000ffu);
}

void TestTextAreaHighlighting::validationAndRejection() {
    TextArea area;
    area.setText(QStringLiteral("0123456789"));
    const quint64 rev = area.textRevision();

    // Valid range
    HighlightRange validRange(0, 5, Color("red"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("layer1"), {validRange}, rev));

    // Stale revision
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {validRange}, rev - 1));

    // Future revision
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {validRange}, rev + 1));

    // Empty layer name
    QVERIFY(!area.setHighlightLayer(QString(), {validRange}, rev));

    // Negative start
    HighlightRange negStart(-1, 5);
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {negStart}, rev));

    // Negative length
    HighlightRange negLength(2, -1);
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {negLength}, rev));

    // Length exceeding bounds
    HighlightRange outOfBounds(5, 6); // 5 + 6 = 11 > 10
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {outOfBounds}, rev));

    // Extreme integer values (overflow safety tests)
    HighlightRange intMaxStart(INT_MAX, 1);
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {intMaxStart}, rev));

    HighlightRange intMaxLength(1, INT_MAX);
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {intMaxLength}, rev));

    HighlightRange intMinStart(INT_MIN, 1);
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {intMinStart}, rev));

    HighlightRange intMinLength(1, INT_MIN);
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer2"), {intMinLength}, rev));

    // Atomic rejection: list with valid followed by invalid should not modify existing layer
    HighlightRange validRange2(5, 5, Color("blue"));
    QVERIFY(!area.setHighlightLayer(QStringLiteral("layer1"), {validRange2, intMaxLength}, rev));

    // Verify layer1 is still intact from the first valid call
    auto buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("red").argb32());

    // Zero-length range is valid but produces no visual cell styling
    HighlightRange zeroLen(2, 0, Color("green"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("zero"), {zeroLen}, rev));
}

void TestTextAreaHighlighting::layerPrecedence() {
    TextArea area;
    area.setText(QStringLiteral("abcdefghij"));
    const quint64 rev = area.textRevision();

    // Layer A: priority 0, syntax (fg red, bold true)
    HighlightRange rangeA(0, 10, Color("red"));
    rangeA.setBold(true);
    QVERIFY(area.setHighlightLayer(QStringLiteral("syntax"), {rangeA}, rev, 0));

    // Layer B: priority 10, search (bg yellow) -> should override only bg, keep red fg and bold
    HighlightRange rangeB(2, 5, Color::Invalid, Color("yellow"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("search"), {rangeB}, rev, 10));

    auto buffer = frame(area);
    // At index 0: syntax only
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("red").argb32());
    QCOMPARE(buffer.cellAt(0, 0).bgColor, 0u);
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Bold);

    // At index 2: search background + syntax foreground and bold cascade
    QCOMPARE(buffer.cellAt(2, 0).fgColor, Color("red").argb32());
    QCOMPARE(buffer.cellAt(2, 0).bgColor, Color("yellow").argb32());
    QCOMPARE(buffer.cellAt(2, 0).attributes, TextAttribute::Bold);

    // Equal priority name ordering: later name in alphabetical order wins ("beta" > "alpha")
    HighlightRange rangeAlpha(0, 5, Color("blue"));
    HighlightRange rangeBeta(0, 5, Color("cyan"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("alpha"), {rangeAlpha}, rev, 5));
    QVERIFY(area.setHighlightLayer(QStringLiteral("beta"), {rangeBeta}, rev, 5));

    buffer = frame(area);
    // beta wins over alpha
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("cyan").argb32());

    // Within single layer: later entries in range list win
    HighlightRange first(0, 4, Color("green"));
    HighlightRange second(2, 2, Color("magenta"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("single"), {first, second}, rev, 20));

    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("green").argb32());
    QCOMPARE(buffer.cellAt(2, 0).fgColor, Color("magenta").argb32());

    // Strikethrough + OSC 8 link layers compose with priority ordering (even without color/attr).
    HighlightRange strikeAndLink(0, 5, TextStyle{}, QStringLiteral("https://low.example"));
    strikeAndLink.setStrikethrough(true);
    HighlightRange overrideLink(2, 2, TextStyle{}, QStringLiteral("https://high.example"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("link_low"), {strikeAndLink}, rev, 30));
    QVERIFY(area.setHighlightLayer(QStringLiteral("link_high"), {overrideLink}, rev, 40));

    buffer = frame(area);
    QVERIFY((buffer.cellAt(0, 0).attributes & TextAttribute::Strikethrough) != TextAttribute::None);
    QCOMPARE(buffer.linkUrl(buffer.cellAt(0, 0).linkId), QStringLiteral("https://low.example"));
    QCOMPARE(buffer.linkUrl(buffer.cellAt(2, 0).linkId), QStringLiteral("https://high.example"));
    QCOMPARE(buffer.linkUrl(buffer.cellAt(4, 0).linkId), QStringLiteral("https://low.example"));
    QCOMPARE(buffer.cellAt(5, 0).linkId, 0);
}

void TestTextAreaHighlighting::graphemeSnapping() {
    TextArea area;
    // Combining character: 'e' + combining acute (U+0301) at index 0..2
    area.setText(QString::fromUtf8("e\xcc\x81xyz"));
    const quint64 rev = area.textRevision();

    // Partial range covering only the base 'e' (start 0, len 1)
    HighlightRange subCluster(0, 1, Color("red"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("snap"), {subCluster}, rev));

    auto buffer = frame(area);
    // Cell 0 should contain the whole grapheme cluster and have red color
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("red").argb32());
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("e\xcc\x81"));
    // Following characters ('x') not highlighted
    QCOMPARE(buffer.cellAt(1, 0).character(), QByteArrayView("x"));
    QCOMPARE(buffer.cellAt(1, 0).fgColor, area.color().argb32());
}

void TestTextAreaHighlighting::textEditInvalidation() {
    TextArea area;
    area.setText(QStringLiteral("Initial text"));
    QSignalSpy spyRev(&area, &TextArea::textRevisionChanged);
    QSignalSpy spyHigh(&area, &TextArea::highlightsChanged);

    HighlightRange range(0, 7, Color("red"));
    QVERIFY(area.setHighlightLayer(QStringLiteral("test"), {range}, area.textRevision()));
    QCOMPARE(spyHigh.count(), 1);

    // Setting identical layer contents is a no-op: returns true, no highlightsChanged
    QVERIFY(area.setHighlightLayer(QStringLiteral("test"), {range}, area.textRevision()));
    QCOMPARE(spyHigh.count(), 1);

    // Modify text: revision increments, highlights cleared, highlightsChanged emitted once
    area.setText(QStringLiteral("Changed text"));
    QCOMPARE(spyRev.count(), 1);
    QCOMPARE(spyHigh.count(), 2);

    // Modify text again when highlights were already empty: highlightsChanged NOT emitted
    area.setText(QStringLiteral("Changed again"));
    QCOMPARE(spyRev.count(), 2);
    QCOMPARE(spyHigh.count(), 2); // No extra highlightsChanged emission

    // Synchronous rehighlighting during textChanged
    bool synchronousRehighlightSuccess = false;
    QObject::connect(&area, &TextArea::textChanged, [&]() {
        HighlightRange newRange(0, 5, Color("blue"));
        synchronousRehighlightSuccess =
            area.setHighlightLayer(QStringLiteral("sync"), {newRange}, area.textRevision());
    });

    area.setText(QStringLiteral("Fresh document content"));
    QVERIFY(synchronousRehighlightSuccess);
    auto buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("blue").argb32());

    // Cursor position changes do NOT invalidate highlights or increment revision
    const quint64 revBeforeCursor = area.textRevision();
    area.setCursorPosition(2);
    QCOMPARE(area.textRevision(), revBeforeCursor);
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("blue").argb32());
}

void TestTextAreaHighlighting::rendering() {
    TextArea area;
    area.setText(QStringLiteral("Line1\nLine2\nLine3"));
    const quint64 rev = area.textRevision();

    // Multiline highlight range covering parts of Line1 and Line2
    // "Line1\n" is 6 chars. Line2 starts at 6.
    HighlightRange multi(2, 7, Color("blue")); // covers "ne1\nLi"
    multi.setUnderline(true);
    QVERIFY(area.setHighlightLayer(QStringLiteral("multi"), {multi}, rev));

    auto buffer = frame(area);
    // Line 1: 'n' at column 2
    QCOMPARE(buffer.cellAt(2, 0).character(), QByteArrayView("n"));
    QCOMPARE(buffer.cellAt(2, 0).fgColor, Color("blue").argb32());
    QCOMPARE(buffer.cellAt(2, 0).attributes, TextAttribute::Underline);

    // Line 2: 'L' at column 0, 'i' at column 1
    QCOMPARE(buffer.cellAt(0, 1).character(), QByteArrayView("L"));
    QCOMPARE(buffer.cellAt(0, 1).fgColor, Color("blue").argb32());
    QCOMPARE(buffer.cellAt(0, 1).attributes, TextAttribute::Underline);

    // Selection reversal preserves highlight colors
    area.selectAll();
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(2, 0).fgColor, Color("blue").argb32());
    QCOMPARE(buffer.cellAt(2, 0).attributes, TextAttribute::Underline | TextAttribute::Reversed);
    area.clearSelection();

    // Disabled state preserves highlight colors and adds Dim
    area.setEnabled(false);
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(2, 0).fgColor, Color("blue").argb32());
    QCOMPARE(buffer.cellAt(2, 0).attributes, TextAttribute::Underline | TextAttribute::Dim);
    area.setEnabled(true);

    // Placeholder text receives NO document highlights
    TextArea placeholderArea;
    placeholderArea.setPlaceholderText(QStringLiteral("Enter text here..."));
    // text is empty
    HighlightRange phRange(0, 10, Color("red"));
    // submitting for empty text with length > 0 is rejected (0 + 10 > 0)
    QVERIFY(!placeholderArea.setHighlightLayer(QStringLiteral("h"), {phRange},
                                               placeholderArea.textRevision()));
    buffer = frame(placeholderArea);
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("E"));
    // Default placeholder styling (Dim), not red
    QVERIFY(buffer.cellAt(0, 0).fgColor != Color("red").argb32());
}

void TestTextAreaHighlighting::scrolledRendering() {
    TextArea area;
    area.setText(QStringLiteral("Row0-alpha\nRow1-beta\nRow2-gamma\nRow3-delta"));
    area.setWidth(40);
    area.setHeight(2);
    const quint64 rev = area.textRevision();

    // Highlight on Row 0 (hidden when scrolled) and Row 2 (visible when scrolled)
    // Row 0: "Row0-alpha\n" -> 11 chars
    // Row 1: "Row1-beta\n"  -> 10 chars (start 11)
    // Row 2: "Row2-gamma\n" -> 11 chars (start 21)
    HighlightRange r0(0, 4, Color("red"));    // "Row0"
    HighlightRange r2(21, 4, Color("green")); // "Row2"
    QVERIFY(area.setHighlightLayer(QStringLiteral("hl"), {r0, r2}, rev));

    // Scroll down by 2 lines: Row 2 is now at visible row y=0
    area.setContentY(2);
    auto buffer = frame(area, 40, 2);

    // Row 2 is rendered at visible y = 0
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("R"));
    QCOMPARE(buffer.cellAt(0, 0).fgColor, Color("green").argb32());
    // "gamma" at column 5 on visible y = 0 is unhighlighted default text
    QCOMPARE(buffer.cellAt(5, 0).character(), QByteArrayView("g"));
    QCOMPARE(buffer.cellAt(5, 0).fgColor, area.color().argb32());

    // Row 3 is rendered at visible y = 1
    QCOMPARE(buffer.cellAt(0, 1).character(), QByteArrayView("R"));
    QCOMPARE(buffer.cellAt(0, 1).fgColor, area.color().argb32());
}

void TestTextAreaHighlighting::transparentHighlights() {
    TextArea area;
    area.setText(QStringLiteral("Transparent test"));
    const quint64 rev = area.textRevision();

    HighlightRange transRange(0, 11, Color::transparent(), Color::transparent());
    transRange.setBold(true);
    QVERIFY(area.setHighlightLayer(QStringLiteral("trans"), {transRange}, rev));

    auto buffer = frame(area);
    // Cells must not contain the internal transparent tag (0x04000000)
    QVERIFY(buffer.cellAt(0, 0).fgColor != Color::TransparentTag);
    QVERIFY(buffer.cellAt(0, 0).bgColor != Color::TransparentTag);
    QCOMPARE(buffer.cellAt(0, 0).bgColor, 0u);
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Bold);
}

void TestTextAreaHighlighting::cursorPropertiesAndRendering() {
    TextArea area;
    QSignalSpy spyShape(&area, &TextArea::cursorShapeChanged);
    QSignalSpy spyColor(&area, &TextArea::cursorColorChanged);
    QSignalSpy spyVisible(&area, &TextArea::cursorVisibleChanged);

    // Defaults
    QCOMPARE(area.cursorShape(), TextArea::Block);
    QCOMPARE(area.cursorColor(), Color(Color::Invalid));
    QVERIFY(!area.cursorColor().isValid());
    QCOMPARE(area.cursorVisible(), true);

    // Setters and signals
    area.setCursorShape(TextArea::Beam);
    QCOMPARE(area.cursorShape(), TextArea::Beam);
    QCOMPARE(spyShape.count(), 1);

    area.setCursorColor(Color("cyan"));
    QCOMPARE(area.cursorColor(), Color("cyan"));
    QCOMPARE(spyColor.count(), 1);

    area.setCursorVisible(false);
    QCOMPARE(area.cursorVisible(), false);
    QCOMPARE(spyVisible.count(), 1);

    // Unfocused: no cursor rendered even if active
    area.setText(QStringLiteral("a b"));
    area.setCursorPosition(0);
    area.setActiveFocus(false);
    area.setCursorVisible(true);
    auto buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::None);

    // Focused with Block cursor (default color): reverses cell attributes
    area.setActiveFocus(true);
    area.setCursorShape(TextArea::Block);
    area.setCursorColor(Color("default"));
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("a"));
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Reversed);

    // Focused with Block cursor and explicit color: sets fgColor to cursorColor and applies
    // reverse video so the terminal preserves contrast without forcing hardcoded black text.
    area.setCursorColor(Color("#00ffff")); // cyan
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, 0xff00ffffu);
    QVERIFY((buffer.cellAt(0, 0).attributes & TextAttribute::Reversed) != TextAttribute::None);

    // Dark explicit cursorColor also uses reverse video (no hardcoded black-on-dark-blue text).
    area.setCursorColor(Color("#102030"));
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, 0xff102030u);
    QCOMPARE(buffer.cellAt(0, 0).bgColor, 0u);
    QVERIFY((buffer.cellAt(0, 0).attributes & TextAttribute::Reversed) != TextAttribute::None);

    // Cursor inside selection: toggles Reversed so cursor remains distinct
    area.setCursorColor(Color("default"));
    area.setCursorPosition(2);
    KeyEvent shiftLeft(Qt::Key_Left, "", Qt::ShiftModifier);
    area.keyPressEvent(&shiftLeft);
    QCOMPARE(area.selectionStart(), 1);
    QCOMPARE(area.selectionEnd(), 2);
    QCOMPARE(area.cursorPosition(), 1);
    buffer = frame(area);
    // Over the cursor cell (1, 0), Reversed attribute is toggled off (0)
    QCOMPARE(buffer.cellAt(1, 0).attributes & TextAttribute::Reversed, TextAttribute::None);
    area.clearSelection();

    // Beam cursor: on space renders '│', over character renders as block
    area.setCursorShape(TextArea::Beam);
    area.setCursorPosition(1); // at the space in "a b"
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(1, 0).character(), QByteArrayView("\xe2\x94\x82"));

    area.setCursorPosition(0); // over 'a'
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("a"));
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Reversed);

    // Underline cursor: on space renders '_', over character underlines it
    area.setCursorShape(TextArea::Underline);
    area.setCursorPosition(1); // space
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(1, 0).character(), QByteArrayView("_"));

    area.setCursorPosition(0); // over 'a'
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("a"));
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Underline);

    // Over an already-underlined character, Underline cursor falls back to block (Reversed)
    HighlightRange ul(0, 1, Color::Invalid);
    ul.setUnderline(true);
    QVERIFY(area.setHighlightLayer(QStringLiteral("ul"), {ul}, area.textRevision()));
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).attributes & TextAttribute::Reversed, TextAttribute::Reversed);
    area.clearHighlights();

    // HollowBlock cursor: on space renders '▯', over character underlines it
    area.setCursorShape(TextArea::HollowBlock);
    area.setCursorPosition(1); // space
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(1, 0).character(), QByteArrayView("\xe2\x96\xaf"));

    area.setCursorPosition(0); // over 'a'
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("a"));
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Underline);

    // cursorVisible false: no cursor painted
    area.setCursorVisible(false);
    buffer = frame(area);
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::None);
}

void TestTextAreaHighlighting::acceptedSignal() {
    TextArea area;
    area.setActiveFocus(true);
    QSignalSpy spy(&area, &TextArea::accepted);

    // Regular Enter inserts newline, does not emit accepted
    KeyEvent enterEv(Qt::Key_Return, "\n", Qt::NoModifier);
    area.keyPressEvent(&enterEv);
    QCOMPARE(spy.count(), 0);
    QCOMPARE(area.text(), QStringLiteral("\n"));

    // Ctrl+Return emits accepted
    KeyEvent ctrlReturnEv(Qt::Key_Return, "\n", Qt::ControlModifier);
    area.keyPressEvent(&ctrlReturnEv);
    QCOMPARE(spy.count(), 1);
    QVERIFY(ctrlReturnEv.isAccepted());

    // Ctrl+Enter emits accepted
    KeyEvent ctrlEnterEv(Qt::Key_Enter, "\n", Qt::ControlModifier);
    area.keyPressEvent(&ctrlEnterEv);
    QCOMPARE(spy.count(), 2);
    QVERIFY(ctrlEnterEv.isAccepted());
}

void TestTextAreaHighlighting::tabHandling() {
    TextArea area;
    area.setActiveFocus(true);
    QSignalSpy spyFocusChange(&area, &TextArea::tabChangesFocusChanged);
    QSignalSpy spyDistanceChange(&area, &TextArea::tabStopDistanceChanged);
    QSignalSpy spyTextChanged(&area, &TextArea::textChanged);

    // 1. Defaults
    QCOMPARE(area.tabChangesFocus(), false);
    QCOMPARE(area.tabStopDistance(), 4);

    // Setters and signals
    area.setTabChangesFocus(true);
    QCOMPARE(area.tabChangesFocus(), true);
    QCOMPARE(spyFocusChange.count(), 1);

    area.setTabStopDistance(2);
    QCOMPARE(area.tabStopDistance(), 2);
    QCOMPARE(spyDistanceChange.count(), 1);

    // Sanitization: cannot be less than 1
    area.setTabStopDistance(0);
    QCOMPARE(area.tabStopDistance(), 1);

    // Reset for tab input testing
    area.setTabChangesFocus(false);
    area.setTabStopDistance(4);

    // 2. Tab insertion at col 0 inserts 4 spaces and accepts event
    KeyEvent tabEv(Qt::Key_Tab, "", Qt::NoModifier);
    area.keyPressEvent(&tabEv);
    QVERIFY(tabEv.isAccepted());
    QCOMPARE(area.text(), QStringLiteral("    "));
    QCOMPARE(area.cursorPosition(), 4);
    QCOMPARE(spyTextChanged.count(), 1);

    // 3. Tab insertion at col 4 inserts 4 more spaces
    KeyEvent tabEv2(Qt::Key_Tab, "", Qt::NoModifier);
    area.keyPressEvent(&tabEv2);
    QVERIFY(tabEv2.isAccepted());
    QCOMPARE(area.text(), QStringLiteral("        "));
    QCOMPARE(area.cursorPosition(), 8);

    // 4. Backtab unindents 4 spaces back to col 4
    KeyEvent backtabEv(Qt::Key_Backtab, "", Qt::ShiftModifier);
    area.keyPressEvent(&backtabEv);
    QVERIFY(backtabEv.isAccepted());
    QCOMPARE(area.text(), QStringLiteral("    "));
    QCOMPARE(area.cursorPosition(), 4);

    // 5. Another Backtab unindents back to col 0
    KeyEvent backtabEv2(Qt::Key_Backtab, "", Qt::ShiftModifier);
    area.keyPressEvent(&backtabEv2);
    QVERIFY(backtabEv2.isAccepted());
    QCOMPARE(area.text(), QStringLiteral(""));
    QCOMPARE(area.cursorPosition(), 0);

    // 6. Backtab at col 0 has nothing to unindent: leaves event unaccepted so InputRouter can cycle
    // focus backward
    KeyEvent backtabEv3(Qt::Key_Backtab, "", Qt::ShiftModifier);
    area.keyPressEvent(&backtabEv3);
    QVERIFY(!backtabEv3.isAccepted());

    // 7. Align to next tab stop (e.g. typing 2 chars, then Tab inserts 2 spaces to reach 4)
    area.setText(QStringLiteral("ab"));
    area.setCursorPosition(2);
    KeyEvent tabAlignEv(Qt::Key_Tab, "", Qt::NoModifier);
    area.keyPressEvent(&tabAlignEv);
    QVERIFY(tabAlignEv.isAccepted());
    QCOMPARE(area.text(), QStringLiteral("ab  "));
    QCOMPARE(area.cursorPosition(), 4);

    // 8. tabChangesFocus == true: Tab leaves event unaccepted, text unchanged
    area.setTabChangesFocus(true);
    KeyEvent tabSkipEv(Qt::Key_Tab, "", Qt::NoModifier);
    area.keyPressEvent(&tabSkipEv);
    QVERIFY(!tabSkipEv.isAccepted());
    QCOMPARE(area.text(), QStringLiteral("ab  "));

    // 9. readOnly == true and tabChangesFocus == false: consumes Tab without altering text
    area.setTabChangesFocus(false);
    area.setReadOnly(true);
    KeyEvent tabRoEv(Qt::Key_Tab, "", Qt::NoModifier);
    area.keyPressEvent(&tabRoEv);
    QVERIFY(tabRoEv.isAccepted());
    QCOMPARE(area.text(), QStringLiteral("ab  "));
}

void TestTextAreaHighlighting::showWhitespaceRendering() {
    TextArea area;
    area.setText(QStringLiteral("  hello world\n    indented"));
    QCOMPARE(area.showWhitespace(), false);

    auto defaultBuf = frame(area, 20, 4);
    QCOMPARE(defaultBuf.cellAt(0, 0).character(), QByteArrayView(" "));
    QCOMPARE(defaultBuf.cellAt(1, 0).character(), QByteArrayView(" "));
    QCOMPARE(defaultBuf.cellAt(2, 0).character(), QByteArrayView("h"));

    QSignalSpy spy(&area, &TextArea::showWhitespaceChanged);
    area.setShowWhitespace(true);
    QCOMPARE(area.showWhitespace(), true);
    QCOMPARE(spy.count(), 1);

    auto wsBuf = frame(area, 20, 4);
    // Leading indentation spaces on line 0 render as dim middle dots
    QCOMPARE(wsBuf.cellAt(0, 0).character(), QByteArrayView("\xc2\xb7"));
    QVERIFY((wsBuf.cellAt(0, 0).attributes & TextAttribute::Dim) != TextAttribute::None);
    QCOMPARE(wsBuf.cellAt(1, 0).character(), QByteArrayView("\xc2\xb7"));
    QVERIFY((wsBuf.cellAt(1, 0).attributes & TextAttribute::Dim) != TextAttribute::None);
    // Non-space character and interior space after non-space are normal
    QCOMPARE(wsBuf.cellAt(2, 0).character(), QByteArrayView("h"));
    QVERIFY((wsBuf.cellAt(2, 0).attributes & TextAttribute::Dim) == TextAttribute::None);
    QCOMPARE(wsBuf.cellAt(7, 0).character(), QByteArrayView(" "));
    QVERIFY((wsBuf.cellAt(7, 0).attributes & TextAttribute::Dim) == TextAttribute::None);

    // Line 1 leading indentation spaces also render as dim middle dots
    for (int col = 0; col < 4; ++col) {
        QCOMPARE(wsBuf.cellAt(col, 1).character(), QByteArrayView("\xc2\xb7"));
        QVERIFY((wsBuf.cellAt(col, 1).attributes & TextAttribute::Dim) != TextAttribute::None);
    }
    QCOMPARE(wsBuf.cellAt(4, 1).character(), QByteArrayView("i"));

    // Underlying text remains unmodified spaces
    QCOMPARE(area.text(), QStringLiteral("  hello world\n    indented"));
}

void TestTextAreaHighlighting::selectPasteUndo() {
    TextArea area;
    area.setText(QStringLiteral("Button {\n    col\n}"));

    area.select(13, 16);
    QCOMPARE(area.selectionStart(), 13);
    QCOMPARE(area.selectionEnd(), 16);
    QCOMPARE(area.selectedText(), QStringLiteral("col"));

    area.paste(QStringLiteral("color: "));
    QCOMPARE(area.text(), QStringLiteral("Button {\n    color: \n}"));
    QCOMPARE(area.cursorPosition(), 20);
    QVERIFY(area.canUndo());

    area.undo();
    QCOMPARE(area.text(), QStringLiteral("Button {\n    col\n}"));
    QCOMPARE(area.selectedText(), QStringLiteral("col"));
}

void TestTextAreaHighlighting::largeDocumentLineIndexScaling() {
    TextArea area;
    area.setWidth(32);
    area.setHeight(5);

    QStringList lines;
    lines.reserve(5002);
    lines.append(QString()); // empty leading line 0
    for (int i = 1; i <= 5000; ++i) {
        lines.append(QStringLiteral("L%1:一二abc").arg(i, 4, 10, QLatin1Char('0')));
    }
    lines.append(QString()); // empty trailing line 5001
    const QString doc = lines.join(QLatin1Char('\n'));
    area.setText(doc);
    area.setActiveFocus(true);

    // Seek directly near the bottom of the 5002-line document.
    area.setContentY(4996);
    QCOMPARE(area.contentY(), 4996);

    const TextGridBuffer buf = frame(area, 32, 5);
    // Row 0 of viewport is line 4996 ("L4996:一二abc").
    QCOMPARE(buf.cellAt(0, 0).character(), QByteArrayView("L"));
    QCOMPARE(buf.cellAt(1, 0).character(), QByteArrayView("4"));
    QCOMPARE(buf.cellAt(2, 0).character(), QByteArrayView("9"));
    QCOMPARE(buf.cellAt(3, 0).character(), QByteArrayView("9"));
    QCOMPARE(buf.cellAt(4, 0).character(), QByteArrayView("6"));
    QCOMPARE(buf.cellAt(6, 0).character(), QByteArrayView("一"));
    QCOMPARE(buf.cellAt(8, 0).character(), QByteArrayView("二"));
    QCOMPARE(buf.cellAt(10, 0).character(), QByteArrayView("a"));

    // Place cursor at end of line 4998 and navigate Up/Down preserving display column.
    const int line4998End = static_cast<int>(doc.indexOf(QStringLiteral("L4999:"))) - 1;
    area.setCursorPosition(line4998End);
    QCOMPARE(area.cursorPosition(), line4998End);

    KeyEvent up(Qt::Key_Up, QString(), Qt::NoModifier);
    area.keyPressEvent(&up);
    const int line4997End = static_cast<int>(doc.indexOf(QStringLiteral("L4998:"))) - 1;
    QCOMPARE(area.cursorPosition(), line4997End);

    KeyEvent home(Qt::Key_Home, QString(), Qt::NoModifier);
    area.keyPressEvent(&home);
    const int line4997Start = static_cast<int>(doc.indexOf(QStringLiteral("L4997:")));
    QCOMPARE(area.cursorPosition(), line4997Start);
}

void TestTextAreaHighlighting::placeholderColorTabStopsAltKeysAndResize() {
    // 1. Explicit placeholderColor paints empty TextArea placeholder.
    TextArea area;
    area.setPlaceholderText(QStringLiteral("Hint"));
    area.setPlaceholderColor(Color("#336699"));
    auto buf = frame(area, 20, 4);
    QCOMPARE(buf.cellAt(0, 0).character(), QByteArrayView("H"));
    QCOMPARE(buf.cellAt(0, 0).fgColor, 0xff336699u);

    // 2. Literal '\t' expands to the configured tabStopDistance.
    area.setTabStopDistance(4);
    area.setText(QStringLiteral("a\tb\nc\td"));
    buf = frame(area, 20, 4);
    QCOMPARE(buf.cellAt(0, 0).character(), QByteArrayView("a"));
    QCOMPARE(buf.cellAt(4, 0).character(), QByteArrayView("b"));

    // 3. Alt+Left/Right move by word, Ctrl+E jumps to line end, and readOnly blocks editing
    // shortcuts (Ctrl+K, Ctrl+W, Ctrl+U).
    area.setActiveFocus(true);
    area.setText(QStringLiteral("alpha beta gamma"));
    area.setCursorPosition(area.text().size());
    KeyEvent altLeft(Qt::Key_Left, QString(), Qt::AltModifier);
    area.keyPressEvent(&altLeft);
    QVERIFY(altLeft.isAccepted());
    QCOMPARE(area.cursorPosition(), 11); // start of "gamma"

    KeyEvent home(Qt::Key_Home, QString(), Qt::NoModifier);
    area.keyPressEvent(&home);
    QCOMPARE(area.cursorPosition(), 0);

    KeyEvent altRight(Qt::Key_Right, QString(), Qt::AltModifier);
    area.keyPressEvent(&altRight);
    QVERIFY(altRight.isAccepted());
    QCOMPARE(area.cursorPosition(), 6); // start of "beta"

    KeyEvent ctrlE(Qt::Key_E, QString(), Qt::ControlModifier);
    area.keyPressEvent(&ctrlE);
    QVERIFY(ctrlE.isAccepted());
    QCOMPARE(area.cursorPosition(), area.text().size());

    area.setReadOnly(true);
    KeyEvent ctrlW(Qt::Key_W, QString(), Qt::ControlModifier);
    area.keyPressEvent(&ctrlW);
    KeyEvent ctrlU(Qt::Key_U, QString(), Qt::ControlModifier);
    area.keyPressEvent(&ctrlU);
    KeyEvent ctrlK(Qt::Key_K, QString(), Qt::ControlModifier);
    area.keyPressEvent(&ctrlK);
    QCOMPARE(area.text(), QStringLiteral("alpha beta gamma"));
    area.setReadOnly(false);

    // 4. Shrinking viewport height keeps the cursor line inside the visible window.
    area.setWidth(20);
    area.setHeight(6);
    area.setContentY(0);
    area.setText(QStringLiteral("L0\nL1\nL2\nL3\nL4\nL5"));
    area.setCursorPosition(area.text().size()); // on L5 (line 5)
    QCOMPARE(area.contentY(), 0);
    area.setHeight(2);
    QVERIFY2(area.contentY() >= 4, qPrintable(QString::number(area.contentY())));
}

void TestTextAreaHighlighting::cachedRepaintConsistencyAndTiming() {
    TextArea area;
    QString longText;
    for (int i = 0; i < 500; ++i) {
        longText += QStringLiteral("token%1 = func%2(arg%3);\n").arg(i).arg(i).arg(i);
    }
    area.setText(longText);
    const quint64 rev = area.textRevision();

    // 1000 syntax ranges (every 10 code units, length 5)
    QList<HighlightRange> ranges;
    for (int i = 0; i < 1000; ++i) {
        ranges.append(HighlightRange(i * 10, 5, Color("cyan")));
    }
    QVERIFY(area.setHighlightLayer(QStringLiteral("perf_syntax"), ranges, rev, 0));

    // 1000 deeply overlapping higher-priority search ranges (covers [0, 2048))
    QList<HighlightRange> nestedOverlaps;
    for (int i = 0; i < 1000; ++i) {
        HighlightRange r(i * 2, 50, Color::Invalid, Color("yellow"));
        r.setBold(true);
        nestedOverlaps.append(r);
    }
    QVERIFY(area.setHighlightLayer(QStringLiteral("perf_search"), nestedOverlaps, rev, 10));

    // Verify composed styles on the first painted frame:
    // col 0..4 ("token") has both syntax (cyan fg) and search (yellow bg + bold),
    // col 5..9 ("0 = f") has only search (yellow bg + bold, not cyan fg).
    const TextGridBuffer first = frame(area);
    const uint32_t cyan = Color("cyan").paintedArgb32();
    const uint32_t yellow = Color("yellow").paintedArgb32();
    QCOMPARE(first.cellAt(0, 0).fgColor, cyan);
    QCOMPARE(first.cellAt(0, 0).bgColor, yellow);
    QVERIFY((first.cellAt(0, 0).attributes & TextAttribute::Bold) != TextAttribute::None);
    QVERIFY(first.cellAt(6, 0).fgColor != cyan);
    QCOMPARE(first.cellAt(6, 0).bgColor, yellow);
    QVERIFY((first.cellAt(6, 0).attributes & TextAttribute::Bold) != TextAttribute::None);

    // Repeated repaints reusing the composed cache must produce byte-identical frames promptly.
    const std::string expectedAnsi = first.toAnsiString();
    QElapsedTimer repaintTimer;
    repaintTimer.start();
    for (int frameCount = 0; frameCount < 20; ++frameCount) {
        QCOMPARE(frame(area).toAnsiString(), expectedAnsi);
    }
    QVERIFY2(
        repaintTimer.elapsed() < 2000,
        qPrintable(QStringLiteral("20 cached repaints took %1 ms").arg(repaintTimer.elapsed())));
}

QTEST_GUILESS_MAIN(TestTextAreaHighlighting)
#include "test_text_area_highlighting.moc"
