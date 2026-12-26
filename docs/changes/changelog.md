# Changes in 0.7.1

QmlTui 0.7.1 is a maintenance and hardening release focused on Core/Controls correctness, `Runner` and `qmltui-runner` CLI robustness, deterministic testing, and refreshed Gallery/recipe demos.

## Core Engine, Items, and Controls

- **Animation, `Behavior`, and item teardown fixes**:
  - Stop a previously running animation when `Behavior.animation` is replaced mid-flight, and clear `Behavior.animation` cleanly if the active animation is destroyed.
  - Unregister child `Item` instances from their parent in `Item::~Item()` before tearing down private state (`m_d`).
  - Fix `GridLayout` implicit size calculation for spanned items and `Text::setBackgroundColor(Color::transparent())` compositing.
- **Text editing and cursor rendering**:
  - Preserve contrast on colored/dark block cursors via reverse-video semantics in `TextCursorPainter` (`TextInput` and `TextArea`).
  - Add `TextArea.placeholderColor`, expand literal `\t` characters to `tabStopDistance`, support `Alt+Left`/`Alt+Right` word navigation and `Ctrl+E`, guard editing shortcuts under `readOnly: true`, and keep the cursor visible across viewport resizes.
- **Primitives, views, and Controls hardening**:
  - Prevent partial writes in `UnicodeText::encodeUtf8()` when returning `-1`, and flush incomplete 2-byte escape prefixes cleanly in `InputDecoder`.
  - Remove unconditional `setFocus(true)` from the `TreeView` constructor so applications control initial focus explicitly, and reset cleanly when an active `QAbstractItemModel` is destroyed.
  - Split wide glyphs cleanly and honor terminal-default ink in `Canvas` (`fillColor: "default"`, disabled `Dim`) and `ScrollView` scrollbars, and support `Color::defaultColor()` for `TableView.alternatingRowBackgroundColor` alongside `columnWidthProvider` implicit widths.
  - Resolve an `AbstractButton` binding loop on `availableHeight`, restore explicit `Panel` slot widths after shrinking and regrowing, map `Slider` clicks within padded tracks, detach removed `ButtonGroup` members properly, and preserve custom `ComboBox`/`SpinBox` backgrounds.

## Headless Testing (`Runner`) and `qmltui-runner` CLI

- **Stricter CLI parsing and session hardening**: Reject `=value` assignments on boolean flags, tighten per-verb flag validation, preserve `batch --quiet` compatibility with per-command `--json`, verify `reply.ok` on `export`/`status` (never clobbering existing files on failed `export`), give the session watchdog grace time so inner `wait-text` timeouts surface intact, and truncate ANSI output by grapheme display width via `utf8proc`.
- **JS scenario facade fixes**: Accept explicit trailing `undefined` optional arguments in `buildArguments()` and honor `--no-record` even when a command cleanly exits the application.

## Examples, Tests, CMake, and Documentation

- **Gallery and recipes**: Register all 42 Gallery examples as virtual-clock smoke tests (`gallery_<name>`) under `ctest -LE Demo`, add 5 previously missing component scenarios and demo casts (`anchors`, `color`, `gradient`, `keys`, `stack_layout`), refresh component recordings, and fix layout/interaction bugs across Gallery demos and recipes.
- **Deterministic test suite and sanitizer verification**: Migrate timing-sensitive tests (`test_controls_behaviour`, `test_terminal_queries`) to the virtual clock, eliminate all `QSKIP`s under `-DQMLTUI_ENABLE_PRIVATE_QT=OFF` in `test_states`, replace sleep-based waits with explicit synchronization, enforce `0/0` delegate churn in `benchmark_table_view`, and verify the full suite under ASan + UBSan + LeakSanitizer.
- **CMake, packaging, and docs**: Gate `test_installed_custom_item_consumer` on `QMLTUI_INSTALL`, drop unused plugin link targets in the Gallery build, tighten `check_docs.py` and `check-skills.py`, and reconcile `README.md`, `SECURITY.md`, `LICENSE.md`, API references, and bundled coding-agent skills.

# Changes in 0.7.0

QmlTui 0.7.0 is the first public release of QmlTui for Qt 6.8+ and C++17 across
Linux, macOS, and Windows Terminal.

## Engine, Controls, and Terminal Features

