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

<h3 align="center">Retained-Mode QML for the Terminal</h3>

<p align="center">
  Build reactive terminal UIs with QML property bindings and C++17 models on <code>QCoreApplication</code>.<br>
  <strong>Depends only on <code>Qt6::Core</code> and <code>Qt6::Qml</code></strong> — no <code>QtGui</code>, no <code>QtQuick</code>, and no display server.
</p>

<p align="center">
  <a href="https://qmltui.github.io/"><strong>Documentation</strong></a> ·
  <a href="https://qmltui.github.io/playground.html"><strong>Live Playground</strong></a> ·
  <a href="https://qmltui.github.io/playground.html?mode=gallery"><strong>Component Gallery</strong></a> ·
  <a href="https://qmltui.github.io/showcase.html"><strong>App Showcase</strong></a>
</p>

![QmlTui Showcase Applications](docs/assets/casts/apps-showcase.gif)

<p align="center">
  <sub>Featured in <a href="https://github.com/qmltui/apps"><strong>qmltui/apps</strong></a>:
  <a href="https://github.com/qmltui/apps/tree/main/apps/agent_stream">agent_stream</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/qtop">qtop</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/container_fleet">container_fleet</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/file_manager">file_manager</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/industrial_plc_hmi">industrial_plc_hmi</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/turbo_hex">turbo_hex</a> ·
  <a href="https://github.com/qmltui/apps/tree/main/apps/audio_player">audio_player</a> ·
  <a href="docs/examples.md#showcase-applications-qmltuiapps">all 13 apps →</a></sub>
</p>

## Why QmlTui?

- **Headless Qt (`Qt6::Core` + `Qt6::Qml` only)**: Runs Qt's QML engine (`QQmlApplicationEngine`, property bindings, signals/slots, `QML_ELEMENT`) directly on `QCoreApplication` with zero `QtGui` or window-system dependencies—ideal for SSH sessions, containers, embedded Linux, and terminals on Linux, macOS, and Windows.
- **Retained-Mode Cell Scene Graph**: Declare layouts, box-drawing borders, focus chains, `State`s, `Transition`s, and `Behavior` animations in QML. Property changes mark only affected subtrees dirty, paint into a double-buffered 24-byte [`Cell`](docs/cpp-classes/cell.md) grid, and emit minimal synchronized ANSI/SGR diffs.
- **Full-Screen (`AltScreen`) & Scrollback (`Inline`) Modes**: Build full-viewport applications (`Terminal.AltScreen`) or interactive CLI and coding-agent sessions (`Terminal.Inline` + [`Scrollback`](docs/qml-types/scrollback.md)) that commit output directly to native terminal scrollback.
- **Shared C++ & Python Models**: Drive virtualized `ListView`, `TableView`, `TreeView`, and `GridView` components from `QAbstractItemModel` and `QSortFilterProxyModel` in C++, or host QmlTui from Python via [`PySide6`](examples/recipes/pyside6/) without custom C++ bindings.
- **Controls, Sub-Cell Plotting & Terminal Graphics**: Includes [`QmlTui.Controls`](docs/qml-types/index.md) (`Button`, `Panel`, `Dialog`, `TabBar`, `Slider`, `Sparkline`, and more), sub-cell Braille/block [`Canvas`](docs/qml-types/canvas.md) drawing, plus opt-in Kitty/Sixel/half-block [`Image`](docs/qml-types/image.md) rendering (and official add-ons for embedded PTY shells, Markdown, charting, and Turbo Vision MDI).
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

To build the repository examples locally, install **CMake 3.21+**, **Ninja**, a **C++17** compiler, and **Qt 6.8+** with **`Core` and `Qml`** (tested across Qt 6.8 through 6.12; building tests additionally requires `Qt6::Test`):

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

Pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/<kit>` if Qt 6.8+ is not on `PATH` (for example on Ubuntu 24.04 where system `apt` ships Qt 6.4, macOS Homebrew `$(brew --prefix qt)`, or Windows Qt Online Installer — see [Prerequisites](docs/getting-started.md#prerequisites)).

![QmlTui Interactive Component Gallery](docs/assets/casts/gallery-tour.gif)

### Start Your Own Project

- **GitHub Template Repository (Recommended)**: Create a new repository from **[`qmltui/template`](https://github.com/qmltui/template)** ([**Use this template →**](https://github.com/qmltui/template/generate)) for a ready-to-build C++17/QML app with `find_package` + `FetchContent` support, `QmlTui.Controls`, a C++ `QML_ELEMENT` controller, `CMakePresets.json`, `Runner` CTest smoke tests, editor configs (`qmlls` / `clangd` / VS Code), `AGENTS.md`, and cross-platform CI.
- **Standalone C++ / CMake Walkthrough**: Follow the step-by-step [Getting Started tutorial](docs/getting-started.md) (includes a 3-minute Qt/QML primer for newcomers) or copy the minimal `QmlTui::Core`-only example in [`examples/helloworld/`](examples/helloworld/). Coming from Qt Quick? See [Migrating from Qt Quick](docs/guides/migrating-from-qt-quick.md).
- **Python (`PySide6`)**: Build the public-Qt C++ QML plugins once and host `QmlTui` and `QmlTui.Controls` directly from Python on `QCoreApplication` without custom C++ bindings—see the [Python (PySide6) guide](docs/guides/python-pyside6.md) and [`examples/recipes/pyside6/`](examples/recipes/pyside6/).

## QML Modules and CMake Targets

`QmlTui::Core` and `QmlTui::Controls` require only **`Qt6::Core`** and **`Qt6::Qml`** (pinned `utf8proc` is fetched automatically via `FetchContent`, or linked from the system with `-DQMLTUI_USE_SYSTEM_UTF8PROC=ON`). **`Qt6::Gui` is never linked** unless you explicitly opt into `QmlTui::Image`:

| QML Import | CMake Target | Default | Dependencies | Summary |
| :--- | :--- | :--- | :--- | :--- |
| `import QmlTui` | `QmlTui::Core` | `ON` | `Qt6::Core`, `Qt6::Qml`, `utf8proc` | `Terminal` (`AltScreen`/`Inline`), `Scrollback`, `Item`, `Popup`, `Rectangle`, `Text`, `TextInput`, `TextArea`, layouts, virtualized views, `Canvas`, input, states, animations |
| `import QmlTui.Controls` | `QmlTui::Controls` | `ON` | `QmlTui::Core` | `Button`, `CheckBox`, `RadioButton`, `ComboBox`, `SpinBox`, `Slider`, `ProgressBar`, `BusyIndicator`, `Sparkline`, `TabBar`, `StackView`, `Panel`, `Dialog`, `ToolTip` |
| `import QmlTui.Image` | `QmlTui::Image` | `OFF` | `QmlTui::Core`, `Qt6::Gui`, `Qt6::Network` | `Image` and `AnimatedSprite` via Kitty, Sixel, or Unicode half-blocks (`-DQMLTUI_ENABLE_IMAGE=ON`) |
| *(C++ / CLI)* | `QmlTui::Runner` | `BUILD_TESTING` | `QmlTui::Core` | Headless scenario driver ([`qmltui::Runner`](docs/cpp-classes/runner.md) and `qmltui-runner`) with virtual clock, snapshots, style/paint audits, and `.cast` recording |

See [Build Configuration and Installation](docs/build-configuration.md) for `FetchContent`, `find_package(QmlTui)`, CMake options, and environment variables.

### Official Add-on Modules

See [Official Add-on Modules](docs/addons.md) for CMake `FetchContent` / `find_package()` setup, platform notes, and QML examples.

| QML Import | Repository & Target | License | Summary |
| :--- | :--- | :--- | :--- |
| `import QmlTui.TVision` | [`qmltui/tvision`](https://github.com/qmltui/tvision) (`QmlTui::TVision`) | `BSD-3-Clause` | Borland Turbo Vision-inspired Multi-Document Interface (MDI) windowing (`TvDesktop`, `TvWindow`, `TvMenuBar`, `TvDialog`, `TvButton`, `TvStatusLine`), per-file `TvPalette` themes, and `TvDropShadow` (showcased in [`turbo_hex`](https://github.com/qmltui/apps/tree/main/apps/turbo_hex)) |
| `import QmlTui.Markdown` | [`qmltui/markdown`](https://github.com/qmltui/markdown) (`QmlTui::Markdown`) | `BSD-3-Clause` | CommonMark and GFM rendering via KDE `md4qt` (`MdDoc`, scrollable `MdView`, content-sized `MdBlock` for `Terminal.Inline`/`Scrollback`, `MdDocStyle` presets, terminal-safe `MdPalette`, OSC 8 hyperlinks, and 13-language `SyntaxHighlighter`; showcased in [`markdown_viewer`](https://github.com/qmltui/apps/tree/main/apps/markdown_viewer), [`agent_stream`](https://github.com/qmltui/apps/tree/main/apps/agent_stream), and [`file_manager`](https://github.com/qmltui/apps/tree/main/apps/file_manager)) |
| `import QmlTui.Charts` | [`qmltui/charts`](https://github.com/qmltui/charts) (`QmlTui::Charts`) | `BSD-3-Clause` | Zero-dependency terminal charting (`ChartView` with Braille/HalfBlock `LineSeries`/`AreaSeries`/`ScatterSeries` and 1/8-cell `BarSeries`/`BarSet`, `BarChart`, dual Y-axes, `ReferenceLine`, `ChartLegend`, opt-in crosshair readout, `TimeSeriesModel` ring buffer, `Heatmap`, and horizontal/vertical thresholded `Gauge` meters; showcased in [`plotting_dashboard`](https://github.com/qmltui/apps/tree/main/apps/plotting_dashboard) and [`industrial_plc_hmi`](https://github.com/qmltui/apps/tree/main/apps/industrial_plc_hmi)) |
| `import QmlTui.PtyView` | [`qmltui/ptyview`](https://github.com/qmltui/ptyview) (`QmlTui::PtyView`) | `BSD-3-Clause` | Embedded Unix pseudo-terminal viewport (`PtyView`) backed by POSIX `openpty` and `libvterm` on Linux and macOS, with scrollback, scrollbar, SGR mouse/key forwarding, and opt-in OSC title/clipboard/notification hooks (showcased in [`file_manager`](https://github.com/qmltui/apps/tree/main/apps/file_manager)) |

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

- **Headless startup & footprint**: Linking only `Qt6::Core` and `Qt6::Qml`, a minimal QmlTui app starts in **11.6 ms** wall time (**4.4 ms** in-process, **29.4 MiB** VmRSS) vs. **31.8 ms** / **50.9 MiB** for an equivalent offscreen Qt Quick app (**2.7× faster launch**, **42% less RAM**).
- **24-byte value-type `Cell` & sub-millisecond frames**: [`Cell`](docs/cpp-classes/cell.md) stores UTF-8 grapheme clusters up to 11 bytes inline without per-cell heap allocation. Consecutive `TextGridBuffer` frames emit **0 bytes** while idle and complete full update + paint + ANSI diff passes in **16.9–166.6 µs** at `80×24` (**36.8–308.2 µs** at `240×70`).
- **100k–1M-row virtualized views**: On an 80×24 viewport backed by a 100,000-row C++ `QAbstractListModel` (Release `-O3`, `pragma ComponentBehavior: Bound`), 1-row virtualized scroll steps take **13.7–30.2 µs** (`23.3–40.9 µs` with ANSI diffing) at **1.0 model read per newly visible row**—**3.7×–15.9× faster** than Qt Quick Software and **9.8×–20.2× faster** than Qt Widgets—while a 4-column, 1,000,000-row `TableView` scrolls in **66–89 µs** with **0 delegate churn**. See **[Performance and Benchmarks](docs/guides/performance.md)** for full charts, methodology, `Terminal.Inline` throughput, and one-command reproduction.

## Platform Support and Design Notes

- **Supported platforms**: Linux, macOS, and Windows (Windows Terminal and modern ConPTY sessions; legacy `conhost.exe` is not targeted).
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
