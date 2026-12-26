// Text caches its parsed, segmented layout between frames. These tests pin
// that the cache is invalidated by every property that affects it and that
// cached paints are identical to a freshly configured item.
#include <QCoreApplication>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTest>
#include <functional>
#include <memory>
#include <QmlTui/Core/Primitives/Color.h>

#include <QSignalSpy>
#include <QmlTui/Core/Engine/MouseEvent.h>

#include <QmlTui/Core/Items/Text.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include "../TestPaint.h"

using namespace qmltui;
using qmltui::testing::paintItem;

namespace {

TextGridBuffer paintToBuffer(Text& text, int width = 40, int height = 3) {
    TextGridBuffer buffer;
    buffer.resize(width, height);
    paintItem(text, buffer, 0, 0);
    return buffer;
}

bool buffersEqual(const TextGridBuffer& a, const TextGridBuffer& b) {
    if (a.width() != b.width() || a.height() != b.height()) return false;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (!(a.cellAt(x, y) == b.cellAt(x, y))) return false;
    return true;
}

QString rowText(const TextGridBuffer& buffer, int y) {
    QString text;
    for (int x = 0; x < buffer.width(); ++x)
        if (!buffer.cellAt(x, y).continuation)
            text += QString::fromUtf8(buffer.cellAt(x, y).character());
    return text;
}

} // namespace

class TestTextLayout : public QObject {
    Q_OBJECT

private slots:
    void testRepaintMatchesFreshItem();
    void testStyleChangeInvalidatesCache();
    void testTextChangeUpdatesImplicitSize();
    void testAnsiAndHtmlMarkup();
    void testEscapeAdvanceQuirk();
    void testAlignmentAndClippingUseCachedWidth();
    void testGradientPerColumn();
    void testWordWrap();
    void testLinkActivated();
    void testGraphemeAcrossMarkupBoundaries();
    void testBaseStyleAndSgrReset();
    void testDeferredWrapConnections();
    void testPartialClipAndTrailingZeroWidth();
    void testTransparentBackgroundPreservesUnderlying();
};

void TestTextLayout::testRepaintMatchesFreshItem() {
    const QString markup =
        QStringLiteral("Mixed <b>bold</b> \033[32mgreen\033[0m ") + QString::fromUtf8("中é👍🏽");
    using Step = std::function<void(Text&)>;
    const QList<Step> steps = {
        [&](Text& t) { t.setText(markup); },
        [](Text& t) { t.setBold(true); },
        [](Text& t) { t.setItalic(true); },
        [](Text& t) { t.setUnderline(true); },
        [](Text& t) { t.setReversed(true); },
        [](Text& t) { t.setColor(Color("#123456")); },
        [](Text& t) { t.setTextFormat(Text::RichText); },
        [](Text& t) { t.setTextFormat(Text::AnsiText); },
        [](Text& t) { t.setTextFormat(Text::PlainText); },
        [](Text& t) { t.setHorizontalAlignment(Qt::AlignRight); },
        [](Text& t) { t.setWidth(30); },
        [](Text& t) { t.setText(QStringLiteral("changed\nsecond line")); },
        [](Text& t) { t.setBold(false); },
    };

    Text cached;
    for (int applied = 0; applied < steps.size(); ++applied) {
        steps[applied](cached);
        const TextGridBuffer cachedFrame = paintToBuffer(cached);

        Text fresh;
        for (int i = 0; i <= applied; ++i)
            steps[i](fresh);
        const TextGridBuffer freshFrame = paintToBuffer(fresh);
        QVERIFY2(buffersEqual(cachedFrame, freshFrame),
                 qPrintable(QStringLiteral("step %1: '%2' vs '%3'")
                                .arg(applied)
                                .arg(rowText(cachedFrame, 0), rowText(freshFrame, 0))));
        QCOMPARE(cached.implicitWidth(), fresh.implicitWidth());
        QCOMPARE(cached.implicitHeight(), fresh.implicitHeight());
    }
}

void TestTextLayout::testStyleChangeInvalidatesCache() {
    Text text;
    text.setText(QStringLiteral("x"));
    TextGridBuffer first = paintToBuffer(text, 2, 1);
    QCOMPARE(first.cellAt(0, 0).attributes, TextAttribute::None);

    text.setBold(true);
    TextGridBuffer bold = paintToBuffer(text, 2, 1);
    QCOMPARE(bold.cellAt(0, 0).attributes, TextAttribute::Bold);

    text.setColor(Color("#ff0000"));
    TextGridBuffer red = paintToBuffer(text, 2, 1);
    QCOMPARE(red.cellAt(0, 0).fgColor, 0xFFFF0000u);
    QCOMPARE(red.cellAt(0, 0).attributes, TextAttribute::Bold);

    // Repainting without changes yields the same cells.
    TextGridBuffer again = paintToBuffer(text, 2, 1);
    QVERIFY(buffersEqual(red, again));
}

