#include <QTest>
#include <QObject>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include <QmlTui/Core/Items/Text.h>
#include <QmlTui/Core/Primitives/Color.h>
#include "../TestPaint.h"
#include <QString>

#include <limits>

using namespace qmltui;
using qmltui::testing::paintItem;

class TestTextGridBuffer : public QObject {
    Q_OBJECT

private slots:
    void testResize();
    void testClear();
    void testCellAccess();
    void testColorValue();
    void testDefaultForeground();
    void testDiff();
    void testDiffBatchesContiguousCells();
    void testDiffReusesStyleAcrossRuns();
    void testDiffEmitsStyleTransitions();
    void testDiffHandlesWideCharacterTransitions();
    void testRelativeDiffBatchesContiguousCells();
    void testStyledTextSerialization();
    void testExtendedAttributeSerialization();
    void testHtmlTagParsing();
    void testTextFormatModes();
    void testDrawingHelpers();
    void testInvalidResize();
    void testControlCharactersAreVisible();
    void testWriteTextAppendsZeroWidthCluster();
    void testWriteTextLongCluster();
    void testRowAnsiTrimsDefaultBlanks();
    void testCopiedBufferComparesEqual();
    void testToAnsiStringExactRow();
    void testFillRectResetsAttributesAndSplitsWideGlyphs();
    void testMinClipXZeroWidthMark();
    void testCellAppendCharacterMaxGraphemeCap();
    void testSetGraphemeWideAndContinuation();
    void testSetGraphemeZeroWidthAppendsToBase();
    void testSetGraphemeClipsAtRightEdge();
    void testSetGraphemeTransparentBgPreservesUnderlying();
    void testSetGraphemeOutsideBufferAdvances();
    void testDiffUsesEraseToEndOfLine();
    void testDiffEraseRespectsMinimum();
    void testDiffEraseNotUsedWhenTailStyled();
    void testDiffAppendsIntoCallerString();
    void testDiffLargeCoordinates();
    void testOsc8Hyperlinks();
    void testCellSetCharacterMaxGraphemeCap();
    void testGlyphTableBoundedFallback();
    void testDimArgb32AndDimRect();
};

void TestTextGridBuffer::testResize() {
    TextGridBuffer buffer;
    QCOMPARE(buffer.width(), 0);
    QCOMPARE(buffer.height(), 0);

    buffer.resize(10, 5);
    QCOMPARE(buffer.width(), 10);
    QCOMPARE(buffer.height(), 5);

    QVERIFY(buffer.contains(0, 0));
    QVERIFY(!buffer.contains(100, 100));
    QCOMPARE(buffer.tryCellAt(100, 100), nullptr);
    const TextGridBuffer& constBuffer = buffer;
    QCOMPARE(constBuffer.tryCellAt(100, 100), nullptr);
}

void TestTextGridBuffer::testClear() {
    TextGridBuffer buffer;
    buffer.resize(5, 5);
    buffer.cellAt(2, 2).setCharacter("X");
    QCOMPARE(QString::fromUtf8(buffer.cellAt(2, 2).character().toByteArray()), QString("X"));

    buffer.clear();
    QCOMPARE(QString::fromUtf8(buffer.cellAt(2, 2).character().toByteArray()), QString(" "));
}

void TestTextGridBuffer::testCellAccess() {
    TextGridBuffer buffer;
    buffer.resize(2, 2);
    buffer.cellAt(0, 0).setCharacter("A");
    buffer.cellAt(1, 1).setCharacter("B");

    QCOMPARE(QString::fromUtf8(buffer.cellAt(0, 0).character().toByteArray()), QString("A"));
    QCOMPARE(QString::fromUtf8(buffer.cellAt(1, 1).character().toByteArray()), QString("B"));
    QCOMPARE(QString::fromUtf8(buffer.cellAt(0, 1).character().toByteArray()), QString(" "));

    QVERIFY(buffer.contains(0, 0));
    QVERIFY(buffer.contains(1, 1));
    QVERIFY(!buffer.contains(-1, 0));
    QVERIFY(!buffer.contains(0, -1));
    QVERIFY(!buffer.contains(2, 0));
    QVERIFY(!buffer.contains(0, 2));
    QVERIFY(buffer.tryCellAt(1, 0));
    QCOMPARE(buffer.tryCellAt(-1, 0), nullptr);
    QCOMPARE(buffer.tryCellAt(2, 1), nullptr);

    const TextGridBuffer& constBuffer = buffer;
    QVERIFY(constBuffer.tryCellAt(0, 1));
    QCOMPARE(constBuffer.tryCellAt(0, 2), nullptr);
}

void TestTextGridBuffer::testColorValue() {
    const Color red(" red ");
    QVERIFY(red.isValid());
    QVERIFY(!red.isAnsiIndex());
    QCOMPARE(red, Color("#ff0000"));
    QCOMPARE(red.argb32(), 0xffff0000U);
    QCOMPARE(red.toString(), QStringLiteral("#ff0000"));
    QCOMPARE(Color("#ff0000").toString(), QStringLiteral("#ff0000"));

    QCOMPARE(Color("#0f8").argb32(), 0xff00ff88U);
    QCOMPARE(Color("#80402010").argb32(), 0x80402010U);
    QCOMPARE(Color("DarkSlateGrey").argb32(), 0xff2f4f4fU);
    QCOMPARE(Color("aliceblue").argb32(), 0xfff0f8ffU);
    QCOMPARE(Color::fromRgba(0.2, 0.4, 0.6, 0.5).argb32(), 0x80336699U);
    QCOMPARE(Color::fromRgba(-1.0, 2.0, 0.5, 2.0).argb32(), 0xff00ff80U);
    QCOMPARE(Color::fromRgba(1.0, 0.0, 0.0).argb32(), 0xffff0000U);
    QVERIFY(!Color::fromRgba(std::numeric_limits<qreal>::quiet_NaN(), 0.0, 0.0, 1.0).isValid());
    QVERIFY(Color().isValid());
    QVERIFY(Color().isDefault());
    QVERIFY(!Color(Color::Invalid).isValid());
    QVERIFY(!Color("not-a-color").isValid());
    QVERIFY(!Color("#xyz").isValid());

    TextGridBuffer buffer;
    QVERIFY(buffer.resize(2, 1));
    buffer.writeText(0, 0, QStringLiteral("X"), Color("tomato"), Color("navy"));
    QCOMPARE(buffer.cellAt(0, 0).foreground(), Color("tomato"));
    QCOMPARE(buffer.cellAt(0, 0).background(), Color("navy"));

    Cell& cell = buffer.cellAt(1, 0);
    cell.setForeground(Color("gold"));
    cell.setBackground(Color("transparent"));
    QCOMPARE(cell.fgColor, 0xffffd700U);
    QCOMPARE(cell.bgColor, 0x00000000U);
}

