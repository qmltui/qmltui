# Performance and Benchmarks

QmlTui is built around a retained-mode item tree, a double-buffered 24-byte value-type [`Cell`](../cpp-classes/cell.md) grid, and demand-driven QML delegate virtualization on top of `QCoreApplication` (`Qt6::Core` + `Qt6::Qml` only — no `QtGui`, `QtQuick`, or display server).

At 60 Hz, a terminal frame has a **16,667 µs** budget. Across standard (`80×24`) and wide (`240×70`) terminals, QmlTui's layout, paint, and ANSI diff pass completes in **tens to a few hundred microseconds**, emits **0 bytes** on idle frames, and scrolls 100,000-row virtualized views in **13–41 µs** including ANSI diff encoding.

<!-- BENCHMARK:env_summary:start -->
> **Measured on**: Intel Core Ultra 9 185H (22 threads, 62.2 GiB RAM) · `Linux 7.3.6-1-cachyos (x86_64)` · GCC 16.2.1 (`Release`, `-O3 -DNDEBUG`) · Qt `6.12.1` · [full specs & reproduction](#test-environment-and-reproducing).
<!-- BENCHMARK:env_summary:end -->

## Summary Highlights

- **Headless startup & memory**: A minimal headless QmlTui app starts in **11.6 ms** wall time (**4.4 ms** in-process, **29.4 MiB** VmRSS, **57** mapped `.so` libraries) versus **31.8 ms** / **50.9 MiB** / **78** `.so` libraries for an equivalent offscreen Qt Quick app (**2.7× faster launch**, **42% less RAM**).
- **Sub-millisecond full-frame rendering**: Mutating scenes stay between **16.9 µs** and **166.6 µs** at `80×24` (≤ 1% of a 60 Hz frame) and **36.8 µs** to **308.2 µs** at `240×70` (16,800 cells, ≤ 1.9% of a 60 Hz frame), with **0 emitted bytes** on idle frames.
- **100k-row virtualized views**: Bound QmlTui views scroll in **13.7–30.2 µs** (`23.3–40.9 µs` with ANSI diffing) using the theoretical minimum **1.0 model read per newly visible row** (`4.0` for 4-column `GridView`)—**3.7×–15.9× faster** than Qt Quick Software, **9.8×–20.2× faster** than Qt Widgets, and faster than Qt Quick's CPU-only `polishItems() + sync()` floor on `ListView`, `GridView`, and `TreeView`.
- **1M-row multi-column `TableView` with zero delegate churn**: Scrolling a 4-column, 1,000,000-row table (direct or behind a descending `QSortFilterProxyModel`) stays flat at **66–89 µs** with **0 created / 0 destroyed** delegates.
- **High-throughput `Terminal.Inline` & `InputDecoder`**: `Scrollback.print()` commits **~300k–1.9M rows/s**, live inline prompt edits (`diffRelative`) take **4.7 µs** (`76 B`), and `InputDecoder` parses Kitty keyboard / SGR mouse streams at **165–300 MB/s** and 64 KiB pastes at **> 7 GB/s**.

---

## Headless Footprint: Startup, Process RSS, and Delegate Heap

Because `QmlTui::Core` links only `Qt6::Core`, `Qt6::Qml`, and `utf8proc`, terminal applications avoid loading `Qt6::Gui`, `Qt6::Quick`, scene-graph backends, font stacks, and platform windowing plugins.

![Headless Footprint: Startup, Process RSS, and Delegate Heap](../assets/benchmarks/footprint-compare.svg)

Measured across 15 independent subprocess launches (after 1 warm-cache run) of two standalone binaries—[`tests/Core/benchmark_startup_qmltui.cpp`](../../tests/Core/benchmark_startup_qmltui.cpp) and [`tests/Core/benchmark_startup_qtquick.cpp`](../../tests/Core/benchmark_startup_qtquick.cpp)—each booting its Qt application, loading an equivalent bordered `Rectangle` + `Text` QML scene, and committing the first frame:

<!-- BENCHMARK:startup:start -->
| Framework | Dependencies | Wall Startup (med / p95) | In-Process Init + QML + Frame | VmRSS | Peak VmHWM | Mapped `.so` |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: |
| **QmlTui** | `Qt6::Core`, `Qt6::Qml`, `QmlTui::Core` | **11.6 ms** / 13.8 ms | 4.4 ms (0.1 + 4.3 + 0.1) | **29.4 MiB** | 29.4 MiB | **57** |
| **QtQuick** | `Qt6::Core`, `Qt6::Gui`, `Qt6::Qml`, `Qt6::Quick` (Software) | 31.8 ms / 34.2 ms | 18.0 ms (0.7 + 16.8 + 0.5) | 50.9 MiB | 50.9 MiB | 78 |
<!-- BENCHMARK:startup:end -->

> [!NOTE]
> The two startup probes are compiled as **separate executables** so linking `Qt6::Gui` and `Qt6::Quick` never inflates QmlTui's dynamic loader time, `VmRSS`, or mapped shared-library count. In-process timing breaks down `(QApplication init + QML component load + first frame render)`.

### Per-Delegate Heap Memory

Measured via glibc `mallinfo2().uordblks` around an eager 2,000-row `Repeater` instantiating `Text { required property string display; text: display }` under `pragma ComponentBehavior: Bound` (after warming the QML type cache):

<!-- BENCHMARK:delegate_memory:start -->
| Framework | Allocated Heap / `Text` Delegate | Notes |
| :--- | ---: | :--- |
| **QmlTui** | **2,816 B** | `qmltui::Text` + bound QML binding (no `QQuickItemPrivate` or `QSGNode`) |
| QtQuick | 3,735 B | `QQuickText` + `QQuickTextPrivate` + `QTextLayout` |
| QtWidgets | 0 B | Shared `QStyledItemDelegate` flyweight painter (no per-row `QObject`) |
<!-- BENCHMARK:delegate_memory:end -->

Each terminal cell is a trivially copyable 24-byte [`Cell`](../cpp-classes/cell.md) storing UTF-8 grapheme clusters up to 11 bytes inline (covering all ASCII, CJK, combining accents, regional flags, and standard emoji with zero heap allocation; longer ZWJ clusters are interned in a bounded table capped at `Cell::MaxInternedGlyphs = 16384`). A full double-buffered `240×70` terminal grid occupies under **800 KiB** total.

---

## Rendering, Layout Reflow, Unicode, and ANSI Diffing

[`tests/Core/benchmark_render.cpp`](../../tests/Core/benchmark_render.cpp) paints representative scenes through the engine's `ItemPaintTraversal` into a [`TextGridBuffer`](../cpp-classes/textgridbuffer.md) and runs `TextGridBuffer::diff()` into a reusable byte buffer at both `80×24` (1,920 cells) and `240×70` (16,800 cells, 8.75× area). Every scenario runs twice: **idle** (`--strict` asserts zero emitted diff bytes) and **mutating** (200 measured frames after 10 warm-up frames).

![End-to-End Mutating Frame Time at 80x24 and 240x70](../assets/benchmarks/render-frame-budget.svg)

<!-- BENCHMARK:render:start -->
| Scene | Viewport | Idle Paint (µs) | Idle Diff (B) | Mutating Update (µs) | Mutating Paint (µs) | Mutating Diff (µs) | End-to-End Med / p95 (µs) | Diff Bytes |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Raw `TextGridBuffer` fill + diff | `80×24` | 11.1 | **0** | 0.0 | 10.3 | 13.6 | **23.9** / 29.4 | 2,116 B |
| Raw `TextGridBuffer` fill + diff | `240×70` | 92.1 | **0** | 0.0 | 90.6 | 115.3 | **206.0** / 230.0 | 17,318 B |
| Bordered `Rectangle` (color toggle) | `80×24` | 3.7 | **0** | 0.2 | 3.7 | 14.8 | **18.8** / 22.1 | 2,983 B |
| Bordered `Rectangle` (color toggle) | `240×70` | 22.5 | **0** | 0.2 | 22.4 | 114.8 | **137.7** / 159.4 | 19,975 B |
| 50 rich/ANSI `Text` rows (1 row edit) | `80×24` | 31.9 | **0** | 2.1 | 19.7 | 1.2 | **22.9** / 31.7 | 14 B |
| 50 rich/ANSI `Text` rows (1 row edit) | `240×70` | 76.2 | **0** | 2.4 | 38.9 | 7.4 | **49.1** / 76.6 | 14 B |
| 50 CJK / combining / ZWJ emoji rows | `80×24` | 13.5 | **0** | 1.4 | 14.3 | 1.2 | **16.9** / 19.8 | 14 B |
| 50 CJK / combining / ZWJ emoji rows | `240×70` | 25.9 | **0** | 1.8 | 27.6 | 7.3 | **36.8** / 43.4 | 14 B |
| `ColumnLayout` + `GridLayout` reflow | `80×24` | 6.9 | **0** | 3.6 | 14.2 | 13.0 | **31.5** / 40.1 | 2,424 B |
| `ColumnLayout` + `GridLayout` reflow | `240×70` | 15.5 | **0** | 3.8 | 21.9 | 73.5 | **100.9** / 112.7 | 7,845 B |
| `ListView` (10,000 rows, scroll 3) | `80×24` | 3.4 | **0** | 0.2 | 9.1 | 9.6 | **19.0** / 21.4 | 214 B |
| `ListView` (10,000 rows, scroll 3) | `240×70` | 9.1 | **0** | 0.2 | 19.4 | 74.6 | **95.0** / 103.5 | 598 B |
| `Sparkline` + Braille `Canvas` + `TableView` | `80×24` | 20.9 | **0** | 48.9 | 102.5 | 13.4 | **166.6** / 265.5 | 2,065 B |
| `Sparkline` + Braille `Canvas` + `TableView` | `240×70` | 53.7 | **0** | 50.2 | 204.9 | 50.5 | **308.2** / 393.8 | 2,317 B |
<!-- BENCHMARK:render:end -->

> [!TIP]
> **Conservative upper bound**: `benchmark_render` clears and repaints the full buffer on every frame. In production `Terminal.AltScreen` sessions, `AltScreenRenderer` also tracks dirty item damage rectangles and skips repainting unchanged subtrees when less than half of the viewport is dirty.

### Color-Depth SGR Encoding (`TrueColor` vs. `Indexed256` vs. `Basic16` vs. `Mono`)

`TextGridBuffer::diff()` quantizes cell colors on the fly according to the negotiated [`TerminalCapabilities`](../qml-types/terminalcapabilities.md) color depth. On a synthetic stress frame where every cell carries distinct RGB foreground/background colors and 25% of rows mutate per frame:

<!-- BENCHMARK:color_depth:start -->
| Color Depth | Viewport | Diff Median (µs) | Diff p95 (µs) | Emitted ANSI Bytes |
| :--- | ---: | ---: | ---: | ---: |
| `TrueColor` | `80×24` | **27.0** | 29.4 | 15,820 B |
| `Indexed256` | `80×24` | **21.0** | 22.9 | 4,418 B |
| `Basic16` | `80×24` | **13.7** | 15.3 | 1,521 B |
| `Mono` | `80×24` | **5.6** | 6.4 | 1,063 B |
| `TrueColor` | `240×70` | **243.7** | 278.9 | 142,112 B |
| `Indexed256` | `240×70` | **182.1** | 197.3 | 39,206 B |
| `Basic16` | `240×70` | **115.0** | 125.8 | 13,305 B |
| `Mono` | `240×70` | **49.4** | 53.9 | 9,307 B |
<!-- BENCHMARK:color_depth:end -->

Lowering color depth (for example over slow SSH links via `QMLTUI_COLOR_DEPTH=256` or `16`) shrinks SGR wire output by **72%–91%** while cutting diff encoding CPU time by **25%–53%**.

---

## Virtualized Views: QmlTui vs. Qt Quick vs. Qt Widgets

[`tests/Core/benchmark_view_compare.cpp`](../../tests/Core/benchmark_view_compare.cpp) benchmarks `ListView`, `GridView`, `TableView`, and `TreeView` across **QmlTui**, **Qt Quick**, and **Qt Widgets** over the exact same **100,000-row** C++ `QAbstractListModel` (`CountModel`, single `display` role) and equivalent 24-row viewport capacity (`80×24` cells in QmlTui; `640×480` px with `20 px` row height in Qt Quick and Qt Widgets; 4×24 = 96 cells for `GridView`).

![1-Row Scroll Latency Comparison: QmlTui vs Qt Quick vs Qt Widgets](../assets/benchmarks/view-scroll-compare.svg)

### How Phases Map Fairly Across Frameworks

- **`Scroll Sync` / `Change Sync`**: CPU-side model queries, delegate recycling, binding evaluation, and scene-graph sync:
  - *QmlTui*: `ItemPaintTraversal::layoutSubtree()`.
  - *Qt Quick*: `QQuickRenderControl::polishItems()` + `sync()`—the **exact CPU floor Qt Quick pays even when rendering on a hardware GPU via RHI**.
  - *Qt Widgets*: `QScrollBar::setValue()` / `model.touch()` + `visualRect()`.
- **`Scroll Total` / `Change Total`**: Adds painting into the target frame buffer (`TextGridBuffer` for QmlTui; 640×480 `QImage` via `QSGSoftwareRenderer` for Qt Quick and `viewport()->render()` for Qt Widgets; partial dirty `QRegion` on `dataChanged` for Qt Widgets).
- **`Scroll + Diff`** *(QmlTui)*: Adds `TextGridBuffer::diff()` into TrueColor ANSI bytes on top of layout + paint, showing the full terminal-ready CPU cost.

All step timings below are **medians** over 500 measured steps after per-view warm-up:

<!-- BENCHMARK:view_compare:start -->
| Framework | View | Mode | Delegates | Create (µs) | Scroll Sync (µs) | Scroll Total (µs) | Scroll + Diff (µs) | Change Total (µs) | Idle Paint (µs) | Reads/Step |
| :--- | :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **QmlTui** | `ListView` | `bound` | 26 | 199.6 | 2.7 | **13.7** | **23.3** | 11.7 | 3.1 | 1.0 |
| QtQuick | `ListView` | `default` | 28 | 983.2 | 32.5 | 110.2 | — | 11.1 | 2.0 | 1.0 |
| QtQuick | `ListView` | `reused` | 28 | 758.0 | 19.0 | 93.6 | — | 11.4 | 2.1 | 1.0 |
| QtWidgets | `ListView` | `styled` | 0 | 2,297.2 | 2.1 | 219.3 | — | 1,797.5 | 228.2 | 169.0 |
| **QmlTui** | `GridView` | `bound` | 100 | 869.0 | 8.4 | **30.2** | **40.9** | 22.5 | 13.9 | 4.0 |
| QtQuick | `GridView` | `default` | 109 | 1,810.2 | 112.0 | 522.1 | — | 15.7 | 7.5 | 4.0 |
| QtQuick | `GridView` | `reused` | 109 | 1,525.6 | 70.5 | 478.7 | — | 15.9 | 7.1 | 4.0 |
| QtWidgets | `GridView` | `styled` | 0 | 6,303.4 | 1.9 | 610.4 | — | 10.5 | 622.2 | 505.0 |
| **QmlTui** | `TableView` | `bound` | 24 | 507.9 | 8.6 | **25.1** | **34.4** | 21.2 | 8.1 | 1.0 |
| **QmlTui** | `TableView` | `builtin` | 0 | 139.0 | 0.4 | **20.8** | **30.1** | 22.5 | 11.6 | 46.0 |
| QtQuick | `TableView` | `reused` | 25 | 828.3 | 19.6 | 94.1 | — | 11.6 | 1.7 | 1.0 |
| QtWidgets | `TableView` | `styled` | 0 | 697.0 | 1.6 | 246.3 | — | 2.3 | 254.4 | 167.7 |
| **QmlTui** | `TreeView` | `bound` | 26 | 2,295.4 | 8.9 | **20.1** | **29.9** | 15.7 | 3.2 | 1.0 |
| **QmlTui** | `TreeView` | `builtin` | 0 | 1,448.6 | 0.2 | **14.1** | **23.8** | 13.5 | 4.7 | 6.0 |
| QtQuick | `TreeView` | `reused` | 25 | 18,037.6 | 21.1 | 94.3 | — | 14.1 | 1.3 | 1.0 |
| QtWidgets | `TreeView` | `styled` | 0 | 2,353.0 | 1.4 | 220.5 | — | 11.9 | 231.6 | 169.0 |
<!-- BENCHMARK:view_compare:end -->

**Key observations:**

1. **Creation (100k rows)**: QmlTui initializes all four views in **139–2,295 µs** (`bound` or `builtin`)—**1.6×–12.5× faster** than Qt Quick and **5.0×–11.5× faster** than Qt Widgets on `ListView`, `GridView`, and `TableView`.
2. **Scrolling**: QmlTui's `Scroll Total` (layout + paint) beats Qt Quick's **CPU-only `Scroll Sync`** on `ListView` (`13.7` vs. `19.0 µs`), `GridView` (`30.2` vs. `70.5 µs`), and `TreeView` (`14.1–20.1` vs. `21.1 µs`), and stays **3.7×–15.9× faster** end-to-end than Qt Quick Software (`9.8×–20.2×` faster than Qt Widgets). Even with full ANSI diffing included (`Scroll + Diff`), every view scrolls in **23–41 µs**.
3. **Minimal model traffic**: Bound delegates achieve the theoretical minimum **1.0 `data()` read per scroll step** (`4.0` for 4-column `GridView`).
4. **Honest tradeoffs**: On single-row `dataChanged`, Qt Widgets `QTableView` (`2.3 µs`) and Qt Quick (`11.1–15.9 µs`) repaint only the single mutated pixel rect, whereas `benchmark_view_compare` calls full `paintSubtree()` for QmlTui (`11.7–22.5 µs`). Under `ScrollPerPixel`, `QListView` incurs a `~1.8 ms` 100k-row invalidation penalty that QmlTui avoids completely.

### Hierarchical `TreeView` (100,500 Nodes Across 3 Depths)

Flat list models only test top-level `TreeView` rows. `benchmark_view_compare` therefore also runs a zero-allocation 3-level `QAbstractItemModel` (**500 groups × 20 subgroups × 9 leaves = 100,500 total nodes**), opens **25 groups and 100 subgroups** (**1,900 expanded visible rows** across depths 0–2), and measures collapsed initialization, branch collapse/expand toggling on Group 0, scrolling across mixed depths, and single-leaf `dataChanged`. Both QmlTui `bound` and Qt Quick `reused` render depth indentation and `▾`/`▸` branch markers:

<!-- BENCHMARK:tree_hierarchy:start -->
| Framework | Mode | Init Collapsed (µs) | Expand/Collapse Toggle (µs) | Scroll Sync (µs) | Scroll Total (µs) | Leaf `dataChanged` (µs) | Reads/Step |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| **QmlTui** | `bound` | 691.7 | **442.7** | 9.5 | **23.9** | 19.8 | 2.6 |
| **QmlTui** | `builtin` | 99.5 | **340.2** | 0.3 | **18.1** | 17.6 | 7.6 |
| QtQuick | `reused` | 3,423.3 | 1,084.3 | 37.2 | 190.4 | 18.7 | 1.0 |
| QtWidgets | `styled` | 714.2 | 326.8 | 1.8 | 317.7 | 17.2 | 169.0 |
<!-- BENCHMARK:tree_hierarchy:end -->

- **Built-in `TreeView` painter (`builtin`)** initializes a 100k-node collapsed tree in **~100 µs** (**34× faster** than Qt Quick), toggles a multi-level branch in **340 µs** (**3.2× faster** than Qt Quick, matching `QTreeView`), and scrolls in **18.1 µs** (**10.5× faster** than Qt Quick, **17.6× faster** than `QTreeView`).
- **Bound QML delegate (`bound`)** scrolls in **23.9 µs** (**8.0× faster** than Qt Quick) and toggles branches in **443 µs** (**2.4× faster** than Qt Quick).

---

## Scaling to 1,000,000 Rows (`TableView` + `QSortFilterProxyModel`)

[`tests/Core/benchmark_table_view.cpp`](../../tests/Core/benchmark_table_view.cpp) scales a 4-column `TableView` (96 materialized cell delegates in an `80×24` viewport) from **1,000** to **1,000,000** rows, with simple (`Text`) and composite (`Rectangle` + child `Text` + indicator) cell delegates, both directly on `QAbstractTableModel` and behind a descending `QSortFilterProxyModel`:

<!-- BENCHMARK:table_scale:start -->
| Rows | Delegate | `QSortFilterProxyModel` | Delegates | Single `dataChanged` (µs) | Broad `dataChanged` (Signal / Render µs) | Scroll 1 Row (µs) | Churn (Created / Destroyed) |
| ---: | :--- | :---: | ---: | ---: | ---: | ---: | :---: |
| 1,000 | `text` | no | 96 | 39.7 | 6.3 / 194.6 | **66.4** | **0 / 0** |
| 1,000 | `text` | yes | 96 | 48.1 | 119.4 / 190.8 | **72.2** | **0 / 0** |
| 1,000 | `complex` | no | 96 | 50.6 | 6.3 / 191.8 | **75.6** | **0 / 0** |
| 1,000 | `complex` | yes | 96 | 56.3 | 120.1 / 205.5 | **84.9** | **0 / 0** |
| 10,000 | `text` | no | 96 | 43.5 | 6.4 / 185.0 | **66.5** | **0 / 0** |
| 10,000 | `text` | yes | 96 | 50.4 | 1,096.2 / 201.5 | **74.0** | **0 / 0** |
| 10,000 | `complex` | no | 96 | 50.2 | 6.2 / 194.0 | **75.7** | **0 / 0** |
| 10,000 | `complex` | yes | 96 | 58.6 | 1,117.2 / 215.7 | **85.7** | **0 / 0** |
| 1,000,000 | `text` | no | 96 | 42.3 | 6.3 / 183.2 | **66.3** | **0 / 0** |
| 1,000,000 | `text` | yes | 96 | 53.4 | 117,914.7 / 431.1 | **80.4** | **0 / 0** |
| 1,000,000 | `complex` | no | 96 | 53.3 | 6.5 / 204.8 | **78.1** | **0 / 0** |
| 1,000,000 | `complex` | yes | 96 | 61.8 | 123,666.0 / 498.5 | **89.2** | **0 / 0** |
<!-- BENCHMARK:table_scale:end -->

- **O(1) viewport virtualization**: Single-row `dataChanged` (**40–62 µs**) and 1-row scrolling (**66–89 µs**) remain virtually flat from 1k to 1M rows, with **0 delegates created and 0 destroyed** after initial viewport fill.
- **Broad `dataChanged` with `QSortFilterProxyModel`**: On a direct model, emitting `dataChanged(0, rows - 1)` updates only the 96 visible cells (`~190–211 µs` even at 1M rows). Behind `QSortFilterProxyModel`, Qt's proxy re-evaluates all 1,000,000 rows during the signal (`~118–124 ms`), while QmlTui's render pass stays at **~0.43–0.50 ms**. Emit tight `dataChanged` row ranges when pairing large models with `QSortFilterProxyModel`.

---

## `Terminal.Inline`, `Scrollback`, and `InputDecoder` Throughput

[`tests/Core/benchmark_runtime.cpp`](../../tests/Core/benchmark_runtime.cpp) benchmarks streaming inline sessions (`Terminal.Inline` + [`Scrollback`](../qml-types/scrollback.md) through `TerminalEngine` and `InlineRenderer` into a counting `TerminalBackend`) and raw VT input parsing through [`InputDecoder`](../cpp-classes/inputdecoder.md):

### `Terminal.Inline` & `Scrollback` Streaming

<!-- BENCHMARK:inline_scrollback:start -->
| Scenario | Rows/Frame | Median (µs) | p95 (µs) | Throughput (rows/s) | Emitted ANSI |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `Scrollback.print(QString)` (1 row / frame) | 1 | **3.3** | 4.2 | 299,312 | 145 B |
| `Scrollback.print(QString)` (20-row burst / frame) | 20 | **10.4** | 14.2 | 1,922,522 | 1,131 B |
| `Scrollback.print(QList<Span>)` (20 styled rows / frame) | 20 | **54.2** | 60.9 | 368,684 | 2,241 B |
| Model-backed `Scrollback` delegate (`reuseItems: true`, 10 rows) | 10 | **44.6** | 51.4 | 224,301 | 929 B |
| Model-backed `Scrollback` delegate (`reuseItems: false`, 10 rows) | 10 | **146.4** | 165.9 | 68,292 | 929 B |
| Live `Terminal.Inline` prompt edit (`diffRelative`) | 1 | **4.7** | 5.2 | 213,904 | 76 B |
<!-- BENCHMARK:inline_scrollback:end -->

- Batching plain-text output via `Scrollback.print(QString)` reaches **~1.9M rows/sec** (`10.4 µs` per 20-row burst); styled `QList<Span>` batches reach **~369k rows/sec**.
- For model-backed `Scrollback` delegates, keeping the default `reuseItems: true` is **3.3× faster** than disabling reuse (`44.6 µs` vs. `146.4 µs` per 10-row batch).
- Updating a live bottom `TextInput` prompt redraws only the changed prompt cells via `diffRelative()` in **4.7 µs** (`76 B`).

### `InputDecoder` Parsing

<!-- BENCHMARK:input_decoder:start -->
| Workload | Payload | Median (µs) | p95 (µs) | Throughput |
| :--- | ---: | ---: | ---: | ---: |
| Mixed ASCII + UTF-8 text (1,000 chars) | 1,320 B | **14.7** | 15.1 | **85.4 MB/s** |
| Kitty keyboard protocol keys (1,000 events) | 9,883 B | **57.3** | 60.2 | **164.6 MB/s** |
| SGR mouse motion reports (1,000 events) | 11,505 B | **36.6** | 38.5 | **299.8 MB/s** |
| Bracketed paste block (64 KiB) | 65,604 B | **8.1** | 8.2 | **7,691.8 MB/s** |
<!-- BENCHMARK:input_decoder:end -->

Single keystrokes and mouse events decode in **~35–60 ns**, and 64 KiB bracketed pastes scan in **~8 µs**, keeping input handling invisible relative to frame budgets.

---

## Practical Performance Guide

### 1. Prefer `pragma ComponentBehavior: Bound` and `required property`

[`tests/Core/benchmark_view_phases.cpp`](../../tests/Core/benchmark_view_phases.cpp) compares delegate styles on the same 100,000-row model:

<!-- BENCHMARK:delegate_patterns:start -->
| View | Pattern | Delegates | Scroll Med (µs) | `dataChanged` Med (µs) | Reads/Step |
| :--- | :--- | ---: | ---: | ---: | ---: |
| `ListView` | `pragma ComponentBehavior: Bound` + `required property` | 26 | **14.0** | 12.1 | 1.0 |
| `ListView` | Unbound `Text` delegate (context properties) | 26 | **17.6** | 15.1 | 6.0 |
| `ListView` | Unbound `Rectangle { Text {} }` delegate | 26 | **17.5** | 15.3 | 6.0 |
| `ListView` | Unbound `required property var model` map | 26 | **21.3** | 18.1 | 6.0 |
| `ListView` | Bound `Text` building JS `QmlTui.span(...)` list | 26 | **18.0** | 16.0 | 1.0 |
| `TableView` | Built-in C++ painter (`columns`, no delegates) | 0 | **20.8** | 22.6 | 46.0 |
| `TableView` | Built-in C++ painter + C++ `QList<Span>` model | 0 | **21.8** | 23.4 | 46.0 |
| `TableView` | Built-in painter + JS `cellFormat` callback | 0 | **25.6** | 27.3 | 46.0 |
| `TableView` | Bound `Text` cell delegate | 24 | **25.1** | 21.2 | 1.0 |
<!-- BENCHMARK:delegate_patterns:end -->

When a QML file starts with `pragma ComponentBehavior: Bound` and its delegate declares explicit `required property` roles, QmlTui's `DelegateUtils` schema resolver caches property indexes once per component and skips unused standard roles and per-row `model` map construction—dropping model queries from **6 reads/step down to 1.0 read/step** and cutting scroll latency by **20%–35%** and heap usage per delegate by up to **4×** compared to `model.*` map delegates:

```qml
pragma ComponentBehavior: Bound
import QtQml
import QmlTui

ListView {
    width: 80
    height: 24
    model: 1000
    delegate: Text {
        required property int index
        text: "Row " + index
        color: ListView.isCurrentItem ? "cyan" : "default"
        bold: ListView.isCurrentItem
    }
}
```

### 2. Choose Built-in Painters for Dense Tables and Trees

- For text-focused `TableView` and `TreeView` screens, omit `delegate` and use `columns` descriptors + C++ `QList<Span>` roles (or `Qt::ForegroundRole` / `Qt::BackgroundRole` — see [Models in QmlTui Views](models.md)). Built-in painters create **0 delegate `QObject`s**, initialize fastest, and achieve the lowest scroll latency (`14–21 µs`).
- Reach for custom QML delegates when rows need interactive controls (`CheckBox`, `Button`, `MouseArea`) or multi-line structured layouts.

### 3. Audit Idle Repaints and Frame Budgets in Your Own App

Microbenchmarks measure framework ceilings; in real applications, accidental bindings or `markDirty()` calls inside `paint()` are the main cause of wasted CPU. Audit your own executable headlessly with [`qmltui-runner`](testing.md):

```sh
# Fail if any idle repaint occurs during 300 ms, and inspect frameStats:
./build/tools/qmltui-runner/qmltui-runner \
  --clock virtual --sweep --idle-ms 300 --ruler \
  -- ./build/path/to/my_app
```

Inside a Runner scenario script, assert zero idle frames and zero paint-time invalidations:

```js
const before = app.frameCount();
app.advanceTime(500);
if (app.frameCount() !== before) {
    throw new Error("Unexpected idle repaint");
}
const stats = app.frameStats();
if (stats.dirtyDuringPaintTotal !== 0) {
    throw new Error("Item marked dirty during paint()");
}
```

For live profiling of a running terminal app, set `QMLTUI_FRAME_STATS=1 QMLTUI_LOG_FILE=/tmp/qmltui-frames.log` to log per-frame paint, diff, and write timings plus emitted byte counts (see [Runtime Environment Variables](../build-configuration.md#runtime-environment-variables)).

---

## Test Environment and Reproducing

All tables and SVG charts on this page were generated directly from a Release (`-O3`) run on an idle machine:

<!-- BENCHMARK:specs:start -->
| Component | Specification |
| :--- | :--- |
| **Date / QmlTui** | 2026-11-29 · QmlTui `0.6.0` (`0b3950c`) |
| **CPU** | Intel(R) Core(TM) Ultra 9 185H (22 logical cores) |
| **Caches** | L1d: 544 KiB (14 instances), L1i: 896 KiB (14 instances), L2: 18 MiB (9 instances), L3: 24 MiB (1 instance) |
| **Memory** | 62.2 GiB (`65,269,912 KiB`) |
| **OS / Kernel** | `Linux 7.3.6-1-cachyos (x86_64)` |
| **Compiler / Flags** | `c++ (GCC) 16.2.1 20261122` (`Release`, `-O3 -DNDEBUG`) |
| **Qt Version** | Qt `6.12.1` (`QT_QPA_PLATFORM=offscreen` for Qt Quick / Qt Widgets comparisons) |
| **Cell Size** | `sizeof(qmltui::Cell) == 24 B` (trivially copyable, inline UTF-8 graphemes up to 11 B) |
<!-- BENCHMARK:specs:end -->

> [!NOTE]
> Timings vary ~5–15% across runs, CPU governors, and Qt versions; treat them as architectural orders of magnitude rather than portable CI thresholds.

### One-Command Reproduction

[`scripts/run_benchmarks.py`](../../scripts/run_benchmarks.py) configures and builds a dedicated Release tree (`build-bench/`), executes all benchmark binaries, captures host/toolchain metadata into JSON, and regenerates the SVG charts and tables in this document:

```sh
./scripts/run_benchmarks.py --configure --build \
  --output build-bench/benchmarks.json \
  --charts-dir docs/assets/benchmarks \
  --update-doc docs/guides/performance.md
```

To build and run individual benchmark executables manually (passing `Qt6::Gui`, `Qt6::Quick`, and `Qt6::Widgets` via `CMAKE_PREFIX_PATH` if installed outside system paths to enable the Qt Quick / Qt Widgets comparisons):

```sh
cmake -S . -B build-bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DQMLTUI_BUILD_TESTS=ON \
  -DQMLTUI_BUILD_EXAMPLES=OFF \
  -DQMLTUI_BUILD_BENCHMARKS=ON
cmake --build build-bench --target \
  benchmark_render benchmark_view_compare benchmark_table_view \
  benchmark_view_phases benchmark_runtime benchmark_startup_qmltui

# Fast smoke verification across all benchmark binaries:
ctest --test-dir build-bench -R '^test_benchmark_' --output-on-failure

# Full individual runs:
env QML_IMPORT_PATH=build-bench/qml build-bench/tests/Core/benchmark_render --strict --frames 200
env QT_QPA_PLATFORM=offscreen QML_IMPORT_PATH=build-bench/qml \
  build-bench/tests/Core/benchmark_view_compare --rows 100000 --steps 500
env QML_IMPORT_PATH=build-bench/qml build-bench/tests/Core/benchmark_table_view
env QML_IMPORT_PATH=build-bench/qml build-bench/tests/Core/benchmark_view_phases --rows 100000 --steps 500
env QML_IMPORT_PATH=build-bench/qml build-bench/tests/Core/benchmark_runtime --steps 200
```