void TestTextLayout::testTextChangeUpdatesImplicitSize() {
    Text text;
    text.setText(QStringLiteral("ab\n") + QString::fromUtf8("中文字") +
                 QStringLiteral("\n<b>x</b>"));
    QCOMPARE(text.implicitHeight(), 3);
    QCOMPARE(text.implicitWidth(), 6); // 3 wide characters
    text.setTextFormat(Text::PlainText);
    QCOMPARE(text.implicitWidth(), 8); // "<b>x</b>" is now literal
    text.setText(QString());
    QCOMPARE(text.implicitHeight(), 1);
    QCOMPARE(text.implicitWidth(), 0);
}

void TestTextLayout::testAnsiAndHtmlMarkup() {
    Text text;
    text.setColor(Color("#00ff00"));
    text.setText(
        QStringLiteral("\033[1;31mRe\033[0md <font color='blue'>b</font>\033[48;2;1;2;3mZ"));
    TextGridBuffer frame = paintToBuffer(text, 12, 1);
    QCOMPARE(rowText(frame, 0).trimmed(), QStringLiteral("Red bZ"));
    QCOMPARE(frame.cellAt(0, 0).fgColor, Color::fromAnsiIndex(1).argb32()); // SGR 31 is palette red
    QCOMPARE(frame.cellAt(0, 0).attributes, TextAttribute::Bold);
    QCOMPARE(frame.cellAt(2, 0).fgColor, 0xFF00FF00u); // SGR 0 restores the item colour
    QCOMPARE(frame.cellAt(2, 0).attributes, TextAttribute::None);
    QCOMPARE(frame.cellAt(4, 0).fgColor, Color("blue").argb32()); // <font color> by name
    QCOMPARE(frame.cellAt(5, 0).bgColor, 0xFF010203u);            // 48;2;r;g;b
}

void TestTextLayout::testEscapeAdvanceQuirk() {
    // A raw control character has zero advance, so the following cluster
    // overwrites its visible replacement; width and cells match 0.3.
    Text text;
    text.setTextFormat(Text::PlainText);
    text.setText(QStringLiteral("a\x1b"
                                "b"));
    QCOMPARE(text.implicitWidth(), 2);
    TextGridBuffer frame = paintToBuffer(text, 4, 1);
    QCOMPARE(rowText(frame, 0), QStringLiteral("ab  "));
}

void TestTextLayout::testAlignmentAndClippingUseCachedWidth() {
    Text text;
    text.setText(QStringLiteral("abc"));
    text.setWidth(7);
    text.setHorizontalAlignment(Qt::AlignRight);
    TextGridBuffer right = paintToBuffer(text, 7, 1);
    QCOMPARE(rowText(right, 0), QStringLiteral("    abc"));

    text.setHorizontalAlignment(Qt::AlignHCenter);
    TextGridBuffer centre = paintToBuffer(text, 7, 1);
    QCOMPARE(rowText(centre, 0), QStringLiteral("  abc  "));

    text.setWidth(2);
    text.setHorizontalAlignment(Qt::AlignLeft);
    TextGridBuffer clipped = paintToBuffer(text, 7, 1);
    QCOMPARE(rowText(clipped, 0), QStringLiteral("ab     "));
}

void TestTextLayout::testGradientPerColumn() {
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QmlTui
        Text {
            text: "ABCD"
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#ff0000" }
                GradientStop { position: 1.0; color: "#0000ff" }
            }
        }
    )",
                      QUrl());
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* text = qobject_cast<Text*>(object.get());
    QVERIFY(text);

    TextGridBuffer first = paintToBuffer(*text, 6, 1);
    QCOMPARE(first.cellAt(0, 0).fgColor, 0xFFFF0000u);
    QVERIFY(first.cellAt(1, 0).fgColor != first.cellAt(0, 0).fgColor);
    QVERIFY(first.cellAt(2, 0).fgColor != first.cellAt(1, 0).fgColor);
    QVERIFY(((first.cellAt(1, 0).fgColor >> 16) & 0xFF) >
            ((first.cellAt(2, 0).fgColor >> 16) & 0xFF));
    QVERIFY((first.cellAt(1, 0).fgColor & 0xFF) < (first.cellAt(2, 0).fgColor & 0xFF));
    QCOMPARE(first.cellAt(3, 0).fgColor, 0xFF0000FFu);

    TextGridBuffer second = paintToBuffer(*text, 6, 1);
    QVERIFY(buffersEqual(first, second));
}