void TestTextGridBuffer::testDiff() {
    TextGridBuffer b1, b2;
    b1.resize(2, 2);
    b2.resize(2, 2);

    b2.cellAt(0, 0).setCharacter("A");

    std::string diff = b1.diff(b2);
    QVERIFY(diff.find("A") != std::string::npos);
    QVERIFY(b2.diff(b2).empty());
}

void TestTextGridBuffer::testDefaultForeground() {
    Cell cell;
    cell.setCharacter("X");
    QCOMPARE(cell.fgColor, 0u);
    QCOMPARE(cell.bgColor, 0u);

    TextGridBuffer buffer;
    QVERIFY(buffer.resize(10, 8));
    buffer.cellAt(0, 0).setCharacter("X");
    buffer.writeText(0, 1, QStringLiteral("Text"));
    buffer.setGrapheme(0, 2, QByteArrayView("A"), 1);
    const QString wide = QString::fromUtf8("中");
    buffer.setGrapheme(0, 3, QStringView(wide), 2);
    buffer.drawLine(0, 4, 9, 4);
    buffer.drawBox(0, 5, 4, 3);
    buffer.fillRect(5, 5, 4, 3, "#");
    for (int y = 0; y < buffer.height(); ++y)
        for (int x = 0; x < buffer.width(); ++x) {
            QCOMPARE(buffer.cellAt(x, y).fgColor, 0u);
            QCOMPARE(buffer.cellAt(x, y).bgColor, 0u);
        }
    QVERIFY(buffer.cellAt(1, 3).continuation);

    buffer.writeText(0, 0, QStringLiteral("White"), 0xFFFFFFFF);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, 0xFFFFFFFFu);
    buffer.clear();
    QCOMPARE(buffer.cellAt(0, 0).fgColor, 0u);
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray(" "));
}

static int occurrenceCount(const std::string& text, const std::string& needle) {
    int count = 0;
    size_t position = 0;
    while ((position = text.find(needle, position)) != std::string::npos) {
        ++count;
        position += needle.size();
    }
    return count;
}

void TestTextGridBuffer::testDiffBatchesContiguousCells() {
    TextGridBuffer before, after;
    before.resize(80, 1);
    after.resize(80, 1);
    after.fillRect(0, 0, 80, 1, "X");

    const std::string diff = before.diff(after);
    QCOMPARE(occurrenceCount(diff, "\033[1;1H"), 1);
    QCOMPARE(occurrenceCount(diff, "\033[1;2H"), 0);
    QCOMPARE(occurrenceCount(diff, "\033[0m"), 1);
    QVERIFY(diff.size() < 200);
    QVERIFY(diff.find(std::string(80, 'X')) != std::string::npos);
}

void TestTextGridBuffer::testDiffReusesStyleAcrossRuns() {
    TextGridBuffer before, after;
    before.resize(5, 1);
    after.resize(5, 1);
    after.cellAt(0, 0).setCharacter("A");
    after.cellAt(2, 0).setCharacter("B");

    const std::string diff = before.diff(after);
    QCOMPARE(occurrenceCount(diff, "\033[0m"), 1);
    QCOMPARE(occurrenceCount(diff, "38;"), 0);
    QCOMPARE(occurrenceCount(diff, "H"), 2);
}

void TestTextGridBuffer::testDiffEmitsStyleTransitions() {
    TextGridBuffer before, after;
    before.resize(2, 1);
    after.resize(2, 1);
    after.cellAt(0, 0).setCharacter("A");
    after.cellAt(0, 0).fgColor = 0xFFFF0000;
    after.cellAt(0, 0).bgColor = 0xFF0000FF;
    after.cellAt(0, 0).attributes = TextAttribute::Bold;
    after.cellAt(1, 0).setCharacter("B");

    const std::string diff = before.diff(after);
    QVERIFY(diff.find("38;2;255;0;0") != std::string::npos);
    QVERIFY(diff.find("48;2;0;0;255") != std::string::npos);
    QVERIFY(diff.find("39;49;22m") != std::string::npos);
    QVERIFY(QByteArray::fromStdString(diff).endsWith("B"));

    // Clearing both Bold and Dim simultaneously emits SGR 22 once, not 22;22.
    after.cellAt(0, 0).attributes = TextAttribute::Bold | TextAttribute::Dim;
    const std::string bothIntensityDiff = before.diff(after);
    QVERIFY(bothIntensityDiff.find("22;22") == std::string::npos);
    QVERIFY(bothIntensityDiff.find("39;49;22m") != std::string::npos);
}

