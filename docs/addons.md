# Official Add-on Modules

`QmlTui.Core` and `QmlTui.Controls` intentionally stay minimal and free of third-party parsers, platform-specific terminal emulators, and opinionated desktop themes. Higher-level toolkits and parser integrations live as standalone **official add-on modules** under the [`qmltui`](https://github.com/qmltui) GitHub organization.

All official add-ons are licensed under **`BSD-3-Clause`**, share the same `FetchContent` and `find_package()` CMake conventions as QmlTui, and ship standalone examples and headless `Runner` test suites.

## Module Overview

| Module | QML Import | CMake Target | `find_package` Package | External Dependencies | Platforms |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **[QmlTui Dock](#qmltui-dock)** | `import QmlTui.Dock` | `QmlTui::Dock` | `QmlTuiDock` | None | Linux, macOS, Windows |
| **[QmlTui Markdown](#qmltui-markdown)** | `import QmlTui.Markdown` | `QmlTui::Markdown` | `QmlTuiMarkdown` | KDE `md4qt` (auto-fetched or system) | Linux, macOS, Windows |
| **[QmlTui Charts](#qmltui-charts)** | `import QmlTui.Charts` | `QmlTui::Charts` | `QmlTuiCharts` | None | Linux, macOS, Windows |
| **[QmlTui PtyView](#qmltui-ptyview)** | `import QmlTui.PtyView` | `QmlTui::PtyView` | `QmlTuiPtyView` | `libvterm >= 0.3` (auto-fetched or system) | Linux, macOS (POSIX `openpty`) |
| **[QmlTui Image](#qmltui-image)** | `import QmlTui.Image` | `QmlTui::Image` | `QmlTuiImage` | `Qt6::Gui`, `Qt6::Network` | Linux, macOS, Windows |
| **[QmlTui TVision](#qmltui-tvision)** | `import QmlTui.TVision` | `QmlTui::TVision` | `QmlTuiTVision` | None | Linux, macOS, Windows |

## Consuming an Add-on in CMake

Every official add-on can be integrated either from source via `FetchContent` or from an installed prefix via `find_package()`.

### Option 1: CMake `FetchContent`

Declare `QmlTui` first (or find an installed `QmlTui` package), fetch the add-on repository, link its `QmlTui::<Addon>` target, and list its QML module target in `qt_add_qml_module(... DEPENDENCIES TARGET ...)` so `qmllint` resolves its types statically:

```cmake
include(FetchContent)
FetchContent_Declare(
    qmltui_charts
    GIT_REPOSITORY https://github.com/qmltui/charts.git
    GIT_TAG main
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(qmltui_charts)

qt_add_qml_module(my_app
    URI MyApp
    QML_FILES Main.qml
    DEPENDENCIES TARGET QmlTui::Core TARGET QmlTui::Controls TARGET QmlTuiCharts
)
target_link_libraries(my_app PRIVATE QmlTui::Core QmlTui::Controls QmlTui::Charts)
```

### Option 2: Installed Prefix (`find_package`)

To install an add-on alongside an installed `QmlTui` prefix (see [Build Configuration and Installation](build-configuration.md)):

```sh
cmake -S . -B build -DQMLTUI_USE_INSTALLED=ON -DCMAKE_PREFIX_PATH=/path/to/qmltui-prefix
cmake --build build
ctest --test-dir build -LE Demo --output-on-failure
cmake --install build --prefix /path/to/qmltui-prefix
```

Downstream projects can then consume the installed package with `find_package(QmlTuiCharts 0.6 REQUIRED)` (or `QmlTuiDock`, `QmlTuiMarkdown`, `QmlTuiPtyView`, `QmlTuiImage`, `QmlTuiTVision`) and link the corresponding `QmlTui::*` target.

> **Packaging & License Notices**: When bundling applications that link official add-ons, include each add-on's `BSD-3-Clause` notice (and upstream third-party notices for `md4qt` or `libvterm` when applicable). See [Deployment and LGPL-3.0 Compliance](guides/deployment.md).

---

## QmlTui Dock

Retained-mode terminal tiling workspaces, tabbed dock groups, standalone resizable `SplitView` containers, and collapsible edge `Drawer` panels built natively on QmlTui's scene graph with shared single-cell junction borders.

- **Repository**: [`qmltui/dock`](https://github.com/qmltui/dock) ([Overview](https://github.com/qmltui/dock/blob/main/docs/index.md) · [Guides & Patterns](https://github.com/qmltui/dock/blob/main/docs/guide.md) · [API Reference](https://github.com/qmltui/dock/blob/main/docs/reference.md))
- **Import / Target**: `import QmlTui.Dock` · `QmlTui::Dock` (`DEPENDENCIES TARGET QmlTuiDock`)
- **Example**: [`examples/hello_dock/`](https://github.com/qmltui/dock/tree/main/examples/hello_dock) (`dock_hello`)
- **Dependencies**: None beyond Qt 6.8+ (`Qt6::Core`, `Qt6::Qml`), `QmlTui::Core`, and `QmlTui::Controls`

### Key Types

- **Tiling BSP workspace**: `DockWorkspace` (hybrid declarative and dynamic C++ BSP layout engine with single-pass shared 1-cell junction borders, inline or dedicated header rows, mouse sash resizing, drag-and-drop tab reordering and 5-zone/root-edge docking, `AutoCollapse` / `AutoStack` / `Clamp` narrow-viewport policies, opt-in collapsed bottom bar, discrete animations, and JSON `saveLayout()` / `restoreLayout()`), `DockSplit`, `DockGroup`, and `DockPane` (`FocusScope`-based pane preserving focus and widget state across topology changes).
- **Standalone splits & drawers**: `SplitView` (standalone 1D horizontal/vertical resizable split container with live or ghost resizing, keyboard `resizeMode`, and collapsible panes), `Split` attached sizing/collapse constraints (`Split.minimumWidth`, `Split.preferredWidth`, `Split.fillWidth`, `Split.ratio`, `Split.collapsible`, `Split.collapsed`, `Split.collapsePriority`), and `Drawer` (edge-anchored panel supporting `Drawer.Overlay` and `Drawer.Inline` modes with edge resizing).
- **Keymaps, theming & primitives**: `DockKeymap` (opt-in `AltArrows`, `VimAlt`, and `CtrlW` prefix presets so workspaces do not steal `PtyView` or `TextArea` keys unless enabled), `DockPalette` (terminal-adaptive color tokens), `DockDragHandle` (screen-space pointer drag primitive), and `Dock` (enum namespace).

### Quick Example

```qml no-playground
pragma ComponentBehavior: Bound

import QtQml
import QmlTui
import QmlTui.Dock

Terminal {
    id: root

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q && (event.modifiers & Qt.ControlModifier)) {
            Qt.quit();
            event.accepted = true;
        }
    }

    DockWorkspace {
        id: workspace
        anchors.fill: parent
        borderStyle: Dock.Rounded

        DockKeymap {
            target: workspace
            preset: DockKeymap.VimAlt
        }

        DockSplit {
            orientation: Qt.Horizontal

            DockPane {
                paneId: "sidebar"
                title: "Explorer"
                Split.preferredWidth: 24
                Split.minimumWidth: 14
                Split.collapsible: true

                Text {
                    anchors.fill: parent
                    padding: 1
                    text: "Files"
                }
            }

            DockGroup {
                Split.fillWidth: true

                DockPane {
                    paneId: "editor"
                    title: "Main.qml"
                    badge: "*"

                    TextArea {
                        anchors.fill: parent
                        text: "Hello from QmlTui.Dock!"
                    }
                }

                DockPane {
                    paneId: "notes"
                    title: "README.md"

                    Text {
                        anchors.fill: parent
                        padding: 1
                        text: "Press Alt+H/L to focus panes, Alt+[ / ] to switch tabs, Ctrl+Q to quit."
                    }
                }
            }
        }
    }
}
```

---

## QmlTui Markdown

CommonMark and GitHub-Flavored Markdown (GFM) parsing, terminal layout, syntax highlighting, and declarative QML views built on QmlTui and KDE [`md4qt`](https://github.com/KDE/md4qt).

- **Repository**: [`qmltui/markdown`](https://github.com/qmltui/markdown) ([Overview](https://github.com/qmltui/markdown/blob/main/docs/index.md) · [Styling & Highlighting](https://github.com/qmltui/markdown/blob/main/docs/styling.md) · [API Reference](https://github.com/qmltui/markdown/blob/main/docs/reference.md))
- **Import / Target**: `import QmlTui.Markdown` · `QmlTui::Markdown` (`DEPENDENCIES TARGET QmlTuiMarkdown`)
- **Example**: [`examples/hello_markdown/`](https://github.com/qmltui/markdown/tree/main/examples/hello_markdown) (`markdown_hello`)
- **Used in showcase**: [`markdown_viewer`](https://github.com/qmltui/apps/tree/main/apps/markdown_viewer) (document reader), [`agent_stream`](https://github.com/qmltui/apps/tree/main/apps/agent_stream) (streaming inline transcripts), and [`file_manager`](https://github.com/qmltui/apps/tree/main/apps/file_manager) (source & Markdown previews)
- **Dependencies**: KDE `md4qt` (fetched automatically via `FetchContent`, or pass `-DQMLTUI_MARKDOWN_USE_SYSTEM_MD4QT=ON`), `QmlTui::Core`, and `QmlTui::Controls`

### Key Types

- **Document & views**: `MdDoc` (CommonMark/GFM parser, Unicode-safe wrapping, TOC/link/search metadata, `HighlightRange` and `Span` export), `MdView` (scrollable full-document `TextArea` with optional line numbers, search highlights, OSC 8 hyperlinks, and `linkActivated(url)`), and `MdBlock` (content-sized `Text` block suited for `Terminal.Inline` / `Scrollback` transcripts and cards).
- **Styling & highlighting**: `MdDocStyle` with presets (`ModernDocStyle`, `ClassicDocStyle`, `MinimalDocStyle`), `MdViewStyle`, terminal-safe `MdPalette` (`mdPalette` value type), and a public C++ 13-language `SyntaxHighlighter` (`Cpp`, `Qml`, `JavaScript`, `Python`, `Bash`, `Rust`, `Json`, `CMake`, `Markdown`, `Haskell`, `Go`, `Yaml`, `Html`).

### Quick Example

```qml no-playground
pragma ComponentBehavior: Bound

import QtQml
import QmlTui
import QmlTui.Markdown

Terminal {
    id: root
    focus: true

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            Qt.quit();
            event.accepted = true;
        }
    }

    MdDoc {
        id: doc
        text: "# Hello **Markdown**\n\n- Supports ~~strikethrough~~ and [**styled** `links`](https://example.com)"
    }

    MdView {
        anchors.fill: parent
        document: doc
    }
}
```

---

## QmlTui Charts

Zero-dependency retained-mode terminal charting and telemetry visualization built directly on QmlTui's sub-cell rendering.

- **Repository**: [`qmltui/charts`](https://github.com/qmltui/charts) ([Overview](https://github.com/qmltui/charts/blob/main/docs/index.md) · [Guides & Inspection](https://github.com/qmltui/charts/blob/main/docs/guide.md) · [API Reference](https://github.com/qmltui/charts/blob/main/docs/reference.md))
- **Import / Target**: `import QmlTui.Charts` · `QmlTui::Charts` (`DEPENDENCIES TARGET QmlTuiCharts`)
- **Example**: [`examples/hello_charts/`](https://github.com/qmltui/charts/tree/main/examples/hello_charts) (`charts_hello`)
- **Used in showcase**: [`plotting_dashboard`](https://github.com/qmltui/apps/tree/main/apps/plotting_dashboard) (live oscilloscope & Lissajous orbits) and [`industrial_plc_hmi`](https://github.com/qmltui/apps/tree/main/apps/industrial_plc_hmi) (telemetry gauges & trend scopes)
- **Dependencies**: Zero third-party dependencies beyond Qt 6.8+ (`Qt6::Core`, `Qt6::Qml`), `QmlTui::Core`, and `QmlTui::Controls`

### Key Types

- **Cartesian plots & series**: `ChartView` (Braille `2×4` and HalfBlock `1×2` subpixel rendering, auto-ranging `ValueAxis` / `CategoryAxis`, dual Y-axis `axisYRight`, stateless `pick()` / `mapToData()` / `mapToPlot()` inspection primitives), `LineSeries` (multi-point, `closed` XY orbits, `stepped`), `AreaSeries`, `ScatterSeries`, `BarSeries` / `BarSet` (1/8-cell sub-block precision), `BarChart`, `ReferenceLine`, and `ChartLegend`.
- **Streaming & telemetry widgets**: `TimeSeriesModel` (fixed-capacity ring-buffer `QAbstractListModel` with `O(1)`-amortized bounds), `Heatmap` (2D color matrix with `Viridis`/`Plasma`/`Inferno`/`Thermal`/`Monochrome` scales or custom `Gradient`), and `Gauge` (horizontal/vertical 1/8-cell thresholded meter with bullet-chart target markers).

### Quick Example

```qml no-playground
pragma ComponentBehavior: Bound

import QmlTui
import QmlTui.Charts

Terminal {
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            Qt.quit();
            event.accepted = true;
        }
    }

    ChartView {
        id: chart
        anchors.fill: parent
        title: "Latency (ms)"

        valueAxisY.min: 0
        valueAxisY.suffix: "ms"

        ReferenceLine {
            value: 50
            label: "SLA"
            color: "ansi:yellow"
        }

        AreaSeries {
            name: "p95"
            color: "ansi:cyan"
            values: [18, 22, 31, 27, 46, 58, 39, 29]
        }

        LineSeries {
            name: "p50"
            color: "ansi:green"
            values: [10, 12, 15, 14, 20, 24, 18, 13]
        }
    }
}
```

---

## QmlTui PtyView

Embedded Unix pseudo-terminal (PTY) viewport backed by POSIX `openpty` and [`libvterm`](https://www.leonerd.org.uk/code/libvterm/), allowing QmlTui applications to host interactive subshells and terminal tools inside a scene-graph item.

- **Repository**: [`qmltui/ptyview`](https://github.com/qmltui/ptyview) ([Overview](https://github.com/qmltui/ptyview/blob/main/docs/index.md) · [Usage Guide](https://github.com/qmltui/ptyview/blob/main/docs/guide.md) · [API Reference](https://github.com/qmltui/ptyview/blob/main/docs/reference.md))
- **Import / Target**: `import QmlTui.PtyView` · `QmlTui::PtyView` (`DEPENDENCIES TARGET QmlTuiPtyView`)
- **Example**: [`examples/hello_ptyview/`](https://github.com/qmltui/ptyview/tree/main/examples/hello_ptyview) (`ptyview_hello`)
- **Used in showcase**: [`file_manager`](https://github.com/qmltui/apps/tree/main/apps/file_manager) (integrated interactive shell drawer)
- **Platforms**: **Linux and macOS only** (requires POSIX `openpty`; not supported on Windows)
- **Dependencies**: `libvterm >= 0.3` (pinned 0.3.3 tarball fetched automatically via `FetchContent`, or pass `-DQMLTUI_PTYVIEW_USE_SYSTEM_LIBVTERM=ON` via `pkg-config`) and `QmlTui::Core`

### Highlights & Security Defaults

- Hosts an interactive child process inside a `PtyView` (`qmltui::Item`) with color rendering, scrollback, vertical scrollbar, bracketed paste, and keyboard / SGR mouse forwarding.
- OSC title, clipboard, and notification hooks are opt-in.
- `PtyView` launches `program` and `arguments` directly via `QProcess::start()` without shell interpolation; pass explicit `arguments` and avoid passing untrusted strings in `program`.

### Quick Example

```qml no-playground
pragma ComponentBehavior: Bound

import QtQml
import QmlTui
import QmlTui.PtyView

Terminal {
    id: root

    PtyView {
        id: pty
        anchors.fill: parent
        focus: true
        program: defaultUserShell()
        arguments: ["-l"]
        autoStart: true

        Keys.priority: Keys.BeforeItem
        Keys.onPressed: event => {
            if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_Q) {
                pty.terminate();
                Qt.quit();
                event.accepted = true;
            }
        }

        onFinished: exitCode => Qt.quit()
    }
}
```

---

## QmlTui Image

Raster image and sprite-sheet rendering for terminals via **Kitty graphics**, **Sixel**, **Unicode HalfBlock**, **Braille**, or **ASCII** fallback—kept as a standalone add-on so core `QmlTui` stays strictly `Qt6::Core` + `Qt6::Qml` with zero `Qt6::Gui` dependency.

- **Repository**: [`qmltui/image`](https://github.com/qmltui/image) ([Overview](https://github.com/qmltui/image/blob/main/docs/index.md) · [`Image`](https://github.com/qmltui/image/blob/main/docs/image.md) · [`AnimatedSprite`](https://github.com/qmltui/image/blob/main/docs/animatedsprite.md) · [`ImageProvider`](https://github.com/qmltui/image/blob/main/docs/imageprovider.md))
- **Import / Target**: `import QmlTui.Image` · `QmlTui::Image` (`DEPENDENCIES TARGET QmlTuiImage`)
- **Examples**: [`examples/hello_image/`](https://github.com/qmltui/image/tree/main/examples/hello_image) (`image_hello`), [`examples/live_image/`](https://github.com/qmltui/image/tree/main/examples/live_image) (`qmltui_live_image_demo`)
- **Used in showcase**: [`file_manager`](https://github.com/qmltui/apps/tree/main/apps/file_manager) (image, SVG, and PDF previews) and [`qtape`](https://github.com/qmltui/apps/tree/main/apps/qtape) (album art display)
- **Dependencies**: Qt 6.8+ (`Qt6::Core`, `Qt6::Qml`, `Qt6::Gui`, `Qt6::Network`) and `QmlTui::Core`

### Key Types

- **`Image`**: Renders `source` (`file:`, `qrc:`, `http(s):`, or `image://` providers) or an in-memory `QImage` (`image` property) with `renderMode` (`Auto`, `Kitty`, `Sixel`, `HalfBlock`, `Braille`, `ASCII`), `fillMode` (`Stretch`, `PreserveAspectFit`, `PreserveAspectCrop`, `Tile`, `Pad`), `sourceClipRect`, `smooth`, `alignment`, `retainWhileLoading`, and `renderSize`.
- **`AnimatedSprite`**: Frame-grid sprite-sheet player inheriting `Image`, stepped deterministically on `qmltui::ClockTimer` (`Runner` virtual clock compatible) with `frameCount`, `frameRate` / `frameDuration`, `loops`, `reverse`, `finishBehavior`, `pause()`, `resume()`, and `advance()`.
- **`qmltui::ImageProvider` & `qmltui::AsyncImageProvider`** (`<QmlTui/Image/ImageProvider.h>`): Register custom `image://<id>/...` providers on a `QQmlEngine` to serve synchronous or background-thread `QImage` frames without touching disk.

### Quick Example

```qml no-playground
pragma ComponentBehavior: Bound

import QtQml
import QmlTui
import QmlTui.Image

Terminal {
    id: root

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            Qt.quit();
            event.accepted = true;
        }
    }

    Image {
        anchors.fill: parent
        source: "qrc:/assets/cover.png"
        fillMode: Image.PreserveAspectFit
        renderMode: Image.Auto
    }
}
```

---

## QmlTui TVision

Borland Turbo Vision-inspired **Multi-Document Interface (MDI)** desktop windowing, pull-down menus, tilde-mnemonics (`~F~ile`), 3D beveled buttons, modal dialogs, built-in and custom palettes, and custom `TextGridBuffer` primitives built natively on QmlTui's retained-mode scene graph.

- **Repository**: [`qmltui/tvision`](https://github.com/qmltui/tvision) ([Overview](https://github.com/qmltui/tvision/blob/main/docs/index.md) · [Custom Themes](https://github.com/qmltui/tvision/blob/main/docs/themes.md) · [API Reference](https://github.com/qmltui/tvision/blob/main/docs/reference.md))
- **Import / Target**: `import QmlTui.TVision` · `QmlTui::TVision` (`DEPENDENCIES TARGET QmlTuiTVision`)
- **Example**: [`examples/hello_tvision/`](https://github.com/qmltui/tvision/tree/main/examples/hello_tvision) (`tvision_hello`)
- **Used in showcase**: [`turbo_hex`](https://github.com/qmltui/apps/tree/main/apps/turbo_hex) (multi-window hex & binary inspector)
- **Dependencies**: None beyond Qt 6.8+ (`Qt6::Core`, `Qt6::Qml`), `QmlTui::Core`, and `QmlTui::Controls`

### Key Types

- **MDI workspace & chrome**: `TvDesktop` (overlapping `TvWindow` management, z-order activation, `1..9` numbering, `Tile`, `Cascade`, `F5` zoom, `F6` cycling), `TvWindow` (draggable, resizable, zoomable, closable window with `Ctrl+F5` keyboard move/resize), `TvMenuBar`, `TvMenu`, `TvStatusLine`, `TvDialog`, and `TvButton`.
- **Theming & mnemonics**: `TvPalette` with four built-in themes (`BorlandBlueTheme`, `TurboCyanTheme`, `DarkDosTheme`, `MonochromeTheme`), `TvTheme` singleton (supports declarative QML themes, dynamic JS/JSON theme maps, and per-window/per-dialog `palette` overrides), and `TvMnemonic`.
- **C++ primitives**: `TvDesktopSurface` (single-pass stippled desktop fill), `TvDropShadow` (translucent cell-darkening shadow preserving underlying glyphs), and `TvDragHandle`.

### Quick Example

```qml no-playground
pragma ComponentBehavior: Bound

import QtQml
import QmlTui
import QmlTui.TVision

Terminal {
    id: root

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            Qt.quit();
            event.accepted = true;
        }
    }

    TvMenuBar {
        id: menuBar
        width: root.width
        rightStatusText: "QmlTui.TVision · " + TvTheme.schemeTitle
        menus: [
            {
                title: "~F~ile",
                items: [
                    { text: "E~x~it", shortcut: "Q", action: "quit" }
                ]
            },
            {
                title: "~W~indow",
                items: [
                    { text: "~T~ile", shortcut: "", action: "tile" },
                    { text: "C~a~scade", shortcut: "", action: "cascade" }
                ]
            }
        ]
        onActionTriggered: actionId => {
            if (actionId === "tile")
                desktop.tile();
            else if (actionId === "cascade")
                desktop.cascade();
            else if (actionId === "quit")
                Qt.quit();
        }
    }

    TvDesktop {
        id: desktop
        y: 1
        width: root.width
        height: Math.max(1, root.height - 1)

        TvWindow {
            title: "Welcome"
            windowId: "1"
            x: 2
            y: 1
            width: 44
            height: 10

            Text {
                anchors.centerIn: parent
                text: "Hello from QmlTui.TVision!"
            }
        }
    }
}
```

---

## Building Your Own Add-on

You can package your own reusable QML and C++ modules on top of `QmlTui::Core` (and optionally `QmlTui::Controls`) using the same structure as the official add-ons:

1. **Expose custom C++ items and models** with `QML_ELEMENT`, `qmltui::Item`, and `TextGridBuffer` — see [Custom C++ Items](guides/custom-items.md) and [Models in QmlTui Views](guides/models.md).
2. **Package as a QML module** with `qt_add_qml_module()` and export a CMake config package (or support `FetchContent` directly) — see [Build Configuration and Installation](build-configuration.md).
3. **Verify rendered output headlessly** with `QmlTui::Runner` in CTest — see [Testing and Recording with Runner](guides/testing.md).
