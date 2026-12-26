#pragma once

#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QSize>
#include <QtQml/qqmlregistration.h>
#include <QmlTui/Core/Primitives/Color.h>
#include <QmlTui/Core/Primitives/QmlTuiExport.h>
#include <array>
#include <cstdint>

namespace qmltui {

// Colour resolution used when encoding cells for the terminal.
enum class ColorDepth : uint8_t {
    Mono,       // no colour sequences at all
    Basic16,    // SGR 30-37 / 90-97
    Indexed256, // SGR 38;5;n
    TrueColor   // SGR 38;2;r;g;b
};

// Environment-derived defaults, refined by output-session query replies.
// Override with QMLTUI_COLOR_DEPTH (mono|16|256|truecolor), QMLTUI_SYNC_OUTPUT,
// QMLTUI_KITTY_KEYBOARD, and QMLTUI_KITTY_GRAPHICS (0|1).
struct QMLTUI_CORE_EXPORT TerminalCapabilities {
    Q_GADGET
    QML_VALUE_TYPE(terminalCapabilities)
    Q_PROPERTY(bool kittyKeyboard READ supportsKittyKeyboard)
    Q_PROPERTY(bool kittyGraphics READ supportsKittyGraphics)
    Q_PROPERTY(bool sixelGraphics READ supportsSixelGraphics)
    Q_PROPERTY(QSize cellPixelSize READ pixelSize)
    Q_PROPERTY(bool syncOutput READ supportsSyncOutput)
    Q_PROPERTY(QString colorDepth READ colorDepthName)
    Q_PROPERTY(QString termProgram READ terminalProgram)
    Q_PROPERTY(bool isTty READ isTtyStream)
    Q_PROPERTY(qmltui::Color defaultForegroundColor READ foregroundColor)
    Q_PROPERTY(qmltui::Color defaultBackgroundColor READ backgroundColor)
    Q_PROPERTY(QList<qmltui::Color> ansiPalette READ ansiPaletteList)
public:
    bool kittyKeyboard = false;
    bool kittyGraphics = false;
    bool sixelGraphics = false;
    QSize cellPixelSize;
    Color defaultForegroundColor = Color::Invalid;
    Color defaultBackgroundColor = Color::Invalid;
    std::array<Color, 16> ansiPalette = {
        Color::Invalid, Color::Invalid, Color::Invalid, Color::Invalid,
        Color::Invalid, Color::Invalid, Color::Invalid, Color::Invalid,
        Color::Invalid, Color::Invalid, Color::Invalid, Color::Invalid,
        Color::Invalid, Color::Invalid, Color::Invalid, Color::Invalid,
    };
    // The terminal is known to parse APC strings without echoing probe bytes
    // and to implement Kitty Unicode virtual placements (U=1 / U+10EEEE). Set
    // from TERM, TERM_PROGRAM, and terminal environment variables; not a
    // capability of its own and not exposed to QML.
    bool mayProbeGraphics = false;
    ColorDepth colorDepth = ColorDepth::TrueColor;
    bool syncOutput = true; // DEC private mode 2026 frame bracketing
    bool isTty = true;
    QString termProgram;

    bool supportsKittyKeyboard() const { return kittyKeyboard; }
    bool supportsKittyGraphics() const { return kittyGraphics; }
    bool supportsSixelGraphics() const { return sixelGraphics; }
    QSize pixelSize() const { return cellPixelSize; }
    bool supportsSyncOutput() const { return syncOutput; }
    QString colorDepthName() const { return TerminalCapabilities::colorDepthName(colorDepth); }
    QString terminalProgram() const { return termProgram; }
    bool isTtyStream() const { return isTty; }
    Color foregroundColor() const { return defaultForegroundColor; }
    Color backgroundColor() const { return defaultBackgroundColor; }
    QList<Color> ansiPaletteList() const {
        return QList<Color>(ansiPalette.begin(), ansiPalette.end());
    }
    Q_INVOKABLE qmltui::Color ansiColor(int index) const {
        return (index >= 0 && index < 16) ? ansiPalette[static_cast<size_t>(index)]
                                          : Color(Color::Invalid);
    }
    bool operator==(const TerminalCapabilities& other) const noexcept {
        return kittyKeyboard == other.kittyKeyboard && kittyGraphics == other.kittyGraphics &&
               sixelGraphics == other.sixelGraphics && cellPixelSize == other.cellPixelSize &&
               defaultForegroundColor == other.defaultForegroundColor &&
               defaultBackgroundColor == other.defaultBackgroundColor &&
               ansiPalette == other.ansiPalette && mayProbeGraphics == other.mayProbeGraphics &&
               colorDepth == other.colorDepth && syncOutput == other.syncOutput &&
               isTty == other.isTty && termProgram == other.termProgram;
    }
    bool operator!=(const TerminalCapabilities& other) const noexcept { return !(*this == other); }

    static TerminalCapabilities
    detect(const QProcessEnvironment& environment = QProcessEnvironment::systemEnvironment(),
           bool stdoutIsTty = true);

    // The one place QMLTUI_COLOR_DEPTH, QMLTUI_SYNC_OUTPUT, QMLTUI_KITTY_KEYBOARD and
    // QMLTUI_KITTY_GRAPHICS are honoured. detect() applies it to the environment
    // defaults; the engine applies it again after terminal replies so an
    // override wins over what the terminal claims. 0, false and off disable.
    static void applyEnvironmentOverrides(
        TerminalCapabilities& capabilities,
        const QProcessEnvironment& environment = QProcessEnvironment::systemEnvironment());

    static QString colorDepthName(ColorDepth depth);
};

} // namespace qmltui