- **Core spine encapsulation and partial-damage rendering**: `Item`, `Terminal`, `Popup`, and `FocusScope` encapsulate internal state behind `d_ptr` (`ItemPrivate`, etc.), and `TerminalEngine` / `AltScreenRenderer` track localized damage rectangles with offscreen subtree culling to reduce per-frame repaint overhead.
- **Normalized QML APIs and `Bound` controls**: Built-in `QmlTui.Controls` components use `pragma ComponentBehavior: Bound` with consistent explicit color override behavior across focus and disabled states, hardened `State` / `PropertyChanges` lifetimes, and bounded glyph interning.
- **`TableView` horizontal column scrolling**: Added `firstVisibleColumn`, `visibleColumnCount`, `totalColumnCount`, `hasHiddenLeftColumns`, `hasHiddenRightColumns`, and `showScrollIndicators` to `TableView`, with automatic horizontal panning on Left/Right and horizontal/Shift+wheel navigation, resize clamping, and edge indicators on the header underline.
- **Dynamic viewport resizing and OSC 11 sync in `Terminal.Inline` mode**: `InlineRenderer` and `Runner::resize(columns, rows)` reflow `Terminal.Inline` sessions cleanly (content-sized up to `rows - 1`) and synchronize OSC 11/111 background colors after completing the initial `OSC 11;?` query, restoring the queried original background on shutdown or output disable.
- **Strikethrough and OSC 8 hyperlinks**: Added `strikethrough` (SGR 9/29, `<s>`/`<del>`, `Text.strikethrough`, `TextAttribute::Strikethrough`, and `Runner` style assertions) plus optional OSC 8 `link` support to `Span` and `HighlightRange`, while keeping inline Markdown out of `Text.AutoText`/`Text.RichText` so literal globs and logs are not mangled.
- **Standalone official add-on ecosystem**: Optional modules live in standalone repositories alongside core — [`qmltui/image`](https://github.com/qmltui/image), [`qmltui/ptyview`](https://github.com/qmltui/ptyview), [`qmltui/markdown`](https://github.com/qmltui/markdown), [`qmltui/charts`](https://github.com/qmltui/charts), [`qmltui/dock`](https://github.com/qmltui/dock), and [`qmltui/tvision`](https://github.com/qmltui/tvision). See [Official Add-on Modules](../addons.md).
- **Optional browser demo shell (`qmltui_wasm_app()`)**: Generates a standalone `xterm.js` host page (`<target>.html`) with `@xterm/addon-unicode-graphemes`, JetBrains Mono webfonts, WebGL rendering, OSC 4/10/11 color query replies, and OSC 52 clipboard bridging.
- **Python (`PySide6`) integration**: Added [`examples/recipes/pyside6/`](../../examples/recipes/pyside6/) and the [Python (PySide6) Guide](../guides/python-pyside6.md) demonstrating hosting QmlTui QML modules from Python `QAbstractTableModel` and `QSortFilterProxyModel` backends.
- **Rendering and layout performance**: Deferred `Text` wrap signal connections, pre-reserved hot-path buffers, and tightened paint clipping, with refreshed benchmark tables and SVG charts in the [Performance & Benchmarks](../guides/performance.md) guide.
- **Hardening and bug fixes**:
  - Settled newly dirtied descendant layouts in `Item::layoutSubtree()`.
  - Restricted Kitty graphics probing to terminals supporting Unicode virtual placements.
  - Guarded `TextInput`/`TextArea` mouse selection and cancelled stale pointer grabs.
  - Stripped bold, dimmed RGB backgrounds, and synced OSC 11 in modal `dimBackground`.
  - Fixed `FocusScope` cycling, `MouseArea` release handling, Backtab shortcuts, `ColorAnimation` endpoints, `Scrollback` width/layout accounting, `TableView` navigation clamping, `TreeView` clipping, and `DelegateChooser` wiring.

## Headless Testing (`Runner`) and Agentic Tooling

- **Multi-viewport probes and frame inspection in `qmltui-runner`**: Added `--sweep` (`60x18,80x24,120x36`), `--sizes <WxH,...>`, `--idle-ms <ms>` idle-repaint budget verification, `--ruler` 0-based `(x, y)` coordinate rulers, `--print`, `--styled`, `--scrollback`, and `--clean-artifacts`.
- **Interactive stateful sessions and live viewing**: Added persistent `qmltui-runner session` (`start [--live]`, `connect`/`shell`, `batch`, `watch [--fit]` with ANSI-safe cropping for smaller terminals, `status`, `tree`, `--diff`, `--quiet`, `QMLTUI_RUNNER_SESSION`, `export`, `stop`) and direct stdio `--interactive` NDJSON mode so humans and coding agents can drive running apps across turns and export verified flows to CTest scenarios.
- **Recording controls and scene-graph inspection**: Added `session record start|pause|resume|stop`, `app.pauseRecording()` / `app.resumeRecording()`, `--max-idle-ms` idle-gap clamping for `.cast` recordings, and `app.itemTree()` for live QML scene-graph inspection.
- **Windows session IPC & teardown fixes**: Eliminated Win32 `QLocalSocket` named-pipe races, isolated Win32 daemon handles, deferred session daemon queue dispatch off `QLocalSocket` callbacks, and fixed runner teardown/threading bugs.
- **Bundled portable coding-agent skills**: Added [`qmltui-qml`](../../.agents/skills/qmltui-qml/SKILL.md) and [`qmltui-dev-loop`](../../.agents/skills/qmltui-dev-loop/SKILL.md) for QML conventions and closed-loop frame verification.

## CMake Packaging, Deployment, and Documentation

- **Split export sets, `SOVERSION 0.7`, and `QMLTUI_INSTALL`**: `find_package(QmlTui 0.7)` configures `QT_QML_IMPORT_PATH` and `QML_IMPORT_PATH` automatically, isolates per-module `COMPONENTS` export sets, sets relative `$ORIGIN` / `@loader_path` `INSTALL_RPATH` entries and `SOVERSION 0.7`, exports `QmlTui::qmltui-runner`, hash-pins `utf8proc`, defaults `QMLTUI_INSTALL` to `ON` only for top-level builds, adds `QMLTUI_INSTALL_DOCDIR`, and exports `QmlTui_DOC_DIR` / `QmlTui_LICENSE_FILES`.
- **Relative `SCRIPT` path resolution**: `qmltui_add_scenario()` resolves relative `SCRIPT` paths against `CMAKE_CURRENT_SOURCE_DIR`.
- **Live `AltScreen` logging**: Stream `console.log()`, `qDebug()`, and QML warnings unbuffered during alternate-screen sessions with `QMLTUI_LOG_FILE=<path>` or `2> debug.log`.
- **Legal and REUSE compliance**: Added `MIT` and `Unicode-DFS-2015` license texts under `LICENSES/`, updated `REUSE.toml`, and aligned `utf8proc` attribution.
- **Guides and documentation**: Added the [Deployment and LGPL-3.0 Compliance](../guides/deployment.md) guide, [Performance & Benchmarks](../guides/performance.md) guide, [Official Add-on Modules](../addons.md) page, PySide6 and Qt Quick migration guides, and official Qt 6 documentation links.