void TestTextGridBuffer::testDiffHandlesWideCharacterTransitions() {
    TextGridBuffer before, wide, narrow;
    before.resize(3, 1);
    wide.resize(3, 1);
    narrow.resize(3, 1);
    wide.writeText(0, 0, QString::fromUtf8("中A"));
    narrow.writeText(0, 0, QStringLiteral("A"));

    const std::string toWide = before.diff(wide);
    QCOMPARE(occurrenceCount(toWide, "H"), 1);
    QVERIFY(toWide.find(QString::fromUtf8("中A").toStdString()) != std::string::npos);

    const std::string toNarrow = wide.diff(narrow);
    QCOMPARE(occurrenceCount(toNarrow, "H"), 1);
    QVERIFY(QByteArray::fromStdString(toNarrow).endsWith("A  "));
}

void TestTextGridBuffer::testRelativeDiffBatchesContiguousCells() {
    TextGridBuffer before, after;
    before.resize(8, 2);
    after.resize(8, 2);
    after.fillRect(2, 1, 4, 1, "R");

    const std::string diff = before.diffRelative(after);
    QCOMPARE(occurrenceCount(diff, "\033[1B"), 1);
    QCOMPARE(occurrenceCount(diff, "\033[2C"), 1);
    QVERIFY(diff.find("RRRR") != std::string::npos);
}

void TestTextGridBuffer::testStyledTextSerialization() {
    Text text;
    text.setText("Agent");
    text.setBold(true);

    TextGridBuffer buffer;
    buffer.resize(text.width(), text.height());
    paintItem(text, buffer, 0, 0);

    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Bold);
    QVERIFY(buffer.toAnsiString().find("\033[1m") != std::string::npos);
}

void TestTextGridBuffer::testExtendedAttributeSerialization() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(1, 1));
    Cell& cell = buffer.cellAt(0, 0);
    cell.setCharacter("X");
    cell.attributes = TextAttribute::Blink | TextAttribute::Conceal | TextAttribute::Strikethrough;

    const std::string ansi = buffer.toAnsiString();
    QVERIFY(ansi.find("\033[5m") != std::string::npos);
    QVERIFY(ansi.find("\033[8m") != std::string::npos);
    QVERIFY(ansi.find("\033[9m") != std::string::npos);
}

void TestTextGridBuffer::testHtmlTagParsing() {
    Text text;
    text.setText("Normal <b>Bold <font color='red'>RedBold</font> Bold</b> Normal");

    // Check that tags are omitted from width
    // Visible text is: "Normal Bold RedBold Bold Normal" -> length: 31
    QCOMPARE(text.width(), 31);

    TextGridBuffer buffer;
    buffer.resize(text.width(), text.height());
    paintItem(text, buffer, 0, 0);

    // Check characters inside the buffer
    // "Normal " -> 7 chars
    QCOMPARE(QString::fromUtf8(buffer.cellAt(6, 0).character().toByteArray()), QString(" "));
    QCOMPARE(buffer.cellAt(6, 0).attributes, TextAttribute::None);

    // "Bold " -> starts at 7, length 5 (7 to 11)
    QCOMPARE(QString::fromUtf8(buffer.cellAt(7, 0).character().toByteArray()), QString("B"));
    QCOMPARE(buffer.cellAt(7, 0).attributes, TextAttribute::Bold);
    // Text's default colour is the terminal's own foreground (0 -> SGR 39), not
    // a literal RGB white that would vanish on a light theme.
    QCOMPARE(buffer.cellAt(7, 0).fgColor, 0u);

    // "RedBold" -> starts at 12, length 7
    QCOMPARE(QString::fromUtf8(buffer.cellAt(12, 0).character().toByteArray()), QString("R"));
    QCOMPARE(buffer.cellAt(12, 0).attributes, TextAttribute::Bold);
    QCOMPARE(Color::toArgb(buffer.cellAt(12, 0).fgColor), 0xFFFF0000u); // Red

    // " Bold" -> starts at 19, length 5
    QCOMPARE(QString::fromUtf8(buffer.cellAt(20, 0).character().toByteArray()), QString("B"));
    QCOMPARE(buffer.cellAt(20, 0).attributes, TextAttribute::Bold);
    QCOMPARE(buffer.cellAt(20, 0).fgColor, 0u); // restored to the terminal default

    // " Normal" -> starts at 24
    QCOMPARE(QString::fromUtf8(buffer.cellAt(25, 0).character().toByteArray()), QString("N"));
    QCOMPARE(buffer.cellAt(25, 0).attributes, TextAttribute::None); // Restored to None
}

void TestTextGridBuffer::testTextFormatModes() {
    Text text;
    text.setText("<b>Bold</b>");

    // AutoText mode (default): parses <b> and hides it
    text.setTextFormat(Text::AutoText);
    QCOMPARE(text.width(), 4);

    // PlainText mode: shows <b> verbatim
    text.setTextFormat(Text::PlainText);
    QCOMPARE(text.width(), 11); // "<b>Bold</b>" is 11 chars

    // RichText mode: parses HTML but leaves ANSI escapes verbatim (ESC is zero-width).
    text.setText("<b>Bold</b>\033[1mAnsi");
    text.setTextFormat(Text::RichText);
    // "Bold" (4) + "[1mAnsi" (7) = 11 columns.
    QCOMPARE(text.width(), 11);

    // AnsiText mode: parses ANSI but ignores HTML tags
    text.setTextFormat(Text::AnsiText);
    // HTML tags are not parsed: "<b>Bold</b>" (11 chars) + "Ansi" (4 chars) = 15 chars.
    QCOMPARE(text.width(), 15);
}

