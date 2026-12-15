# QmlTui Documentation

**QmlTui** is a retained-mode terminal UI framework built on **[Qt QML](https://doc.qt.io/qt-6/qtqml-index.html)** (Qt 6.8+) and C++17. Declare layouts, box-drawing borders, focus chains, states, and property bindings in QML while keeping models and business logic in C++ (`QCoreApplication`, `QObject`, `QML_ELEMENT`, `QAbstractItemModel`, and `QSortFilterProxyModel`), without `QtQuick`, `QtGui`, or a display server.

## Interactive Component Gallery

Browse 42 interactive demos covering all 72 built-in types in `qmltui_gallery`:

![QmlTui Interactive Component Gallery](assets/casts/gallery-tour.gif)

## Start Here

- **Build your first app**: Start from **[`qmltui/template`](https://github.com/qmltui/template)** ([Use this template](https://github.com/qmltui/template/generate)), follow the [Getting Started Tutorial](getting-started.md), or copy [`examples/helloworld/`](../examples/helloworld/). Coming from Qt Quick? See [Migrating from Qt Quick](guides/migrating-from-qt-quick.md).
- **Core UI model**: Read [Layouts & Cell Geometry](guides/layouts.md), [Input & Focus](guides/input-and-focus.md), [Styling & Colors](guides/styling-and-colors.md), [Models in QmlTui Views](guides/models.md), and [Python (PySide6)](guides/python-pyside6.md).
- **Build, editors, and testing**: Configure `FetchContent` or `find_package(QmlTui)` in [Build Configuration and Installation](build-configuration.md), set up `qmlls` in [Editor and IDE Setup](guides/editor-setup.md), write snapshot tests in [Testing with Runner](guides/testing.md), or wire up [Agentic Development](guides/agentic-development.md).
- **Examples and ecosystem**: Browse [Examples and Recipes](examples.md), standalone [Official Add-on Modules](addons.md) ([`Dock`](addons.md#qmltui-dock), [`Markdown`](addons.md#qmltui-markdown), [`Charts`](addons.md#qmltui-charts), [`PtyView`](addons.md#qmltui-ptyview), [`Image`](addons.md#qmltui-image), [`TVision`](addons.md#qmltui-tvision)), and 13 showcase applications in [qmltui/apps](https://github.com/qmltui/apps).

## Guides and API Reference

- **[Guides Index](guides/index.md)**: Architecture, Qt Quick migration, layouts, input and focus, styling, models, Python (PySide6), animation and states, inline mode, custom C++ items, `Runner` testing, agentic workflows, editor setup, deployment, and [Performance & Benchmarks](guides/performance.md).
- **[QML Types Reference](qml-types/index.md)**: Properties, methods, and signals for all 72 types across `QmlTui` and `QmlTui.Controls`.
- **[C++ Classes Reference](cpp-classes/index.md)**: Public C++ headers for `Terminal`, `Item`, `TextGridBuffer`, `Cell`, `Color`, `TerminalCapabilities`, and `Runner`.
- **[Release Notes & Changelog](changes/changelog.md)**: Version history and migration notes.
- **[Contributing](../CONTRIBUTING.md)**: Local development workflow, [Adding Features](contributing/adding-features.md), [CI Runners](contributing/ci-runners.md), and [Recording Demos](contributing/recording.md).