void TestTextLayout::testWordWrap() {
    Text text;
    text.setWrapMode(Text::WordWrap);
    text.setWidth(10);
    text.setText(QStringLiteral("Hello world this is wrapped"));

    TextGridBuffer buffer = paintToBuffer(text, 10, 5);
    QCOMPARE(rowText(buffer, 0).trimmed(), QStringLiteral("Hello"));
    QCOMPARE(rowText(buffer, 1).trimmed(), QStringLiteral("world this"));
    QCOMPARE(rowText(buffer, 2).trimmed(), QStringLiteral("is wrapped"));
    QCOMPARE(text.implicitWidth(), 27);
    QCOMPARE(text.implicitHeight(), 3);

    text.setWidth(15);
    QCOMPARE(text.implicitWidth(), 27);
    QCOMPARE(text.implicitHeight(), 2);

    text.setWidth(10);

    // Test WrapAnywhere
    text.setWrapMode(Text::WrapAnywhere);
    text.setText(QStringLiteral("ABCDEFGHIJ12345"));
    TextGridBuffer anyBuffer = paintToBuffer(text, 10, 3);
    QCOMPARE(rowText(anyBuffer, 0).trimmed(), QStringLiteral("ABCDEFGHIJ"));
    QCOMPARE(rowText(anyBuffer, 1).trimmed(), QStringLiteral("12345"));
    QCOMPARE(text.implicitHeight(), 2);
}

void TestTextLayout::testLinkActivated() {
    // HTML link
    {
        Text text;
        text.setWidth(30);
        text.setHeight(3);
        text.setTextFormat(Text::RichText);
        text.setText(QStringLiteral("Click <a href=\"https://example.com\">here</a> for info"));

        QSignalSpy spy(&text, &Text::linkActivated);
        MouseEvent event(MouseEvent::Type::Press, 7, 0, Qt::LeftButton, Qt::NoModifier);
        text.mousePressEvent(&event);

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("https://example.com"));
        QVERIFY(event.isAccepted());
    }

    // Inline Markdown tokens (**bold**, `code`, [label](url)) remain literal in AutoText & RichText
    {
        for (Text::TextFormat fmt : {Text::AutoText, Text::RichText}) {
            Text text;
            text.setWidth(45);
            text.setHeight(2);
            text.setTextFormat(fmt);
            const QString literal = QStringLiteral("**bold** `code` [here](https://qmltui.org)");
            text.setText(literal);

            TextGridBuffer frame = paintToBuffer(text, 45, 2);
            QCOMPARE(rowText(frame, 0).trimmed(), literal);
            QCOMPARE(frame.cellAt(0, 0).attributes, TextAttribute::None);
            QCOMPARE(frame.cellAt(2, 0).attributes, TextAttribute::None);
            QCOMPARE(frame.linkCount(), 0);

            QSignalSpy spy(&text, &Text::linkActivated);
            MouseEvent event(MouseEvent::Type::Press, 18, 0, Qt::LeftButton, Qt::NoModifier);
            text.mousePressEvent(&event);
            QCOMPARE(spy.count(), 0);
            QVERIFY(!event.isAccepted());
        }
    }

    // Strikethrough via property, HTML <s>/<del>, and ANSI SGR 9/29
    {
        Text text;
        text.setWidth(20);
        text.setHeight(1);
        text.setText(QStringLiteral("<s>A</s><del>B</del>\033[9mC\033[29mD"));
        TextGridBuffer frame = paintToBuffer(text, 20, 1);
        QCOMPARE(rowText(frame, 0).trimmed(), QStringLiteral("ABCD"));
        QCOMPARE(frame.cellAt(0, 0).attributes, TextAttribute::Strikethrough);
        QCOMPARE(frame.cellAt(1, 0).attributes, TextAttribute::Strikethrough);
        QCOMPARE(frame.cellAt(2, 0).attributes, TextAttribute::Strikethrough);
        QCOMPARE(frame.cellAt(3, 0).attributes, TextAttribute::None);

        text.setStrikethrough(true);
        frame = paintToBuffer(text, 20, 1);
        QCOMPARE(frame.cellAt(2, 0).attributes, TextAttribute::Strikethrough);
        QCOMPARE(frame.cellAt(3, 0).attributes, TextAttribute::None); // SGR 29 clears inherited
    }
}

