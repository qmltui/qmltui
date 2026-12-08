#include <QObject>
#include <QProcessEnvironment>
#include <QTest>

#include <QmlTui/Core/Primitives/TerminalCapabilities.h>

using namespace qmltui;

namespace {

QProcessEnvironment environmentWith(const QList<QPair<QString, QString>>& values) {
    QProcessEnvironment environment; // empty, not the system environment
    for (const auto& pair : values)
        environment.insert(pair.first, pair.second);
    return environment;
}

} // namespace

class TestTerminalCapabilities : public QObject {
    Q_OBJECT

private slots:
    void testDefaultsToTrueColor();
    void testColorTermAndDirect();
    void testIndexedFromTerm();
    void testBasic16FromLegacyTerm();
    void testWindowsTerminalIsTrueColor();
    void testTermProgramTable();
    void testMonoFromNoColorAndDumb();
    void testOverrideWins();
    void testSyncOutput();
    void testKittyGraphicsProbeGate();
    void testDepthNames();
};

void TestTerminalCapabilities::testDefaultsToTrueColor() {
    const TerminalCapabilities capabilities =
        TerminalCapabilities::detect(environmentWith({}), true);
    QCOMPARE(capabilities.colorDepth, ColorDepth::TrueColor);
    QVERIFY(capabilities.syncOutput);
    QVERIFY(capabilities.isTty);
    QVERIFY(capabilities.termProgram.isEmpty());

    // An unknown TERM without COLORTERM keeps the previous unconditional behaviour.
    QCOMPARE(TerminalCapabilities::detect(environmentWith({{"TERM", "xterm"}})).colorDepth,
             ColorDepth::TrueColor);
}

void TestTerminalCapabilities::testColorTermAndDirect() {
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "screen-256color"}, {"COLORTERM", "truecolor"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "xterm-256color"}, {"COLORTERM", "24bit"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
    QCOMPARE(TerminalCapabilities::detect(environmentWith({{"TERM", "xterm-direct"}})).colorDepth,
             ColorDepth::TrueColor);
}

void TestTerminalCapabilities::testIndexedFromTerm() {
    QCOMPARE(TerminalCapabilities::detect(environmentWith({{"TERM", "xterm-256color"}})).colorDepth,
             ColorDepth::Indexed256);
    QCOMPARE(
        TerminalCapabilities::detect(environmentWith({{"TERM", "screen-256color"}})).colorDepth,
        ColorDepth::Indexed256);
}

void TestTerminalCapabilities::testBasic16FromLegacyTerm() {
    for (const char* term : {"linux", "vt220", "ansi", "rxvt", "xterm-color", "xterm-16color"}) {
        QCOMPARE(
            TerminalCapabilities::detect(environmentWith({{"TERM", QString::fromLatin1(term)}}))
                .colorDepth,
            ColorDepth::Basic16);
    }
    // COLORTERM=truecolor still wins when set alongside a 16-color TERM.
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "linux"}, {"COLORTERM", "truecolor"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
}

void TestTerminalCapabilities::testWindowsTerminalIsTrueColor() {
    // Windows Terminal supports true colour even when TERM says 256; otherwise
    // desaturated true colours quantise to grey.
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "xterm-256color"}, {"WT_SESSION", "abc"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "xterm-256color"}, {"WSL_DISTRO_NAME", "Ubuntu"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
    // NO_COLOR and an explicit override still win over the Windows heuristic.
    QCOMPARE(
        TerminalCapabilities::detect(environmentWith({{"WT_SESSION", "abc"}, {"NO_COLOR", "1"}}))
            .colorDepth,
        ColorDepth::Mono);
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"WT_SESSION", "abc"}, {"QMLTUI_COLOR_DEPTH", "256"}}))
                 .colorDepth,
             ColorDepth::Indexed256);
}

void TestTerminalCapabilities::testTermProgramTable() {
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "xterm-256color"}, {"TERM_PROGRAM", "Apple_Terminal"}}))
                 .colorDepth,
             ColorDepth::Indexed256);
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "xterm-256color"}, {"TERM_PROGRAM", "iTerm.app"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"TERM", "xterm-256color"}, {"TERM_PROGRAM", "WezTerm"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
    const TerminalCapabilities kitty = TerminalCapabilities::detect(
        environmentWith({{"TERM", "xterm-kitty"}, {"TERM_PROGRAM", "kitty"}}));
    QCOMPARE(kitty.colorDepth, ColorDepth::TrueColor);
    QCOMPARE(kitty.colorDepthName(), QStringLiteral("truecolor"));
    QCOMPARE(kitty.termProgram, QStringLiteral("kitty"));
    QCOMPARE(kitty.terminalProgram(), QStringLiteral("kitty"));
    QVERIFY(kitty.isTtyStream());
}

