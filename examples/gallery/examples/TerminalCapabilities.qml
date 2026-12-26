pragma ComponentBehavior: Bound
import QtQml
import QmlTui

// TerminalCapabilities: Read-only object on Terminal reporting detected host
// features (color depth, synchronized output, Kitty keyboard/graphics, Sixel)
// and queried terminal colors (default foreground/background and ANSI palette).
Column {
    id: capDemo

    readonly property Terminal term: hostTerminal()
    readonly property color fgColor: (term && term.capabilities.defaultForegroundColor.valid) ? term.capabilities.defaultForegroundColor : QmlTui.defaultColor
    readonly property color accentCyan: {
        if (term) {
            if (term.capabilities.ansiColor(14).valid)
                return term.capabilities.ansiColor(14);
            if (term.capabilities.ansiColor(6).valid)
                return term.capabilities.ansiColor(6);
        }
        return QmlTui.ansi(14);
    }
    readonly property color accentGreen: {
        if (term) {
            if (term.capabilities.ansiColor(10).valid)
                return term.capabilities.ansiColor(10);
            if (term.capabilities.ansiColor(2).valid)
                return term.capabilities.ansiColor(2);
        }
        return QmlTui.ansi(10);
    }

    function hostTerminal(): Terminal {
        let p = parent;
        while (p && !(p instanceof Terminal))
            p = p.parent;
        return p as Terminal;
    }

    function formatQueriedColor(c) {
        return (c && c.valid) ? c.toString() : "unreported";
    }

    function colorSwatchSpans(label, queriedColor) {
        return [
            {
                text: label,
                color: capDemo.fgColor
            },
            {
                text: "██",
                color: (queriedColor && queriedColor.valid) ? queriedColor : QmlTui.defaultColor
            },
            {
                text: " " + capDemo.formatQueriedColor(queriedColor),
                color: capDemo.fgColor
            }
        ];
    }

    function paletteSpans(cObj) {
        let reported = 0;
        if (cObj) {
            for (let i = 0; i < 16; ++i) {
                if (cObj.ansiColor(i).valid)
                    reported += 1;
            }
        }
        let list = [
            {
                text: "ANSI Palette (" + reported + "/16 reported):\n",
                color: capDemo.fgColor
            }
        ];
        for (let i = 0; i < 16; ++i) {
            const ansiColor = QmlTui.ansi(i);
            const queried = cObj ? cObj.ansiColor(i) : null;
            const name = ansiColor.toString().replace(/^ansi:/, "");
            list.push({
                text: "██ ",
                color: (queried && queried.valid) ? queried : ansiColor
            });
            list.push({
                text: name.padEnd(13, " ") + ((i % 4 === 3 && i < 15) ? "\n" : " "),
                color: capDemo.fgColor
            });
        }
        return list;
    }

    anchors.centerIn: parent
    spacing: 1
    focusPolicy: Qt.StrongFocus
    focus: true

    Component.onCompleted: {
        if (capDemo.term)
            capDemo.term.queryColors();
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_R && capDemo.term) {
            capDemo.term.queryColors();
            event.accepted = true;
        }
    }

    Text {
        text: "Host Terminal Feature Detection & Diagnostics"
        color: capDemo.accentCyan
        bold: true
    }

    Column {
        spacing: 0

        Text {
            text: "Terminal Program:    " + ((capDemo.term && capDemo.term.capabilities.termProgram) ? capDemo.term.capabilities.termProgram : "unknown")
            color: capDemo.fgColor
        }

        Text {
            text: "Color Resolution:    " + (capDemo.term ? capDemo.term.capabilities.colorDepth : "unknown")
            color: capDemo.accentGreen
        }

        Text {
            text: "Synchronized Output: " + (capDemo.term && capDemo.term.capabilities.syncOutput ? "Supported" : "Unsupported")
            color: capDemo.fgColor
        }

        Text {
            text: "Kitty Keyboard:      " + (capDemo.term && capDemo.term.capabilities.kittyKeyboard ? "Supported" : "Unsupported")
            color: capDemo.fgColor
        }

        Text {
            text: "Kitty Graphics:      " + (capDemo.term && capDemo.term.capabilities.kittyGraphics ? "Supported" : "Unsupported")
            color: capDemo.fgColor
        }

        Text {
            text: "Sixel Graphics:      " + (capDemo.term && capDemo.term.capabilities.sixelGraphics ? "Supported" : "Unsupported")
            color: capDemo.fgColor
        }

        Text {
            spans: capDemo.colorSwatchSpans("Default Foreground:  ", capDemo.term ? capDemo.term.capabilities.defaultForegroundColor : null)
        }

        Text {
            spans: capDemo.colorSwatchSpans("Default Background:  ", capDemo.term ? capDemo.term.capabilities.defaultBackgroundColor : null)
        }

        Text {
            spans: capDemo.paletteSpans(capDemo.term ? capDemo.term.capabilities : null)
        }
    }

    Text {
        text: "Press R to re-query terminal colors."
        color: capDemo.fgColor
        dim: true
    }
}