void TestTextLayout::testGraphemeAcrossMarkupBoundaries() {
    Text text;
    text.setText(QString::fromUtf8("<b>e</b>\xcc\x81\033[34m👍\033[0m🏽"));
    QCOMPARE(text.implicitWidth(), 3);
    const TextGridBuffer buffer = paintToBuffer(text, 6, 1);
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("e\xcc\x81"));
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Bold);
    QCOMPARE(buffer.cellAt(1, 0).character(), QByteArrayView("👍🏽"));
    QCOMPARE(buffer.cellAt(1, 0).fgColor, Color::fromAnsiIndex(4).argb32());
    QVERIFY(buffer.cellAt(2, 0).continuation);
}

void TestTextLayout::testBaseStyleAndSgrReset() {
    Text text;
    text.setBold(true);
    text.setDim(true);
    text.setColor(Color("#112233"));
    text.setBackgroundColor(Color("#445566"));
    text.setText(QStringLiteral("A\033[22;31;42mB\033[39;49mC\033[0mD"));

    TextGridBuffer buffer = paintToBuffer(text, 6, 1);
    QCOMPARE(buffer.cellAt(0, 0).attributes, TextAttribute::Bold | TextAttribute::Dim);
    QCOMPARE(buffer.cellAt(0, 0).fgColor, 0xFF112233u);
    QCOMPARE(buffer.cellAt(0, 0).bgColor, 0xFF445566u);

    // SGR 22 clears both Bold and Dim even when inherited from Text
    QCOMPARE(buffer.cellAt(1, 0).attributes, TextAttribute::None);
    QCOMPARE(buffer.cellAt(1, 0).fgColor, Color::fromAnsiIndex(1).argb32());
    QCOMPARE(buffer.cellAt(1, 0).bgColor, Color::fromAnsiIndex(2).argb32());

    // SGR 39/49 restore Text's base fg/bg while keeping SGR 22 attribute override
    QCOMPARE(buffer.cellAt(2, 0).attributes, TextAttribute::None);
    QCOMPARE(buffer.cellAt(2, 0).fgColor, 0xFF112233u);
    QCOMPARE(buffer.cellAt(2, 0).bgColor, 0xFF445566u);

    // SGR 0 restores Text's base attributes and colors
    QCOMPARE(buffer.cellAt(3, 0).attributes, TextAttribute::Bold | TextAttribute::Dim);
    QCOMPARE(buffer.cellAt(3, 0).fgColor, 0xFF112233u);
    QCOMPARE(buffer.cellAt(3, 0).bgColor, 0xFF445566u);

    // Updating base color/background/attributes updates painted cells without re-layout
    text.setColor(Color("#abcdef"));
    text.setBackgroundColor(Color("#fedcba"));
    text.setItalic(true);
    buffer = paintToBuffer(text, 6, 1);
    QCOMPARE(buffer.cellAt(1, 0).attributes, TextAttribute::Italic);
    QCOMPARE(buffer.cellAt(2, 0).fgColor, 0xFFABCDEFu);
    QCOMPARE(buffer.cellAt(2, 0).bgColor, 0xFFFEDCBAu);
    QCOMPARE(buffer.cellAt(3, 0).attributes,
             TextAttribute::Bold | TextAttribute::Dim | TextAttribute::Italic);
}