void TestTerminalCapabilities::testMonoFromNoColorAndDumb() {
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"COLORTERM", "truecolor"}, {"NO_COLOR", "1"}}))
                 .colorDepth,
             ColorDepth::Mono);
    const TerminalCapabilities dumb =
        TerminalCapabilities::detect(environmentWith({{"TERM", "dumb"}}), true);
    QCOMPARE(dumb.colorDepth, ColorDepth::Mono);
    QVERIFY(!dumb.syncOutput);

    for (const char* legacy : {"vt100", "vt102", "vt52"}) {
        const TerminalCapabilities caps = TerminalCapabilities::detect(
            environmentWith({{"TERM", QString::fromLatin1(legacy)}}), true);
        QCOMPARE(caps.colorDepth, ColorDepth::Mono);
        QVERIFY(!caps.syncOutput);
    }
}

void TestTerminalCapabilities::testOverrideWins() {
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"COLORTERM", "truecolor"}, {"QMLTUI_COLOR_DEPTH", "16"}}))
                 .colorDepth,
             ColorDepth::Basic16);
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"NO_COLOR", "1"}, {"QMLTUI_COLOR_DEPTH", "truecolor"}}))
                 .colorDepth,
             ColorDepth::TrueColor);
    QCOMPARE(
        TerminalCapabilities::detect(environmentWith({{"QMLTUI_COLOR_DEPTH", "256"}})).colorDepth,
        ColorDepth::Indexed256);
    QCOMPARE(
        TerminalCapabilities::detect(environmentWith({{"QMLTUI_COLOR_DEPTH", "mono"}})).colorDepth,
        ColorDepth::Mono);
    // Unknown values fall through to detection.
    QCOMPARE(TerminalCapabilities::detect(
                 environmentWith({{"QMLTUI_COLOR_DEPTH", "bogus"}, {"TERM", "xterm-256color"}}))
                 .colorDepth,
             ColorDepth::Indexed256);
}

void TestTerminalCapabilities::testSyncOutput() {
    QVERIFY(TerminalCapabilities::detect(environmentWith({}), true).syncOutput);
    const TerminalCapabilities piped = TerminalCapabilities::detect(environmentWith({}), false);
    QVERIFY(!piped.syncOutput);
    QVERIFY(!piped.isTty);
    QVERIFY(!TerminalCapabilities::detect(environmentWith({{"QMLTUI_SYNC_OUTPUT", "0"}}), true)
                 .syncOutput);
    QVERIFY(TerminalCapabilities::detect(environmentWith({{"QMLTUI_SYNC_OUTPUT", "1"}}), false)
                .syncOutput);
}

void TestTerminalCapabilities::testKittyGraphicsProbeGate() {
    for (const QList<QPair<QString, QString>>& env : {
             QList<QPair<QString, QString>>{{"TERM_PROGRAM", "kitty"}},
             QList<QPair<QString, QString>>{{"TERM_PROGRAM", "ghostty"}},
             QList<QPair<QString, QString>>{{"TERM", "xterm-kitty"}},
             QList<QPair<QString, QString>>{{"TERM", "xterm-ghostty"}},
             QList<QPair<QString, QString>>{{"KITTY_WINDOW_ID", "1"}},
             QList<QPair<QString, QString>>{{"GHOSTTY_RESOURCES_DIR", "/usr/share/ghostty"}},
         }) {
        QVERIFY(TerminalCapabilities::detect(environmentWith(env)).mayProbeGraphics);
    }

    // Konsole and WezTerm support basic Kitty graphics but not Unicode virtual
    // placements (U=1 / U+10EEEE), so they must not probe Kitty graphics.
    for (const QList<QPair<QString, QString>>& env : {
             QList<QPair<QString, QString>>{},
             QList<QPair<QString, QString>>{{"TERM", "xterm-256color"}},
             QList<QPair<QString, QString>>{{"KONSOLE_VERSION", "260803"}},
             QList<QPair<QString, QString>>{{"TERM_PROGRAM", "WezTerm"}},
             QList<QPair<QString, QString>>{{"WEZTERM_EXECUTABLE", "/usr/bin/wezterm"}},
         }) {
        QVERIFY(!TerminalCapabilities::detect(environmentWith(env)).mayProbeGraphics);
    }
}

void TestTerminalCapabilities::testDepthNames() {
    QCOMPARE(TerminalCapabilities::colorDepthName(ColorDepth::Mono), QStringLiteral("mono"));
    QCOMPARE(TerminalCapabilities::colorDepthName(ColorDepth::Basic16), QStringLiteral("16"));
    QCOMPARE(TerminalCapabilities::colorDepthName(ColorDepth::Indexed256), QStringLiteral("256"));
    QCOMPARE(TerminalCapabilities::colorDepthName(ColorDepth::TrueColor),
             QStringLiteral("truecolor"));
}

QTEST_MAIN(TestTerminalCapabilities)
#include "test_terminal_capabilities.moc"
