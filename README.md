<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/branding/qmltui_lockup_dark.svg">
    <img alt="QmlTui" src="docs/assets/branding/qmltui_lockup_light.svg" width="360">
  </picture>
</p>

<p align="center">
  <a href="https://github.com/qmltui/qmltui/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/qmltui/qmltui/actions/workflows/ci.yml/badge.svg?branch=main"></a>
  <a href="https://github.com/qmltui/qmltui/blob/badges/summary.md"><img alt="Coverage" src="https://github.com/qmltui/qmltui/raw/badges/coverage.svg"></a>
</p>

<h3 align="center">Declarative Terminal UIs on Headless Qt</h3>

<p align="center">
  A retained-mode QML scene graph with layouts, animations, and C++/Python models —<br>
  <strong>powered only by <code>Qt6::Core</code> and <code>Qt6::Qml</code></strong>, with no GUI stack or display server.
</p>

<p align="center">
  <a href="https://qmltui.github.io/"><strong>Documentation</strong></a> ·
  <a href="https://qmltui.github.io/playground.html"><strong>Live Playground</strong></a> ·
  <a href="https://qmltui.github.io/playground.html?mode=gallery"><strong>Component Gallery</strong></a> ·
  <a href="https://qmltui.github.io/showcase.html"><strong>App Showcase</strong></a>
</p>

![QmlTui Showcase Applications](docs/assets/casts/apps-showcase.gif)

<p align="center">
  <sub>Featured in <a href="https://github.com/qmltui/apps"><strong>qmltui/apps</strong></a>, <a href="https://github.com/qmltui/dock"><strong>qmltui/dock</strong></a> &amp; <a href="https://github.com/qmltui/charts"><strong>qmltui/charts</strong></a>:
  <a href="https://github.com/qmltui/apps/tree/main/apps/agent_stream">agent_stream</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/qtop">qtop</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/container_fleet">container_fleet</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/file_manager">file_manager</a> ·
  <a href="https://github.com/qmltui/dock/tree/main/examples/hello_dock">hello_dock</a> ·
  <a href="https://github.com/qmltui/charts/tree/main/examples/hello_charts">hello_charts</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/industrial_plc_hmi">industrial_plc_hmi</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/turbo_hex">turbo_hex</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/qtape">qtape</a> ·
  <a href="docs/examples.md#showcase-applications-qmltuiapps">all 13 apps →</a></sub>
</p>

## Why QmlTui?

