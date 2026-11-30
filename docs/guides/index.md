# Guides

These guides cover QmlTui's retained-mode cell architecture, UI subsystems, C++ extensibility, and testing tools.

## Core UI and Architecture

1. **[Architecture](architecture.md)**: Retained item tree, double-buffered `TextGridBuffer` cell diffing, platform backends, and QML module boundaries.
2. **[Performance & Benchmarks](performance.md)**: Headless startup and RSS footprint, frame budgets, color-depth ANSI diffing, 100k–1M-row virtualized view benchmarks, `Inline` throughput, and tuning tips.
3. **[Migrating from Qt Quick](migrating-from-qt-quick.md)**: Imports, cell geometry, border padding, `Text.AutoText`, `Keys.BeforeItem`, views, `Loader`, and styling differences.
4. **[Layouts & Cell Geometry](layouts.md)**: Integer cell coordinates, borders and insets, `anchors`, `Row`/`Column`, and `*Layout` containers.
5. **[Input & Focus](input-and-focus.md)**: Focus chains, `FocusScope`, `Keys.onPressed` propagation, `Shortcut`, contextual `Escape` quit handling, and `MouseArea`.
6. **[Styling & Colors](styling-and-colors.md)**: Terminal-default colors, ANSI 16/256/TrueColor quantization, `Gradient`, component styling, and `TextArea` highlight layers.
7. **[Models in QmlTui Views](models.md)**: Connecting `ListModel` and C++ `QAbstractItemModel` subclasses to `ListView`, `TableView`, `TreeView`, and `GridView`.
8. **[Python and PySide6](python-pyside6.md)**: Hosting `QmlTui` and `QmlTui.Controls` from Python with `QAbstractTableModel` and `QSortFilterProxyModel`.
9. **[Animation & States](animation-and-states.md)**: `NumberAnimation`, `ColorAnimation`, `PropertyAnimation`, `State`, `StateGroup`, `Transition`, and optional `Behavior`.

## Rendering Modes, C++ Extensibility, and Tooling

10. **[Inline Mode & Scrollback](inline-mode.md)**: Building streaming CLIs and REPLs with `Terminal.Inline` and `Scrollback`.
11. **[Custom C++ Items](custom-items.md)**: Subclassing `qmltui::Item` and painting into `TextGridBuffer`, registering with `QML_ELEMENT`, and C++-only scenes.
12. **[Testing & Recording with Runner](testing.md)**: Headless testing with a virtual clock, text/style snapshots, Asciinema `.cast` recording, and `qmltui-runner`.
13. **[Agentic Development Loop with Runner](agentic-development.md)**: Closed-loop agent verification with coordinate-ruled viewport sweeps, SGR style inspection, idle paint budgets, and bundled skills.
14. **[Editor and IDE Setup](editor-setup.md)**: Configuring `qmlls`, `qmllint`, `qmlformat`, and `Runner` scenario autocomplete across major editors.
15. **[Deployment and LGPL-3.0 Compliance](deployment.md)**: Packaging shared LGPL-3.0 desktop bundles, macOS CLIs, Yocto (`meta-qmltui`), and Python (`PySide6`) apps.
16. **[Browser Demos (Qt for WebAssembly)](webassembly.md)**: Optional WebAssembly target (`qmltui_wasm_app()` + `xterm.js`) for interactive browser demos and playgrounds.

For CMake options, `find_package(QmlTui)` installation, and runtime environment variables, see [Build Configuration and Installation](../build-configuration.md). For framework contribution checklists (adding QML types, recipes, sanitizers, and coverage), see [Adding Features](../contributing/adding-features.md).