void TestTextLayout::testDeferredWrapConnections() {
    // Width and padding configured before enabling wrapMode must take effect once
    // wrapping turns on, and subsequent resizes must keep reflowing.
    Text text;
    text.setWidth(12);
    text.setLeftPadding(1);
    text.setRightPadding(1);
    text.setText(QStringLiteral("Hello world this is wrapped"));
    QCOMPARE(text.implicitWidth(), 27);
    QCOMPARE(text.implicitHeight(), 1);

    text.setWrapMode(Text::WordWrap);
    QCOMPARE(text.implicitHeight(), 3);
    TextGridBuffer wrapped = paintToBuffer(text, 12, 5);
    QCOMPARE(rowText(wrapped, 0).trimmed(), QStringLiteral("Hello"));
    QCOMPARE(rowText(wrapped, 1).trimmed(), QStringLiteral("world this"));
    QCOMPARE(rowText(wrapped, 2).trimmed(), QStringLiteral("is wrapped"));

    text.setWidth(17); // availW = 15
    QCOMPARE(text.implicitHeight(), 2);

    text.setLeftPadding(3);
    text.setRightPadding(3); // availW = 11
    QCOMPARE(text.implicitHeight(), 3);

    // Switching back to NoWrap stops width-driven rewrapping; re-enabling resumes it.
    text.setWrapMode(Text::NoWrap);
    QCOMPARE(text.implicitHeight(), 1);
    text.setWidth(10);
    text.setLeftPadding(0);
    text.setRightPadding(0);
    QCOMPARE(text.implicitHeight(), 1);

    text.setWrapMode(Text::WordWrap);
    QCOMPARE(text.implicitHeight(), 3);

    // Uniform padding changes also reflow wrapped text when side paddings are unset.
    Text padded;
    padded.setWidth(14);
    padded.setText(QStringLiteral("Hello world this is wrapped"));
    padded.setWrapMode(Text::WordWrap);
    QCOMPARE(padded.implicitHeight(), 3);
    padded.setPadding(2); // availW = 10
    QCOMPARE(padded.implicitHeight(), 3);
    padded.setWidth(20); // availW = 16
    QCOMPARE(padded.implicitHeight(), 2);
}

void TestTextLayout::testPartialClipAndTrailingZeroWidth() {
    Text text;
    text.setWidth(12);
    text.setHeight(5);
    text.setBackgroundColor(Color("#112233"));
    text.setTextFormat(Text::RichText);
    text.setText(QStringLiteral("0123456789ABCDEF\n"
                                "ab中<a href=\"https://example.com\">cd</a>efghij\n"
                                "ab  中文 trailing\n"
                                "Line three overflow\n"
                                "Line four"));

    TextGridBuffer full;
    full.resize(14, 6);
    paintItem(text, full, 0, 0);

    const ClipRect subClip{2, 1, 6, 2};
    TextGridBuffer clipped;
    clipped.resize(14, 6);
    paintItem(text, clipped, 0, 0, subClip);

    const Cell blank;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 14; ++x) {
            if (subClip.contains(x, y)) {
                QCOMPARE(clipped.cellAt(x, y), full.cellAt(x, y));
            } else {
                QCOMPARE(clipped.cellAt(x, y), blank);
            }
        }
    }
    QVERIFY(clipped.cellAt(4, 1).linkId != 0);
    QCOMPARE(clipped.linkUrl(clipped.cellAt(4, 1).linkId), QStringLiteral("https://example.com"));

    // A trailing zero-width cluster at cx == rightLimit still attaches to rightLimit - 1
    // when clipRect extends past rightLimit.
    Text trailing;
    trailing.setWidth(4);
    trailing.setHeight(1);
    trailing.setText(QStringLiteral("abcd\u200B"));
    TextGridBuffer trailingBuf = paintToBuffer(trailing, 8, 1);
    QCOMPARE(trailingBuf.cellAt(3, 0).character(), QByteArrayView("d\xe2\x80\x8b"));
    QCOMPARE(trailingBuf.cellAt(4, 0), blank);

    // Zero or negative available width writes nothing, even with background fill and zero-width
    // marks.
    Text emptyAvail;
    emptyAvail.setWidth(2);
    emptyAvail.setLeftPadding(1);
    emptyAvail.setRightPadding(1);
    emptyAvail.setHeight(1);
    emptyAvail.setBackgroundColor(Color("#112233"));
    emptyAvail.setText(QStringLiteral("abcd\u200B"));
    TextGridBuffer emptyBuf = paintToBuffer(emptyAvail, 4, 1);
    for (int x = 0; x < 4; ++x)
        QCOMPARE(emptyBuf.cellAt(x, 0), blank);
}

void TestTextLayout::testTransparentBackgroundPreservesUnderlying() {
    Text text;
    text.setWidth(10);
    text.setHeight(1);
    text.setText(QStringLiteral("Hi"));
    text.setBackgroundColor(Color::transparent());

    TextGridBuffer buffer;
    buffer.resize(10, 1);
    buffer.fillRect(0, 0, 10, 1, " ", 0u, 0xff224466u);
    paintItem(text, buffer, 0, 0);

    // Transparent backgroundColor must leave underlying cell backgrounds intact across all columns.
    QCOMPARE(buffer.cellAt(0, 0).character(), QByteArrayView("H"));
    QCOMPARE(buffer.cellAt(0, 0).bgColor, 0xff224466u);
    QCOMPARE(buffer.cellAt(5, 0).bgColor, 0xff224466u);
}

QTEST_MAIN(TestTextLayout)
#include "test_text_layout.moc"