void TestTextGridBuffer::testDrawingHelpers() {
    TextGridBuffer buffer;
    buffer.resize(10, 5);

    // Test writeText
    buffer.writeText(1, 1, "Hello", 0xFF0000FF, 0x00000000, TextAttribute::Bold);
    QCOMPARE(QString::fromUtf8(buffer.cellAt(1, 1).character().toByteArray()), QString("H"));
    QCOMPARE(QString::fromUtf8(buffer.cellAt(5, 1).character().toByteArray()), QString("o"));
    QCOMPARE(buffer.cellAt(1, 1).fgColor, 0xFF0000FF);
    QCOMPARE(buffer.cellAt(1, 1).attributes, TextAttribute::Bold);

    // Test fillRect
    buffer.fillRect(0, 0, 3, 2, "#");
    QCOMPARE(QString::fromUtf8(buffer.cellAt(0, 0).character().toByteArray()), QString("#"));
    QCOMPARE(QString::fromUtf8(buffer.cellAt(2, 1).character().toByteArray()), QString("#"));

    // Test drawLine
    buffer.drawLine(0, 3, 4, 3, "-");
    QCOMPARE(QString::fromUtf8(buffer.cellAt(0, 3).character().toByteArray()), QString("-"));
    QCOMPARE(QString::fromUtf8(buffer.cellAt(4, 3).character().toByteArray()), QString("-"));

    // Test drawBox
    TextGridBuffer boxBuf;
    boxBuf.resize(4, 4);
    boxBuf.drawBox(0, 0, 4, 4);
    QCOMPARE(boxBuf.cellAt(0, 0).character().toByteArray(), QByteArray("┌"));
    QCOMPARE(boxBuf.cellAt(3, 0).character().toByteArray(), QByteArray("┐"));
    QCOMPARE(boxBuf.cellAt(0, 3).character().toByteArray(), QByteArray("└"));
    QCOMPARE(boxBuf.cellAt(3, 3).character().toByteArray(), QByteArray("┘"));
}

void TestTextGridBuffer::testInvalidResize() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 4));
    QVERIFY(!buffer.resize(-1, 4));
    QVERIFY(!buffer.resize(100000, 100000));
    QCOMPARE(buffer.width(), 4);
    QCOMPARE(buffer.height(), 4);
}

void TestTextGridBuffer::testControlCharactersAreVisible() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    buffer.writeText(0, 0, QString(QChar(0x1b)));
    QCOMPARE(QString::fromUtf8(buffer.cellAt(0, 0).character().toByteArray()),
             QString(QChar(0x241b)));
}

void TestTextGridBuffer::testWriteTextAppendsZeroWidthCluster() {
    // A zero-width cluster written after a base character joins that cell
    // rather than occupying its own column.
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    buffer.writeText(0, 0, "a");
    buffer.writeText(1, 0, QString(QChar(0x0301)));
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("a\xCC\x81"));
    QCOMPARE(buffer.cellAt(0, 0).displayWidth, uint8_t(1));
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray(" "));
}

void TestTextGridBuffer::testWriteTextLongCluster() {
    // A ZWJ emoji sequence (18 UTF-8 bytes) occupies one wide cell plus one
    // continuation cell and keeps every byte.
    const QString family = QString::fromUtf8(
        "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7");
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    buffer.writeText(1, 0, family, 0xFF00FF00, 0xFF000080);
    QCOMPARE(buffer.cellAt(1, 0).character().size(), 18);
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), family.toUtf8());
    QCOMPARE(buffer.cellAt(1, 0).displayWidth, uint8_t(2));
    QVERIFY(!buffer.cellAt(1, 0).continuation);
    QVERIFY(buffer.cellAt(2, 0).continuation);
    QVERIFY(buffer.cellAt(2, 0).character().isEmpty());
    QCOMPARE(buffer.cellAt(2, 0).displayWidth, uint8_t(0));
    QCOMPARE(buffer.cellAt(2, 0).bgColor, 0xFF000080u);
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray(" "));
    QCOMPARE(buffer.cellAt(3, 0).character().toByteArray(), QByteArray(" "));
}

void TestTextGridBuffer::testCopiedBufferComparesEqual() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(6, 2));
    buffer.writeText(0, 0, QString::fromUtf8("A\xE4\xB8\xAD\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD"),
                     0xFFFF0000, 0xFF0000FF, TextAttribute::Bold);
    buffer.fillRect(0, 1, 6, 1, "#", 0xFF00FF00);

    const TextGridBuffer copy = buffer;
    QVERIFY(buffer.diff(copy).empty());
    QVERIFY(copy.diff(buffer).empty());
    for (int x = 0; x < 6; ++x)
        for (int y = 0; y < 2; ++y)
            QVERIFY(copy.cellAt(x, y) == buffer.cellAt(x, y));

    TextGridBuffer swapped;
    QVERIFY(swapped.resize(6, 2));
    swapped.swap(buffer);
    QVERIFY(swapped.diff(copy).empty());
}

void TestTextGridBuffer::testToAnsiStringExactRow() {
    // Exact bytes for one styled row, so encoder rewrites are provably
    // byte-identical for the full-frame serialization.
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(3, 1));
    buffer.writeText(0, 0, "AB", 0xFFFF0000, 0xFF0000FF, TextAttribute::Bold);
    const std::string expected = "\033[0m\033[38;2;255;0;0m\033[48;2;0;0;255m\033[1mAB"
                                 "\033[0m \033[0m";
    QCOMPARE(QByteArray::fromStdString(buffer.toAnsiString()), QByteArray::fromStdString(expected));
}