- **Headless Qt (`Qt6::Core` + `Qt6::Qml` only)**: Runs [Qt QML](https://doc.qt.io/qt-6/qtqml-index.html) (`QQmlApplicationEngine`, property bindings, signals/slots, `QML_ELEMENT`) directly on `QCoreApplication` with zero `QtGui` or window-system dependencies—ideal for SSH sessions, containers, embedded Linux, and terminals on Linux, macOS, and Windows.
- **Retained-Mode Cell Scene Graph**: Declare layouts, box-drawing borders, focus chains, `State`s, `Transition`s, and `Behavior` animations in QML. Property changes mark only affected subtrees dirty, paint into a double-buffered 24-byte [`Cell`](docs/cpp-classes/cell.md) grid, and emit minimal synchronized ANSI/SGR diffs.
- **Full-Screen (`AltScreen`) & Scrollback (`Inline`) Modes**: Build full-viewport applications (`Terminal.AltScreen`) or interactive CLI and coding-agent sessions (`Terminal.Inline` + [`Scrollback`](docs/qml-types/scrollback.md)) that commit output directly to native terminal scrollback.
- **Shared C++ & Python Models**: Drive virtualized `ListView`, `TableView`, `TreeView`, and `GridView` components from `QAbstractItemModel` and `QSortFilterProxyModel` in C++, or host QmlTui from Python via [`PySide6`](examples/recipes/pyside6/) without custom C++ bindings.
- **Controls, Sub-Cell Plotting & Official Add-ons**: Includes [`QmlTui.Controls`](docs/qml-types/index.md) (`Button`, `Panel`, `Dialog`, `TabBar`, `Slider`, `Sparkline`, and more), sub-cell Braille/block [`Canvas`](docs/qml-types/canvas.md) drawing, plus standalone [official add-ons](docs/addons.md) for tiling workspaces and drawers ([`Dock`](docs/addons.md#qmltui-dock)), Markdown, charting, embedded PTY shells, Kitty/Sixel/half-block [`Image`](docs/addons.md#qmltui-image) rendering, and Turbo Vision MDI.
- **Headless Testing & Agentic Loop**: Link [`QmlTui::Runner`](docs/cpp-classes/runner.md) under `BUILD_TESTING` to drive input deterministically on a virtual clock, assert UTF-8 frames and SGR styles in CTest, audit idle repaint budgets, and record `.cast` demos without a PTY.

## Hello, World!

A QmlTui application is an ordinary headless `QCoreApplication` loading a root [`Terminal`](docs/qml-types/terminal.md) item (from [`examples/helloworld/`](examples/helloworld/)):

```cpp
// main.cpp — links only Qt6::Core, Qt6::Qml, and QmlTui::Core
#include <QCoreApplication>
#include <QQmlApplicationEngine>

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.loadFromModule("HelloQmlTui", "Main");
    if (engine.rootObjects().isEmpty()) {
        return -1;
    }
    return app.exec();
}
```

```qml
// Main.qml
pragma ComponentBehavior: Bound
import QtQml
import QmlTui

Terminal {
    id: root
    property int count: 0

    title: count === 0 ? "Hello QmlTui!" : "Interactions: " + root.count
    color: "#0d1117"

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Q) {
            event.accepted = true;
            console.log("Goodbye!");
            Qt.quit();
        } else if (event.key === Qt.Key_Enter || event.key === Qt.Key_Return) {
            event.accepted = true;
            root.count++;
        } else if (event.key === Qt.Key_R) {
            event.accepted = true;
            root.count = 0;
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: 52
        height: 11
        border {
            style: Border.Single
            color: "#2cde85"
        }

        Column {
            anchors.centerIn: parent
            spacing: 1

            Text {
                text: "Hello, QmlTui!"
                color: "#00ff66"
                bold: true
            }

            Text {
                text: "QML Declarative terminal UIs"
                color: "#2cde85"
                dim: true
            }

            Text {
                text: "Interactions: " + root.count
                color: "#c9d1d9"
            }

            Text {
                text: "[Enter] Count  •  [R] Reset  •  [Q] Quit"
                color: "#8b949e"
                dim: true
            }
        }
    }
}
```

## Quickstart

Requires **CMake 3.21+**, **Ninja**, a **C++17** compiler, and **[Qt 6.8+](https://doc.qt.io/qt-6/get-and-install-qt.html)** with **`Core`** and **`Qml`** (tested through Qt 6.12; repository tests also require `Qt6::Test`):

```sh
git clone https://github.com/qmltui/qmltui.git
cd qmltui
cmake -S . -B build -G Ninja \
  -DQMLTUI_BUILD_EXAMPLES=ON \
  -DQMLTUI_BUILD_TESTS=OFF \
  -DQMLTUI_BUILD_BENCHMARKS=OFF
cmake --build build --target qmltui_gallery
./build/examples/gallery/qmltui_gallery
```

Pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.x/<kit>` if CMake cannot find Qt 6.8+ automatically (see [Prerequisites](docs/getting-started.md#prerequisites)).

![QmlTui Interactive Component Gallery](docs/assets/casts/gallery-tour.gif)

### Start Your Own Project

- **GitHub Template (Recommended)**: Create a repo from **[`qmltui/template`](https://github.com/qmltui/template)** ([**Use this template →**](https://github.com/qmltui/template/generate)) with `find_package` + `FetchContent`, `QmlTui.Controls`, a C++ `QML_ELEMENT` controller, `Runner` tests, editor configs, and CI.
- **Standalone C++ / CMake**: Follow the [Getting Started tutorial](docs/getting-started.md) or copy [`examples/helloworld/`](examples/helloworld/). Coming from Qt Quick? See [Migrating from Qt Quick](docs/guides/migrating-from-qt-quick.md).
- **Python (`PySide6`)**: Build the public-Qt QML plugins once and host `QmlTui` directly from Python on `QCoreApplication` — see the [Python (PySide6) guide](docs/guides/python-pyside6.md) and [`examples/recipes/pyside6/`](examples/recipes/pyside6/).

## QML Modules and CMake Targets

`QmlTui::Core` and `QmlTui::Controls` require only **`Qt6::Core`** and **`Qt6::Qml`** (pinned `utf8proc` is fetched automatically via `FetchContent`, or linked from the system with `-DQMLTUI_USE_SYSTEM_UTF8PROC=ON`). **`Qt6::Gui` is never linked** by `qmltui`:

| QML Import | CMake Target | Default | Dependencies | Summary |
| :--- | :--- | :--- | :--- | :--- |
| `import QmlTui` | `QmlTui::Core` | `ON` | `Qt6::Core`, `Qt6::Qml`, `utf8proc` | `Terminal` (`AltScreen`/`Inline`), `Scrollback`, `Item`, `Popup`, `Rectangle`, `Text`, `TextInput`, `TextArea`, layouts, virtualized views, `Canvas`, input, states, animations |
| `import QmlTui.Controls` | `QmlTui::Controls` | `ON` | `QmlTui::Core` | `Button`, `CheckBox`, `RadioButton`, `ComboBox`, `SpinBox`, `Slider`, `ProgressBar`, `BusyIndicator`, `Sparkline`, `TabBar`, `StackView`, `Panel`, `Dialog`, `ToolTip` |
| *(C++ / CLI)* | `QmlTui::Runner` | `BUILD_TESTING` | `QmlTui::Core` (`Qt6::Network` optional for `session` daemon) | Headless scenario driver ([`qmltui::Runner`](docs/cpp-classes/runner.md) and `qmltui-runner`) with virtual clock, snapshots, style/paint audits, and `.cast` recording |

See [Build Configuration and Installation](docs/build-configuration.md) for `FetchContent`, `find_package(QmlTui)`, CMake options, and environment variables.

### Official Add-on Modules

See [Official Add-on Modules](docs/addons.md) for CMake `FetchContent` / `find_package()` setup, platform notes, and QML examples.

| QML Import | Repository & Target | License | Summary |
| :--- | :--- | :--- | :--- |
| `import QmlTui.Dock` | [`qmltui/dock`](https://github.com/qmltui/dock) (`QmlTui::Dock`) | `BSD-3-Clause` | Tiling split-pane workspace, tabbed dock groups, standalone `SplitView`, and edge `Drawer` (`DockWorkspace`, `DockSplit`, `DockGroup`, `DockPane`, `DockKeymap`) |
| `import QmlTui.Markdown` | [`qmltui/markdown`](https://github.com/qmltui/markdown) (`QmlTui::Markdown`) | `BSD-3-Clause` | CommonMark/GFM via `md4qt` (`MdDoc`, `MdView`, inline `MdBlock`, OSC 8 links, 13-language `SyntaxHighlighter`) |
| `import QmlTui.Charts` | [`qmltui/charts`](https://github.com/qmltui/charts) (`QmlTui::Charts`) | `BSD-3-Clause` | Zero-dependency charting (`ChartView`, line/area/scatter/bar series, `TimeSeriesModel`, `Heatmap`, `Gauge`) |
| `import QmlTui.PtyView` | [`qmltui/ptyview`](https://github.com/qmltui/ptyview) (`QmlTui::PtyView`) | `BSD-3-Clause` | Embedded Unix PTY viewport (`PtyView`) backed by POSIX `openpty` and `libvterm` on Linux and macOS |
| `import QmlTui.Image` | [`qmltui/image`](https://github.com/qmltui/image) (`QmlTui::Image`) | `BSD-3-Clause` | Raster `Image`, `AnimatedSprite`, and `ImageProvider` via Kitty, Sixel, or Unicode half-block/Braille (`Qt6::Gui`, `Qt6::Network`) |
| `import QmlTui.TVision` | [`qmltui/tvision`](https://github.com/qmltui/tvision) (`QmlTui::TVision`) | `BSD-3-Clause` | Borland Turbo Vision-inspired MDI windowing (`TvDesktop`, `TvWindow`, `TvMenuBar`, `TvDialog`, `TvPalette`) |

## Headless Testing

Link `QmlTui::Runner` under `BUILD_TESTING` to drive your unmodified executable headlessly on `QCoreApplication`—sweeping viewports with 0-based `(x, y)` rulers, inspecting `#RRGGBBAA` / SGR styles, stepping animations on a virtual clock, checking idle repaint budgets, and recording deterministic `.cast` replays:

```sh
cmake -S . -B build -G Ninja -DQMLTUI_BUILD_TESTS=ON -DQMLTUI_BUILD_EXAMPLES=ON
cmake --build build --target qmltui-runner hello_qmltui
./build/tools/qmltui-runner/qmltui-runner --clock virtual --sweep --idle-ms 300 --ruler --styled \
  -- ./build/examples/helloworld/hello_qmltui
```

See [Testing with Runner](docs/guides/testing.md) and [Agentic Development Loop](docs/guides/agentic-development.md). Pre-built standalone `qmltui-runner` archives for Linux, macOS, and Windows are also published on [GitHub Releases](https://github.com/qmltui/qmltui/releases).

## Performance and Memory

- **Headless startup & footprint**: Linking only `Qt6::Core` and `Qt6::Qml`, a minimal QmlTui app launches over **2.5× faster** with roughly **40% less resident memory** than an equivalent offscreen Qt Quick application.
- **24-byte value-type `Cell` & sub-millisecond frames**: [`Cell`](docs/cpp-classes/cell.md) stores UTF-8 grapheme clusters up to 11 bytes inline without per-cell heap allocation. Consecutive `TextGridBuffer` frames emit **0 bytes** while idle and complete full update + paint + ANSI diff passes in well under a millisecond from `80×24` up to `240×70`.
- **100k–1M-row virtualized views**: On an `80×24` viewport backed by a C++ `QAbstractListModel` (`pragma ComponentBehavior: Bound`), virtualized views scroll with **1.0 model read per newly visible row** and **0 delegate churn** across 100k–1M rows. See **[Performance and Benchmarks](docs/guides/performance.md)** for full numbers, SVG charts, methodology, `Terminal.Inline` throughput, and one-command reproduction.

## Platform Support and Design Notes

- **Supported platforms**: Linux, macOS, and Windows (Windows Terminal and modern ConPTY sessions; standalone/legacy `conhost.exe` is not targeted).
- **Integer character-cell geometry**: Coordinates and dimensions (`x`, `y`, `width`, `height`, margins, padding, spacing) are integer character cells; `Canvas` and `Image` draw sub-cell patterns inside those cell bounds.
- **Explicit keyboard quit path**: Raw-mode terminals have no window close button, and `TextInput`/`TextArea` bind `Ctrl+C` to copy. Applications must provide an explicit exit handler (such as `Q` or contextual `Escape` on the root `Terminal`).
- **Runtime capability probing**: [`TerminalCapabilities`](docs/qml-types/terminalcapabilities.md) probes DEC mode 2026, Kitty keyboard, SGR mouse, Kitty/Sixel graphics, and OSC 52 clipboard at startup and degrades cleanly when unsupported.
- **Flat views vs. trees**: `ListView`, `TableView`, `GridView`, and `Repeater` display one model level (`rootIndex` selects a subtree); multi-level hierarchies use `TreeView`.
- **Optional `Qt6::QmlPrivate` ABI**: `QMLTUI_ENABLE_PRIVATE_QT=ON` (default when private headers are installed) links `Qt6::QmlPrivate` to enable `Behavior` and direct-assignment `PropertyChanges`, coupling shared binaries to that `Qt 6.x` minor release. Pass `-DQMLTUI_ENABLE_PRIVATE_QT=OFF` for public-Qt-only builds (`Qt6::Core` + `Qt6::Qml` only) with binary compatibility across Qt 6 minor versions.

## Documentation

- **[Getting Started](docs/getting-started.md)** · **[Build & CMake](docs/build-configuration.md)** · **[Architecture](docs/guides/architecture.md)** · **[Performance & Benchmarks](docs/guides/performance.md)** · **[Editor Setup](docs/guides/editor-setup.md)**
- **[Guides](docs/guides/index.md)** · **[Inline Mode](docs/guides/inline-mode.md)** · **[Testing with Runner](docs/guides/testing.md)** · **[Deployment & LGPL](docs/guides/deployment.md)** · **[Agentic Loop](docs/guides/agentic-development.md)**
- **[Examples & Recipes](docs/examples.md)** ([qmltui/apps](https://github.com/qmltui/apps)) · **[Official Add-ons](docs/addons.md)** · **[QML Types Reference](docs/qml-types/index.md)** · **[C++ Classes Reference](docs/cpp-classes/index.md)**
- **[Changelog](docs/changes/changelog.md)** · **[Contributing](CONTRIBUTING.md)**

## License

QmlTui is available under the **GNU Lesser General Public License v3.0 (`LGPL-3.0-only`)**. Examples and the [starter template](https://github.com/qmltui/template) are **BSD-3-Clause**; documentation is **CC-BY-4.0**. See [LICENSE.md](LICENSE.md).

QmlTui is an independent open-source project and not a product of The Qt Company.
