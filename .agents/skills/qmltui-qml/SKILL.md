---
name: qmltui-qml
description: Applies QmlTui retained-mode terminal QML conventions. Covers allowed imports (no QtQuick), pragmas and typing, C++ models with required-property delegates, AltScreen vs Inline renderer mode, integer cell geometry, border styles, and the keyboard quit path. Use whenever writing, reviewing, or refactoring QmlTui QML files; do not use generic Qt Quick rules.
---

# QmlTui QML Guidelines

QmlTui is a Qt 6.8+ retained-mode terminal UI framework built on `QtQml`
and a custom text-grid renderer. It does not use Qt Quick, a display server, or
pixel rasterization. These rules describe how QmlTui QML is written in this
repository. When a rule and an existing file disagree, match the file's style
for small edits and follow the rule for new files.

The authoritative type list is the module registration in the source tree, not
this document. Check `src/QmlTui/Core/Items`, `src/QmlTui/Core/Engine`, `src/QmlTui/Controls`,
and `docs/qml-types/index.md`
before using a type or property you have not seen in a nearby file (in standalone
`FetchContent` consumers, inspect `build/_deps/qmltui-src/docs/qml-types/` or the
generated `build/qml/QmlTui*/*.qmltypes` metadata). For a quick cheat-sheet of
high-divergence control properties, read [control-apis.md](./references/control-apis.md)
on demand.

## 1. Imports

Never import `QtQuick` or any `QtQuick.*` module. QmlTui registers its own
`Item`, `Rectangle`, `Text`, and layout types; a `QtQuick` import only works
because later imports shadow it, and it silently adds a Qt Quick runtime
dependency. `AGENTS.md` forbids it.

```qml
// QmlTui modules
import QmlTui                 // Terminal, Item, Rectangle, Text, views, layouts, Canvas
import QmlTui.Controls        // Button, Panel, CheckBox, Slider, Dialog, TabBar, ...
// Official add-on modules (fetched separately; see docs/addons.md):
// import QmlTui.Dock         // DockWorkspace, SplitView, Drawer (qmltui/dock)
// import QmlTui.Image        // Image, AnimatedSprite (qmltui/image)

// Qt foundational modules
import QtQml                // Timer, Component, QtObject, Connections, Binding
import QtQml.Models         // ListModel, DelegateModel
import Qt.labs.qmlmodels    // TableModel, DelegateChooser
```

`import QmlTui` automatically re-exports `QtQml` (`Timer`, `Component`, `QtObject`,
`Connections`, `Binding`), just like `import QtQuick`. Explicit `import QtQml` is
optional. Add `import QtQml.Models` when using `ListModel` or `DelegateModel`.

## 2. Pragmas and Typing

Start new files with `pragma ComponentBehavior: Bound`. It resolves ids and
properties at compile time, lets `qmlcachegen` compile more bindings to C++,
and is what makes `required property` delegates reliable. All built-in
`QmlTui.Controls` files use this pragma; if you encounter legacy third-party
files without it, do not add it as an unrelated drive-by change unless the file
is otherwise being reworked.

Prefer concrete property types. `var` forces dynamic JS values and blocks
compilation of the bindings that use it.

```qml
// Prefer
property int counter: 0
property string labelText: "Status"
property PodModel activePod          // QObject-derived type: no pointer syntax

// Acceptable when no better type exists
property var thresholds: []          // small JS array configured from QML
property var tableModel: null        // model injected by the parent
```