void TestTextGridBuffer::testFillRectResetsAttributesAndSplitsWideGlyphs() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(6, 3));
    const uint8_t oldLink = buffer.registerLink(QStringLiteral("https://example.com"));
    buffer.setActiveLinkId(oldLink);
    buffer.writeText(0, 0, QString::fromUtf8("中中xy"), 0xFF123456, 0xFF654321,
                     TextAttribute::Underline);
    buffer.writeText(0, 1, QString::fromUtf8("中中"), 0xFF123456, 0xFF654321, TextAttribute::Bold);
    buffer.writeText(0, 2, QString::fromUtf8("中中"), 0xFF123456, 0xFF654321,
                     TextAttribute::Reversed);
    buffer.setActiveLinkId(0);

    // Overwriting column 1 splits the first wide glyph at column 0 and clears attributes/links.
    buffer.fillRect(1, 0, 2, 1, " ", 0xFFFFFFFF, 0xFF000000);
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray(" "));
    QCOMPARE(buffer.cellAt(0, 0).displayWidth, uint8_t(1));
    QVERIFY(!buffer.cellAt(0, 0).continuation);
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray(" "));
    QVERIFY(!buffer.cellAt(1, 0).continuation);
    QCOMPARE(buffer.cellAt(1, 0).fgColor, 0xFFFFFFFFu);
    QCOMPARE(buffer.cellAt(1, 0).bgColor, 0xFF000000u);
    QCOMPARE(buffer.cellAt(1, 0).attributes, TextAttribute::None);
    QCOMPARE(buffer.cellAt(1, 0).linkId, uint8_t(0));
    // Overwriting column 2 splits the second wide glyph's continuation at column 3.
    QCOMPARE(buffer.cellAt(3, 0).character().toByteArray(), QByteArray(" "));
    QCOMPARE(buffer.cellAt(3, 0).displayWidth, uint8_t(1));
    QVERIFY(!buffer.cellAt(3, 0).continuation);
    QCOMPARE(buffer.cellAt(4, 0).character().toByteArray(), QByteArray("x"));
    QCOMPARE(buffer.cellAt(4, 0).attributes, TextAttribute::Underline);
    QCOMPARE(buffer.cellAt(4, 0).linkId, oldLink);

    // drawLine and drawBox likewise split straddled wide glyphs and clear stale attributes/links.
    buffer.drawLine(1, 1, 2, 1, "-");
    QCOMPARE(buffer.cellAt(0, 1).character().toByteArray(), QByteArray(" "));
    QVERIFY(!buffer.cellAt(1, 1).continuation);
    QCOMPARE(buffer.cellAt(1, 1).attributes, TextAttribute::None);
    QCOMPARE(buffer.cellAt(1, 1).linkId, uint8_t(0));
    QCOMPARE(buffer.cellAt(3, 1).character().toByteArray(), QByteArray(" "));
    QVERIFY(!buffer.cellAt(3, 1).continuation);

    buffer.drawBox(1, 2, 2, 1);
    QCOMPARE(buffer.cellAt(0, 2).character().toByteArray(), QByteArray(" "));
    QVERIFY(!buffer.cellAt(1, 2).continuation);
    QCOMPARE(buffer.cellAt(1, 2).attributes, TextAttribute::None);
    QCOMPARE(buffer.cellAt(1, 2).linkId, uint8_t(0));
    QCOMPARE(buffer.cellAt(3, 2).character().toByteArray(), QByteArray(" "));
    QVERIFY(!buffer.cellAt(3, 2).continuation);
}

void TestTextGridBuffer::testMinClipXZeroWidthMark() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    buffer.setGrapheme(0, 0, "A", 1);
    buffer.setGrapheme(1, 0, "B", 1);

    // With minClipX = 1, a zero-width combining mark at x = 1 must not bleed into column 0.
    QCOMPARE(buffer.setGrapheme(1, 0, "\xCC\x81", 0, 0, 0, TextAttribute::None, /*minClipX=*/1), 0);
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("A"));
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray("B"));

    // At x = 2 > minClipX, attaching to column 1 succeeds.
    QCOMPARE(buffer.setGrapheme(2, 0, "\xCC\x81", 0, 0, 0, TextAttribute::None, /*minClipX=*/1), 0);
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray("B\xCC\x81"));
}

void TestTextGridBuffer::testCellAppendCharacterMaxGraphemeCap() {
    Cell cell;
    cell.setCharacter("a");
    for (int i = 0; i < 200; ++i) {
        cell.appendCharacter("\xCC\x81");
    }
    QVERIFY(cell.character().size() <= Cell::MaxGraphemeBytes);
    QVERIFY(cell.character().size() > 1);
    QCOMPARE(cell.character()[0], 'a');
}

void TestTextGridBuffer::testSetGraphemeWideAndContinuation() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    QCOMPARE(
        buffer.setGrapheme(1, 0, "\xE4\xB8\xAD", 2, 0xFF00FF00, 0xFF000080, TextAttribute::Bold),
        2);
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray("\xE4\xB8\xAD"));
    QCOMPARE(buffer.cellAt(1, 0).displayWidth, uint8_t(2));
    QVERIFY(!buffer.cellAt(1, 0).continuation);
    QCOMPARE(buffer.cellAt(1, 0).attributes, TextAttribute::Bold);
    QVERIFY(buffer.cellAt(2, 0).continuation);
    QVERIFY(buffer.cellAt(2, 0).character().isEmpty());
    QCOMPARE(buffer.cellAt(2, 0).displayWidth, uint8_t(0));
    QCOMPARE(buffer.cellAt(2, 0).fgColor, 0xFF00FF00u);
    QCOMPARE(buffer.cellAt(2, 0).bgColor, 0xFF000080u);
    QCOMPARE(buffer.cellAt(2, 0).attributes, TextAttribute::Bold);
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray(" "));
    QCOMPARE(buffer.cellAt(3, 0).character().toByteArray(), QByteArray(" "));
}

void TestTextGridBuffer::testSetGraphemeZeroWidthAppendsToBase() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    QCOMPARE(buffer.setGrapheme(0, 0, "a", 1), 1);
    QCOMPARE(buffer.setGrapheme(1, 0, "\xCC\x81", 0), 0);
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("a\xCC\x81"));
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray(" "));

    // After a wide cluster the mark lands on the base cell, not the continuation.
    QCOMPARE(buffer.setGrapheme(1, 0, "\xE4\xB8\xAD", 2), 2);
    QCOMPARE(buffer.setGrapheme(3, 0, "\xCC\x81", 0), 0);
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray("\xE4\xB8\xAD\xCC\x81"));
    QVERIFY(buffer.cellAt(2, 0).character().isEmpty());
}

void TestTextGridBuffer::testSetGraphemeClipsAtRightEdge() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    QCOMPARE(buffer.setGrapheme(3, 0, "\xE4\xB8\xAD", 2), -1);
    QCOMPARE(buffer.cellAt(3, 0).character().toByteArray(), QByteArray(" "));
    QCOMPARE(buffer.setGrapheme(3, 0, "x", 1), 1);
    QCOMPARE(buffer.setGrapheme(4, 0, "y", 1), -1);
}

void TestTextGridBuffer::testSetGraphemeTransparentBgPreservesUnderlying() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 1));
    buffer.fillRect(0, 0, 4, 1, " ", 0xFFFFFFFF, 0xFF112233);
    QCOMPARE(buffer.setGrapheme(1, 0, "\xE4\xB8\xAD", 2, 0xFFABCDEF, 0x00000000), 2);
    QCOMPARE(buffer.cellAt(1, 0).bgColor, 0xFF112233u);
    QCOMPARE(buffer.cellAt(2, 0).bgColor, 0xFF112233u);
    QCOMPARE(buffer.cellAt(1, 0).fgColor, 0xFFABCDEFu);
}

void TestTextGridBuffer::testSetGraphemeOutsideBufferAdvances() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(4, 2));
    QCOMPARE(buffer.setGrapheme(-1, 0, "x", 1), 1);
    QCOMPARE(buffer.setGrapheme(0, -1, "x", 1), 1);
    QCOMPARE(buffer.setGrapheme(0, 2, "x", 1), 1);
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 2; ++y)
            QCOMPARE(buffer.cellAt(x, y).character().toByteArray(), QByteArray(" "));
}

void TestTextGridBuffer::testDiffUsesEraseToEndOfLine() {
    // Clearing a row emits erase-to-end-of-line instead of a run of blanks,
    // with the background reset so the erased cells take the default colour.
    TextGridBuffer before, after;
    QVERIFY(before.resize(80, 2));
    QVERIFY(after.resize(80, 2));
    before.fillRect(0, 0, 80, 1, "X", 0xFFFFFFFF, 0xFF0000FF);
    before.fillRect(10, 1, 20, 1, "Y");
    after.writeText(0, 1, QStringLiteral("abc"));

    const std::string diff = before.diff(after);
    QVERIFY(diff.find("\033[K") != std::string::npos);
    QVERIFY(diff.find(std::string(20, ' ')) == std::string::npos);
    QVERIFY(diff.size() < 120);
    // Row 0 was blue-backed: the erase must not inherit that background.
    QVERIFY(diff.find("\033[0m") != std::string::npos);
    QVERIFY(diff.find("abc") != std::string::npos);
    QCOMPARE(occurrenceCount(diff, "\033[K"), 2); // one per row

    AnsiEncodeOptions noErase;
    noErase.eraseToEndOfLine = false;
    std::string plain;
    before.diff(after, plain, noErase);
    QVERIFY(plain.find("\033[K") == std::string::npos);
    QVERIFY(plain.find(std::string(20, ' ')) != std::string::npos);
}

void TestTextGridBuffer::testDiffEraseRespectsMinimum() {
    TextGridBuffer before, after;
    QVERIFY(before.resize(3, 1));
    QVERIFY(after.resize(3, 1));
    before.fillRect(0, 0, 3, 1, "X");
    const std::string diff = before.diff(after);
    QVERIFY(diff.find("\033[K") == std::string::npos);
    QVERIFY(diff.find("   ") != std::string::npos);
}

void TestTextGridBuffer::testDiffEraseNotUsedWhenTailStyled() {
    TextGridBuffer before, after;
    QVERIFY(before.resize(10, 1));
    QVERIFY(after.resize(10, 1));
    before.fillRect(0, 0, 10, 1, "X");
    after.fillRect(0, 0, 10, 1, " ", 0xFFFFFFFF, 0xFF102030); // blank but coloured
    const std::string diff = before.diff(after);
    QVERIFY(diff.find("\033[K") == std::string::npos);
    QVERIFY(diff.find(std::string(10, ' ')) != std::string::npos);
    QVERIFY(diff.find("48;2;16;32;48") != std::string::npos);
}

void TestTextGridBuffer::testDiffAppendsIntoCallerString() {
    TextGridBuffer before, after;
    QVERIFY(before.resize(4, 1));
    QVERIFY(after.resize(4, 1));
    after.writeText(0, 0, QStringLiteral("hi"));
    std::string out = "prefix";
    before.diff(after, out);
    QVERIFY(QByteArray::fromStdString(out).startsWith("prefix"));
    QCOMPARE(out.substr(6), before.diff(after));
}

void TestTextGridBuffer::testDiffLargeCoordinates() {
    TextGridBuffer before, after;
    QVERIFY(before.resize(120, 100));
    QVERIFY(after.resize(120, 100));
    after.writeText(119, 99, QStringLiteral("Z"));
    const std::string diff = before.diff(after);
    QVERIFY(diff.find("\033[100;120H") != std::string::npos);
    QVERIFY(QByteArray::fromStdString(diff).endsWith("Z"));
}