Keep heavy data out of QML. Datasets, logs, parsing, filtering, and network IO
belong in a C++ `QAbstractItemModel` or `QAbstractTableModel` (do not mark C++
`QML_ELEMENT` classes `final`, as Qt's QML type registration subclasses them).
In delegates, declare `required property` for each model role so the engine
binds roles directly instead of through dynamic lookup:

```qml
ListView {
    model: podListModel
    delegate: Text {
        required property string podName
        required property int restartCount
        text: podName + " (" + restartCount + ")"
    }
}
```

(`TableView` instantiates `delegate` per `(row, column)` cell, so multi-column
table delegates also declare `required property int column` or `required property var display`;
for standard text tables, prefer `columns` descriptors plus `cellFormat`.)

Express state as declarative bindings. An imperative assignment in a handler
replaces the binding permanently, so use it only for one-shot actions.

```qml
// Avoid: destroys the binding
onClicked: statusText.text = computeStatus()

// Prefer
text: root.isActive ? "Active" : "Idle"
```

## 3. Terminal Mode and Scrollback

`Terminal.mode` defaults to `Terminal.AltScreen`, which fills the terminal
and uses the alternate screen. `Terminal.Inline` uses the normal buffer,
terminal width, and visible content height, capped at terminal rows minus one.

All visible children participate in the UI in either mode. Ordinary stacking
order applies; use layouts to arrange siblings. Hidden children do not
contribute to inline height. Do not vertically fill a content-sized inline
root: establish child height explicitly or implicitly. Root dimensions are
session-managed; put borders and fixed-size geometry on inner rectangles.

```qml
Terminal {
    mode: Terminal.Inline

    Scrollback {
        id: history
    }

    Column {
        width: parent.width
        Text { text: "Ready" }
        TextInput {
            width: parent.width
            height: 1
            focus: true
        }
    }
}
```

`Scrollback` is nonvisual and has no anchors or geometry. Its creation or
destruction never changes mode. It accepts text through `print()`, snapshots
items/data through `append()`, or renders model entries through a delegate.
Accepted output is queued during full-screen mode and committed when inline
resumes or the session stops. The shared ANSI/UTF-8 byte queue defaults to
1 MiB (`QMLTUI_SCROLLBACK_QUEUE_LIMIT`); rejection emits `outputRejected(reason)`,
and `print()` returns false.

Change `mode` for presentation; bind ordinary child `visible` and focus state
for page switching. There are no nested terminals or automatic takeover pages.
Always include the application quit path described below.

## 4. Geometry, Layout, and Borders

All geometry is in integer character cells: `width`, `height`, `x`, `y`,
`spacing`, and margins are columns and rows, never fractional pixels.

`Row` and `Column` are the primary containers and are used throughout the
repository. `RowLayout`, `ColumnLayout`, and `GridLayout` exist for the
attached `Layout.*` properties when children need fill or stretch behaviour.
Use anchors for positioning an item inside its parent; do not anchor a child
that a `Row`, `Column`, or `*Layout` is already positioning.

Keep borders compatible with Qt Quick's `Rectangle` API. The grouped `border`
property belongs exclusively to `Rectangle` and Rectangle-derived controls such
as `Panel`; its style is a `Border.Style` enum value:

```qml
Panel {
    title: Text { text: "Pod Metrics" }
    border.style: Border.Double // Border.None, Border.Single, Border.Double, Border.Rounded, Border.Ascii
    border.color: "#555555"
}
```

Non-Rectangle types, including `TableView`, `TreeView`,
`Sparkline`, and `TabBar`, do not expose `border`, `borderStyle`,
or `borderColor`. Wrap one in a `Rectangle` or `Panel` when a decorative border
is needed (a visible `Rectangle` border automatically contributes 1 cell to
`leftPadding`, `rightPadding`, `topPadding`, and `bottomPadding`, which insets
both un-anchored children and children anchored to `parent`). For a connected table frame, use
`TableView.showOuterBorder` with `showColumnGrid` and `showRowGrid`; these
independent switches default to `false`. Its `gridStyle` is `TableView.Single`,
`TableView.Double`, or `TableView.Ascii`. Column widths include padding but exclude separator
cells. `headerAlign` overrides heading alignment without changing body text.
TableView does not expose the Rectangle `border` group:

```qml
Rectangle {
    border.style: Border.Single
    border.color: "cyan"

    TableView {
        anchors.fill: parent
    }
}
```

`Panel` exposes `Item` border slots (`title`, `titleTrailing`, `footer`, and
`footerTrailing`) plus `titleAlignment` in addition to the inherited
`Rectangle.border` group. Single-line `Text` truncation uses `clip: true`
(`qmltui::Text` has no `elide` property). Use `Dialog` for simple
`title`/`message` + `OK`/`Cancel` confirmations, and compose
`Popup { modal: true }` containing a `Panel` for custom modal layouts (such as
command palettes or filterable pickers).

QmlTui C++ items expose colors as `qmltui::Color` (QML value type `color`), which
accepts CSS/SVG named colors (`"cyan"`), special sentinels (`"default"`,
`"transparent"`), ANSI palette entries (`"ansi:red"`, `QmlTui.ansi(...)`), hex
strings (`"#rrggbb"`, `"#aarrggbb"`), `QmlTui.color(...)`, or `QmlTui.rgba(...)`
without requiring `QtQuick`. Share application-wide tokens via a
`pragma Singleton` `.qml` file (`QT_QML_SINGLETON_TYPE TRUE` in CMake).

## 5. Keyboard Focus and Quit Path

Terminal users navigate only by keyboard. A root `Terminal` does not map `Q`
or `Escape` to exit; every application and example must provide a reachable
quit path. The repository idiom is a `Keys.onPressed` handler on the root that
accepts the event:

```qml
Terminal {
    id: root

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            Qt.quit();
            event.accepted = true;
        }
    }
}
```

Global shortcuts (`Shortcut`) accept either portable chord strings (`sequence: "Ctrl+Q"`,
`"Ctrl+Shift+P"`, `"F5"`) or Qt key bitmasks (`sequence: Qt.ControlModifier | Qt.Key_Q`).
Do not assume `Ctrl+C` terminates the process: QmlTui raw mode disables
terminal-generated control signals. `TextInput` and `TextArea` use `Ctrl+C`
for copying. Applications must provide an explicit quit path, normally
contextual `Escape` and `Q` or `Ctrl+Q` outside editable input. Handle `Ctrl+C`
explicitly only when the application's interaction model permits it.

Preserve contextual `Escape` behaviour. In order: close an open modal or popup,
cancel an active operation or clear a search input, and quit only when nothing
else consumed the key. When a text input has focus, do not treat `Q` as quit.

```qml
Keys.onPressed: event => {
    if (event.key !== Qt.Key_Escape)
        return;
    if (helpModal.visible)
        helpModal.visible = false;
    else if (filterInput.text.length > 0)
        filterInput.text = "";
    else
        Qt.quit();
    event.accepted = true;
}
```

## 6. Common Type Map

This summary is a map, not the contract. Verify names against the module
sources listed at the top.

Admission rule: a type enters `QmlTui.Controls` only if it needs engine
knowledge an application cannot reproduce in QML, or is universal in terminal
toolkits. Status badges, calendars, and banner text are recipes under
`examples/recipes/`, not library types; copy them into your module.

**`import QmlTui`** (C++ in `src/QmlTui/Core/Items` and `src/QmlTui/Core/Engine`)
`Terminal`, `Scrollback`, `Item`, `FocusScope`, `Popup`, `Rectangle`, `Border`, `Anchors`, `AnchorLine`,
`Text`, `TextInput`, `TextArea`, `TableView`, `TreeView`, `ListView`, `GridView`,
`ScrollView`, `Canvas`, `CanvasShape`, `CanvasRectangle`, `Circle`, `Line`,
`Point`, `Polygon`, `Row`, `Column`, `RowLayout`, `ColumnLayout`, `GridLayout`,
`StackLayout`, `Layout` (attached), `Repeater`, `Loader`, `MouseArea`, `Shortcut`,
`Keys` (attached), `KeyEvent`, `MouseEvent`, `State`, `StateGroup`, `Transition`,
`PropertyChanges`, `Gradient`, `GradientStop`, `Easing`, `Animation`,
`PropertyAnimation`, `NumberAnimation`, `ColorAnimation`, `QmlTui` (singleton),
`Clipboard` (singleton), `terminalCapabilities` (value type), `color` (value type),
`span` (value type), `highlightRange` (value type).

`Behavior` is available only with `QMLTUI_ENABLE_PRIVATE_QT=ON`.

**`import QmlTui.Controls`** (QML and C++ in `src/QmlTui/Controls`)
`AbstractButton`, `Button`, `ButtonGroup`, `CheckBox`, `RadioButton`,
`ComboBox`, `SpinBox`, `Slider`, `ProgressBar`, `BusyIndicator`, `TabBar`,
`StackView`, `Panel`, `Dialog`, `Sparkline`. `ToolTip` is attached-only. There is
no framework palette singleton: colors are configured per item and shared across
an application via QML bindings and reusable components.

Official add-ons (`QmlTui.Dock`, `QmlTui.Markdown`, `QmlTui.Charts`,
`QmlTui.PtyView`, `QmlTui.Image`, `QmlTui.TVision`) live in separate
repositories; see `docs/addons.md`.

## 7. Checklist

Before finishing a QmlTui QML file:

1. No `import QtQuick` or `QtQuick.*` anywhere.
2. `import QtQml.Models` present if the file uses `ListModel` or
   `DelegateModel` (`import QmlTui` already re-exports `QtQml`).
3. New files start with `pragma ComponentBehavior: Bound`.
4. Properties use concrete types where one exists.
5. Model delegates declare `required property` for the roles they read.
6. Inline roots set `mode: Terminal.Inline`; visible children have a finite
   content height. `Scrollback` has no geometry.
7. Grouped `border` belongs to `Rectangle` and its derived controls. TableView
   uses `showOuterBorder`, `showColumnGrid`, `showRowGrid`, and `gridStyle` for
   connected table lines; wrap other borderless types when needed.
8. A reachable keyboard quit path exists and does not fire while a text input
   has focus.
9. File is formatted deterministically with `qmlformat` using `.qmlformat.ini` (`IndentWidth=4`, `UseTabs=false`, `SemicolonRule=always`): run `./scripts/format.py <file>` in the QmlTui repo, or `qmlformat -i <file>` in consumer projects (on Linux distributions where Qt 6 tools are not on `PATH`, look in `/usr/lib/qt6/bin/qmlformat` or `<Qt6>/bin/qmlformat`).
10. Property declaration order adheres to Qt conventions: `id` -> properties -> signals -> functions -> geometry -> visual/text -> handlers -> children -> states.
11. Signal handlers with arguments use arrow function syntax: `event => { ... }`.
12. Visible behaviour is verified against the committed terminal frame using the
   `qmltui-dev-loop` skill, not only against a QML property.

After changing either repository skill, run
`python3 .agents/skills/qmltui-qml/check-skills.py --build-dir build` to catch stale
links, example targets, type-map entries, and whitespace errors.