void TestTextGridBuffer::testRowAnsiTrimsDefaultBlanks() {
    // Trailing default blanks are dropped; a coloured or attributed blank is
    // content and keeps everything before it.
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(10, 3));
    buffer.writeText(0, 0, QStringLiteral("ab"));
    buffer.fillRect(5, 0, 1, 1, " ", uint32_t(0), 0xFF336699u);
    QCOMPARE(buffer.lastContentColumn(0), 5);
    QCOMPARE(buffer.lastContentColumn(1), -1);
    buffer.setGrapheme(2, 2, QByteArrayView(" "), 1, uint32_t(0), uint32_t(0),
                       TextAttribute::Underline);
    QCOMPARE(buffer.lastContentColumn(2), 2);

    std::string row;
    buffer.appendRowAnsi(row, 0, ColorDepth::TrueColor);
    QVERIFY(row.rfind("\033[0m", 0) == 0);
    QVERIFY(row.find("48;2;51;102;153") != std::string::npos);
    std::string visible;
    for (size_t i = 0; i < row.size(); ++i) {
        if (row[i] == '\033') {
            while (i < row.size() && row[i] != 'm')
                ++i;
            continue;
        }
        visible += row[i];
    }
    QCOMPARE(QString::fromStdString(visible), QStringLiteral("ab    "));

    std::string blank;
    buffer.appendRowAnsi(blank, 1, ColorDepth::TrueColor);
    QVERIFY(blank.empty());
}

void TestTextGridBuffer::testOsc8Hyperlinks() {
    Text textItem;
    textItem.setWidth(20);
    textItem.setHeight(1);
    textItem.setTextFormat(Text::RichText);
    textItem.setText(QStringLiteral("Go <a href=\"https://qmltui.org\">Docs</a> now"));

    TextGridBuffer before, after;
    QVERIFY(before.resize(20, 1));
    QVERIFY(after.resize(20, 1));
    paintItem(textItem, after, 0, 0);

    // "Go " (0..2) has linkId 0; "Docs" (3..6) has linkId 1; " now" (7..10) has linkId 0.
    QCOMPARE(after.cellAt(0, 0).linkId, uint8_t(0));
    QVERIFY(after.cellAt(3, 0).linkId != 0);
    QCOMPARE(after.linkUrl(after.cellAt(3, 0).linkId), QStringLiteral("https://qmltui.org"));
    QCOMPARE(after.cellAt(7, 0).linkId, uint8_t(0));

    const std::string diff = before.diff(after);
    QVERIFY(diff.find("\033]8;;https://qmltui.org\033\\") != std::string::npos);
    QVERIFY(diff.find("\033]8;;\033\\") != std::string::npos);

    std::string row;
    after.appendRowAnsi(row, 0, ColorDepth::TrueColor);
    QVERIFY(row.find("\033]8;;https://qmltui.org\033\\") != std::string::npos);
    QVERIFY(row.find("\033]8;;\033\\") != std::string::npos);
}

void TestTextGridBuffer::testCellSetCharacterMaxGraphemeCap() {
    // Pathological combining-mark ("Zalgo") cluster exceeding Cell::MaxGraphemeBytes (64 B).
    QString zalgo(QChar('a'));
    zalgo.reserve(201);
    for (int i = 0; i < 200; ++i) {
        zalgo.append(QChar(0x0301)); // U+0301 COMBINING ACUTE ACCENT (2 UTF-8 bytes each)
    }
    const QByteArray zalgoUtf8 = zalgo.toUtf8();
    QVERIFY(zalgoUtf8.size() > Cell::MaxGraphemeBytes);

    Cell cell;
    cell.setCharacter(zalgoUtf8);
    QVERIFY(cell.character().size() <= Cell::MaxGraphemeBytes);
    QVERIFY(cell.character().size() > Cell::InlineGlyphCapacity);
    // Clamped result must be valid UTF-8 ending on a full codepoint boundary.
    QCOMPARE(QString::fromUtf8(cell.character().toByteArray()).toUtf8(),
             cell.character().toByteArray());

    TextGridBuffer buffer;
    QVERIFY(buffer.resize(10, 1));
    QCOMPARE(buffer.setGrapheme(0, 0, QStringView(zalgo), 1, Color::DefaultTag, Color::DefaultTag,
                                TextAttribute::None),
             1);
    const QByteArrayView stored = buffer.cellAt(0, 0).character();
    QVERIFY(stored.size() <= Cell::MaxGraphemeBytes);
    QCOMPARE(QString::fromUtf8(stored.toByteArray()).toUtf8(), stored.toByteArray());
}

void TestTextGridBuffer::testGlyphTableBoundedFallback() {
    const QByteArray preInterned(
        "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7");
    Cell keepCell;
    keepCell.setCharacter(preInterned);
    QCOMPARE(keepCell.character().toByteArray(), preInterned);

    Cell probe;
    for (size_t i = 0; i < Cell::MaxInternedGlyphs + 32; ++i) {
        const QByteArray cluster =
            QByteArrayLiteral("cluster-seq-") + QByteArray::number(qulonglong(i));
        QVERIFY(cluster.size() > Cell::InlineGlyphCapacity);
        probe.setCharacter(cluster);
    }

    // Previously interned clusters remain accessible at full length even when full.
    Cell lookupExisting;
    lookupExisting.setCharacter(preInterned);
    QCOMPARE(lookupExisting.character().toByteArray(), preInterned);
    QCOMPARE(keepCell.character().toByteArray(), preInterned);

    // Unseen >11-byte clusters truncate cleanly at the last UTF-8 codepoint boundary <= 11 bytes:
    // 9 ASCII bytes ("123456789") + 4-byte emoji (bytes 9..12) straddles byte 11, so prefix is 9
    // bytes.
    const QByteArray straddling = QByteArrayLiteral("123456789\xF0\x9F\x91\xA8");
    QCOMPARE(straddling.size(), 13);
    Cell fallbackCell;
    fallbackCell.setCharacter(straddling);
    QCOMPARE(fallbackCell.character().toByteArray(), QByteArrayLiteral("123456789"));

    // An unseen >11-byte cluster whose 11th byte ends on a codepoint boundary keeps all 11 bytes.
    const QByteArray exactBoundary = QByteArrayLiteral("12345678\xE4\xB8\xAD\xE6\x96\x87");
    QCOMPARE(exactBoundary.size(), 14);
    fallbackCell.setCharacter(exactBoundary);
    QCOMPARE(fallbackCell.character().toByteArray(), QByteArrayLiteral("12345678\xE4\xB8\xAD"));
}

void TestTextGridBuffer::testDimArgb32AndDimRect() {
    // dimArgb32 attenuates opaque RGB colors to 60% and preserves sentinels and ANSI indices.
    QCOMPARE(TextGridBuffer::dimArgb32(0xff2a4068u), 0xff19263eu);
    QCOMPARE(TextGridBuffer::dimArgb32(0xffffffffu), 0xff999999u);
    QCOMPARE(TextGridBuffer::dimArgb32(0xff000000u), 0xff000000u);
    QCOMPARE(TextGridBuffer::dimArgb32(Color::DefaultTag), Color::DefaultTag);
    const uint32_t transparent = Color(Color::Transparent).argb32();
    QCOMPARE(TextGridBuffer::dimArgb32(transparent), transparent);
    const uint32_t ansi8 = Color::fromAnsiIndex(8).argb32();
    QCOMPARE(TextGridBuffer::dimArgb32(ansi8), ansi8);

    TextGridBuffer buffer;
    QVERIFY(buffer.resize(8, 3));

    // Row 0: three 2-column CJK glyphs at [0..1], [2..3], [4..5] plus ASCII at [6..7].
    buffer.writeText(0, 0, QString::fromUtf8("中中中AB"), 0xffe6edf5u, 0xff2a4068u,
                     TextAttribute::Bold | TextAttribute::Italic);
    // Row 1: ANSI background and terminal-default background.
    buffer.writeText(0, 1, QStringLiteral("ANSI"), 0xffffffffu, ansi8,
                     TextAttribute::Bold | TextAttribute::Underline);
    buffer.writeText(4, 1, QStringLiteral("DEF"), 0xffffffffu, Color::DefaultTag,
                     TextAttribute::Bold);

    // Zero/negative dimensions and out-of-bounds rectangles are no-ops.
    buffer.dimRect(0, 0, 0, 1);
    buffer.dimRect(0, 0, 2, -1);
    buffer.dimRect(10, 0, 3, 2);
    QCOMPARE(buffer.cellAt(0, 0).bgColor, 0xff2a4068u);

    // Dim [1, 5) on row 0: straddles wide glyph [0..1] on the left (continuation at x=1)
    // and [4..5] on the right (base at x=4), while fully enclosing [2..3].
    buffer.dimRect(1, 0, 4, 1);

    // Left straddled pair [0..1] stays undimmed and intact.
    QCOMPARE(buffer.cellAt(0, 0).bgColor, 0xff2a4068u);
    QCOMPARE(buffer.cellAt(1, 0).bgColor, 0xff2a4068u);
    QVERIFY((buffer.cellAt(0, 0).attributes & TextAttribute::Bold) != TextAttribute::None);
    QVERIFY((buffer.cellAt(1, 0).attributes & TextAttribute::Dim) == TextAttribute::None);
    QVERIFY(buffer.cellAt(1, 0).continuation);

    // Fully enclosed wide glyph [2..3]: both cells dimmed, Bold cleared, Italic preserved.
    for (int cx = 2; cx <= 3; ++cx) {
        const Cell& c = buffer.cellAt(cx, 0);
        QCOMPARE(c.bgColor, 0xff19263eu);
        QCOMPARE(c.fgColor, 0xffe6edf5u);
        QVERIFY((c.attributes & TextAttribute::Dim) != TextAttribute::None);
        QVERIFY((c.attributes & TextAttribute::Bold) == TextAttribute::None);
        QVERIFY((c.attributes & TextAttribute::Italic) != TextAttribute::None);
    }

    // Right straddled pair [4..5] stays undimmed and intact.
    QCOMPARE(buffer.cellAt(4, 0).bgColor, 0xff2a4068u);
    QCOMPARE(buffer.cellAt(5, 0).bgColor, 0xff2a4068u);
    QVERIFY((buffer.cellAt(4, 0).attributes & TextAttribute::Bold) != TextAttribute::None);
    QVERIFY((buffer.cellAt(4, 0).attributes & TextAttribute::Dim) == TextAttribute::None);
    QCOMPARE(buffer.cellAt(4, 0).displayWidth, uint8_t(2));

    // Row 1 with clamped negative x and oversized width preserves ANSI/default bg colors.
    buffer.dimRect(-2, 1, 20, 1);
    QCOMPARE(buffer.cellAt(0, 1).bgColor, ansi8);
    QVERIFY((buffer.cellAt(0, 1).attributes & TextAttribute::Dim) != TextAttribute::None);
    QVERIFY((buffer.cellAt(0, 1).attributes & TextAttribute::Bold) == TextAttribute::None);
    QVERIFY((buffer.cellAt(0, 1).attributes & TextAttribute::Underline) != TextAttribute::None);
    QCOMPARE(buffer.cellAt(4, 1).bgColor, Color::DefaultTag);
    QVERIFY((buffer.cellAt(4, 1).attributes & TextAttribute::Dim) != TextAttribute::None);
    QVERIFY((buffer.cellAt(4, 1).attributes & TextAttribute::Bold) == TextAttribute::None);
}

QTEST_MAIN(TestTextGridBuffer)
#include "test_text_grid_buffer.moc"
