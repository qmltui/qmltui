# Testing and Recording with Runner

`qmltui::Runner` drives a QmlTui `Terminal` application headlessly for automated tests, interactive debugging, and Asciinema v2 `.cast` recordings. It feeds typed text and bracketed pastes through `InputDecoder`, dispatches named keys and mouse events directly into the input router, advances animations and timers on a virtual clock, asserts committed terminal frames (`TextGridBuffer`), and writes structured artifacts (`result.json`, `final.txt`, `failure.txt`).

When an executable links `QmlTui::Runner`, QML-created `Terminal` roots automatically install a startup hook. Normal interactive startup is unchanged unless you launch the binary through `qmltui-runner` or set `QMLTUI_RUNNER_*` environment variables. (If you construct `qmltui::Terminal` in C++ without QML, call `qmltui::Runner::startFromEnvironment(&engine, terminal)` after creating the root.)

> [!TIP]
> Building with AI coding agents? See [Agentic Development Loop with Runner](agentic-development.md) for a step-by-step build, capture, and verification workflow plus ready-to-copy `AGENTS.md` instructions and bundled skills.

## Write a JavaScript Scenario

A scenario script defines `function main(app)` in a `.js` file, or `export function main(app)` in an `.mjs` ES module (which can `import` shared helper modules using relative paths). Add `/** @param {Runner} app */` above `main` to enable IDE autocomplete and hover help:

```javascript
/** @param {Runner} app */
function main(app) {
    app.expectSnapshot("snapshots/initial.txt");

    app.press("Tab");
    app.typeText("api-gateway");
    app.press("Enter");

    app.expectText("Filter: api-gateway");
    app.expectStyle(2, 1, { foreground: "cyan", bold: true });

    app.advanceTime(250);
    app.captureText("after_filter.txt");
}
```

Every `app.*` method is synchronous and blocks inside a nested Qt event loop until the resulting terminal frame is committed. If a scenario returns from `main(app)` without failed assertions or uncaught errors, it passes and exits with code `0`.

### Simulate Keyboard, Clipboard, and Mouse Input

`typeText()` and `paste()` decode UTF-8 bytes through `InputDecoder`, while `press()` and mouse helpers inject normalized events directly into the input router (mouse clicks/drags/scrolls dispatch regardless of `Terminal.mouseReporting`, so `Terminal.Inline` apps expecting real-terminal clicks must still set `mouseReporting: true` explicitly). Every helper waits for the next committed frame:

| Operation | Example | Behavior |
| :--- | :--- | :--- |
| **Single key or shortcut** | `app.press("Enter")`<br>`app.press("c", ["Ctrl"])`<br>`app.press("Backtab")` | Sends a named key (`Enter`, `Escape`, `Tab`, `Backtab`, `Space`, `Backspace`, `Up`, `Down`, `Left`, `Right`, `Home`, `End`, `PageUp`, `PageDown`, `F1`..`F35`) or a single character with optional `["Shift", "Ctrl", "Alt", "Meta"]` modifiers. |
| **Typed text** | `app.typeText("hello 世界")` | Decodes UTF-8 characters into per-character key events and waits once for the committed frame. |
| **Bracketed paste** | `app.paste("line 1\nline 2")` | Delivers multi-line text as a single bracketed paste so `\n` and `\t` insert text instead of triggering `Return` or `Tab` navigation. |
| **Click rendered text** | `app.clickText("Apply")` | Finds the visible text match on screen, clicks its center cell, and waits for the committed frame. |
| **Coordinate mouse actions** | `app.click(10, 5)`<br>`app.doubleClick(10, 5)`<br>`app.drag(5, 5, 25, 5)`<br>`app.scroll(15, 10, 0, -1)` | Sends mouse press/release, double-click, button-motion drag, hover (`app.hover(x, y)`), or wheel scroll events (`deltaX`/`deltaY` in signed notches: `+1` up / `-1` down) at cell coordinates `(x, y)`. |
| **Viewport resize** | `app.resize(100, 30)` | Resizes the terminal viewport to `columns` × `rows` and waits for the reflowed frame. |

### Assert Committed Frames, Regions, and Styles

Visible-behavior tests should assert the committed terminal frame rather than internal QML properties:

- **Immediate frame text assertions**:
  - `app.expectText("Ready")` and `app.expectNoText("Error")` check the next committed frame for a substring.
  - `app.expectRegex("CPU:\\s+\\d+%")` checks the frame against a regular expression.
- **Asynchronous waits**:
  - `app.waitForText("Connected", 3000)` and `app.waitForRegex("DONE \\(\\d+ ms\\)", 3000)` observe committed frames until the text appears or the timeout expires.
- **Scoped region and item locators**:
  - `app.region(0, 0, 80, 3).expectText("Header")` restricts text checks, snapshots, and clicks to a cell rectangle `[x, y, width, height]`.
  - `app.item("sidebar").clickText("Logs")` and `app.item("sidebar").expectText("Logs")` scope operations to the viewport bounds of the visible QML item whose `objectName` is `"sidebar"`.
  - `app.itemTree()` (or `app.itemTree({ includeHidden: true })`) returns the live QML `Item` hierarchy with types, `objectName`s, absolute cell bounds, `focus`/`activeFocus`, and text summaries.
- **Cell style assertions**:
  - `app.expectStyle(2, 1, { character: "●", foreground: "green", bold: true })` checks the glyph, resolved `#RRGGBBAA` or named color (`"default"`, `"cyan"`, etc.), and SGR attributes (`bold`, `dim`, `italic`, `underline`, `reversed` / `reverse`, `blink`, `conceal`, `strikethrough`) at cell `(x, y)`. Unrecognized style property keys fail immediately.
- **Golden snapshots**:
  - `app.expectSnapshot("snapshots/initial.txt")` compares normalized UTF-8 frame text against a baseline file resolved relative to the scenario script.
  - `app.expectStyled("snapshots/initial_styled.txt")` compares both frame text and per-run `#RRGGBBAA` colors and SGR attributes. On mismatch, Runner writes `snapshots/<name>.actual.txt` and a unified `snapshots/<name>.diff` into the artifact directory.

### Step Animations and Timers with the Virtual Clock

When you run a scenario with `--clock virtual` (or `CLOCK VIRTUAL` in CMake), QmlTui freezes application time. `NumberAnimation`, `ColorAnimation`, `PropertyAnimation`, cursor blink, `ToolTip` delays, `AnimatedSprite`, and QML `Timer` items advance only when your script steps the clock:

```javascript
/** @param {Runner} app */
function main(app) {
    app.press("Space"); // starts a 300 ms NumberAnimation

    app.advanceTime(150);
    app.captureText("mid_animation.txt");

    app.advanceTime(150);
    app.expectText("Animation complete");
}
```

`app.advanceTime(durationMs)` (and `app.sleep(durationMs)` when running on the virtual clock) steps time in at most 16 ms increments, firing timers at their exact virtual deadlines without wall-clock delay or CI flakiness.

### Assert Inline Scrollback (`Terminal.Inline`)

In `Terminal.Inline` applications, completed output is committed above the live viewport through `Scrollback`. Use the scrollback methods to verify emitted history:

```javascript
/** @param {Runner} app */
function main(app) {
    const mark = app.scrollbackRowCount();

    app.typeText("build --release");
    app.press("Enter");

    app.expectScrollbackText("Build succeeded");
    app.expectScrollbackSnapshot("snapshots/build_log.txt", { fromRow: mark });
}
```

## Run Scenarios with the `qmltui-runner` CLI

The `qmltui-runner` command-line tool (built by default in top-level builds or when `-DQMLTUI_ENABLE_RUNNER=ON` is set, and also distributed as standalone Linux/macOS/Windows archives on [GitHub Releases](https://github.com/qmltui/qmltui/releases)) launches any `QmlTui::Runner`-linked executable, manages the activation handshake and timeouts, and verifies the resulting `result.json`.

> [!TIP]
> When running from a local build tree instead of an installed `PATH`, invoke `./build/tools/qmltui-runner/qmltui-runner` (in-repo) or `./build/_deps/qmltui-build/tools/qmltui-runner/qmltui-runner` (`FetchContent`; `./build/bin/qmltui-runner` if `CMAKE_RUNTIME_OUTPUT_DIRECTORY` is set).

### Common CLI Workflows

1. **Run a scenario script headlessly**:
   ```bash
   qmltui-runner --script test_smoke.js --artifacts ./run-artifacts -- ./build/my_app
   ```
   Anything after `--` is the target executable followed by its own command-line arguments. Pass a fresh or empty path to `--artifacts` on each run, or omit `--artifacts` so `qmltui-runner` creates an isolated temporary directory automatically.

2. **Run a one-line inline check (`--eval`)**:
   ```bash
   qmltui-runner --eval 'app.expectText("Welcome"); app.press("Enter"); app.expectText("Clicked!");' -- ./build/my_app
   ```

3. **Capture or sweep viewports without a script (`--capture-after-ms`, `--sweep`, `--ruler`, `--styled`)**:
   ```bash
   qmltui-runner --capture-after-ms 0 --columns 80 --rows 24 --artifacts ./capture-out -- ./build/my_app
   qmltui-runner --clock virtual --sweep --idle-ms 300 --ruler --styled --clean-artifacts --artifacts ./probe-out -- ./build/my_app
   ```
   - `--capture-after-ms 0` writes `capture.txt` and `capture_styled.txt`.
   - `--sweep` is shorthand for `--sizes 60x18,80x24,120x36`; it synthesizes an inline `EVAL` pass that resizes across all three viewports, writes `frame_<WxH>.txt` (plus `frame_<WxH>_styled.txt` with `--styled`), enforces zero idle repaints when `--idle-ms` is set, and fails with exit `1` if `dirtyDuringPaintTotal > 0`.
   - `--ruler` implies `--print` and adds 0-based `(x, y)` coordinate rulers to `stdout` only (saved artifact files stay plain un-ruled UTF-8). `--styled` alone only writes `*_styled.txt` artifacts—pair it with `--print` or `--ruler` to print `--- Styles ---` to `stdout`.
   - See [How Probe and Output Flags Compose](../cpp-classes/runner.md#how-probe-and-output-flags-compose) for exact flag compatibility and execution order.

4. **Watch a scenario run live in your terminal (`--live`)**:
   ```bash
   qmltui-runner --script test_smoke.js --live -- ./build/my_app
   ```

5. **Create or update snapshot baselines (`--update-snapshots`)**:
   ```bash
   qmltui-runner --script test_smoke.js --update-snapshots -- ./build/my_app
   ```
   Every `expectSnapshot()`, `expectStyled()`, `expectRegionSnapshot()`, and `expectScrollbackSnapshot()` call writes the current committed frame to its snapshot file and logs the updated path in `result.json`.

6. **Record an Asciinema v2 `.cast` file (`--record`)**:
   ```bash
   qmltui-runner --script test_record.js --clock virtual --record demo.cast --max-idle-ms 1500 --artifacts ./cast-out -- ./build/my_app
   ```
   Inside `test_record.js`, pace frames with `app.sleep(ms)` / `app.advanceTime(ms)`, freeze cast time across setup or live background churn with `app.pauseRecording()` / `app.resumeRecording()`, and add chapter markers with `app.marker("Chapter title")`. Pass `--max-idle-ms <ms>` (or `app.startRecording(path, { maxIdleMs })`) to cap inter-event idle gaps. Because `--clock virtual` uses synthetic timestamps, the generated `.cast` file is deterministic across runs.

7. **Drive an app interactively across turns and export a scenario (`session`)**:
   ```bash
   qmltui-runner session start --clock virtual --columns 80 --rows 24 -- ./build/my_app
   qmltui-runner session tree
   qmltui-runner session press Down
   qmltui-runner session click-text "Apply" --styled
   qmltui-runner session export -o tests/test_apply.js
   qmltui-runner session stop
   ```
   Each step returns the updated ruled frame (or compact row diffs with `--diff`, or silent success with `-q` / `--quiet`), `FrameStats`, and any new logs while keeping the app alive across recoverable errors. Set `QMLTUI_RUNNER_SESSION=<id>` to omit `--session` on repeated commands, check health and active recording state with `session status`, control mid-session `.cast` capture with `session record start [--max-idle-ms <ms>] | pause | resume | stop`, add `--live` to `session start` in one terminal to render frames live while driving from another terminal via `qmltui-runner s connect --no-frame`, attach a live viewer to any headless session with `qmltui-runner s watch [--fit]`, and pipe multi-step bursts in one call with `qmltui-runner s batch --quiet`. See [Interactive Sessions](../cpp-classes/runner.md#interactive-sessions-qmltui-runner-session) for all session verbs and `--interactive` stdio NDJSON mode.

### `qmltui-runner` Options Reference

Specify `--script`, `--eval`, `--capture-after-ms`, `--interactive`, probe options (`--sizes` / `--sweep` / `--idle-ms` / `--scrollback`), or `qmltui-runner session <verb>`:

| Option | Default | Description |
| :--- | :--- | :--- |
| `--script <path>` | None | Run a `.js`, `.mjs`, or Qt resource (`:/...`) scenario file. |
| `--eval <code>` | None | Evaluate an inline JavaScript snippet inside `function main(app)`. |
| `--capture-after-ms <ms>` | None | Wait `0..30000` ms (`0` = first committed frame), then write `capture.txt` and `capture_styled.txt`. |
| `--interactive` | Off | Run a persistent NDJSON command loop over `stdin`/`stdout` without a background session daemon (incompatible with `--live`, `--print`, `--ruler`, and probe modifiers). |
| `--sizes <list>` / `--sweep` | None | Sweep comma-separated `<cols>x<rows>` viewports (`--sweep` = `60x18,80x24,120x36`), writing `frame_<WxH>.txt` (incompatible with `--script`). |
| `--idle-ms <ms>` | None | Verify zero unscripted repaints across `1..30000` ms after capture (incompatible with `--script`). |
| `--columns <n>`, `--rows <n>` | `80`, `24` | Initial terminal viewport dimensions (`1..1000` cells). |
| `--clock <real\|virtual>` | `real` | Select wall-clock time (`real`) or synthetic stepped time (`virtual`). |
| `--artifacts <dir>` | Retained temp dir | Output directory for `result.json`, `final.txt`, `failure.txt`, and captures (must be new or empty unless `--clean-artifacts` is set). |
| `--clean-artifacts` | Off | Safely clear a prior Runner artifact directory (containing `result.json`) before running. |
| `--print`, `--ruler` | Off | Print `frameStats` and captured frames to `stdout` (`--ruler` adds 0-based `(x, y)` coordinate rulers). |
| `--styled` | Off | Include `--- styles` SGR run blocks in saved `*_styled.txt` artifacts (and on `stdout` when paired with `--print` or `--ruler`; works with `--script`). |
| `--scrollback` | Off | Synthesizes a probe pass that captures `Terminal.Inline` scrollback rows (incompatible with `--script`; prints scrollback to `stdout` when paired with `--print` or `--ruler`). |
| `--live` | Off | Forward live ANSI rendering to the terminal during the scenario. |
| `--update-snapshots` | Off | Rewrite snapshot files from the committed frames instead of failing on mismatch. |
| `--record <relative-path>` | None | Record terminal output as an asciicast v2 `.cast` file under the artifact directory (incompatible with `--live`). |
| `--max-idle-ms <ms>` | `0` (off) | Cap inter-event idle gaps written into the recorded `.cast` (`0` disabled, or `1..300000` ms; requires `--record`). |
| `--operation-timeout-ms <ms>` | `2000` | Per-operation timeout (`1..30000` ms). |
| `--timeout-ms <ms>` | `300000` | Overall scenario watchdog timeout (`1..300000` ms; CTest `qmltui_add_scenario()` defaults `SCENARIO_TIMEOUT_MS` to `30000`). |
| `--startup-timeout-ms <ms>` | `5000` | Deadline for the application to start and complete the Runner handshake (`1..300000` ms). |

`qmltui-runner` exits with `0` when the scenario passes, `1` when an assertion, script error, or probe `dirtyDuringPaintTotal > 0` check fails, and `2` on invalid CLI arguments, startup/handshake timeouts, or process crashes.

### Inspecting Artifacts

At the end of every run, `qmltui-runner` prints the artifact directory path to `stderr` and writes:

- `result.json`: Schema v1 summary containing `status` (`"passed"` or `"failed"`), `exitCode`, `clock`, `viewport`, `finalViewport`, `elapsedMs`, `virtualTimeMs`, `operations` trace, `frameStats`, and `artifacts` paths (including `artifacts.updatedSnapshots`).
- `final.txt`: Normalized text of the final committed frame on success.
- `failure.txt`: Normalized text of the last committed frame when a scenario fails.
- `snapshots/<name>.actual.txt` and `snapshots/<name>.diff`: Written when a snapshot assertion mismatches.

Example `result.json` excerpt emitted when a scenario fails (abbreviated; live runs also include `scenario`, `elapsedMs`, `virtualTimeMs`, `operations`, and `frameStats`):

```json
{
  "schemaVersion": 1,
  "status": "failed",
  "exitCode": 1,
  "mode": "script",
  "clock": "virtual",
  "viewport": { "columns": 80, "rows": 24 },
  "finalViewport": { "columns": 80, "rows": 24 },
  "message": "Expected frame to contain \"Status: Clicked!\"",
  "operation": {
    "index": 2,
    "name": "expectText",
    "status": "failed"
  },
  "artifacts": {
    "directory": "/tmp/qmltui-runner-XXXXXX",
    "result": "result.json",
    "captures": [],
    "updatedSnapshots": [],
    "casts": [],
    "finalFrame": "failure.txt"
  }
}
```

## CMake and CTest Integration

To run scenarios automatically in CTest, link `QmlTui::Runner` conditionally into your application target and register each scenario with `qmltui_add_scenario()`. You do not need a separate test executable.

### Register Scenarios in `CMakeLists.txt`

```cmake
include(CTest) # Enables BUILD_TESTING (and QMLTUI_ENABLE_RUNNER when using FetchContent)

set(app_qml_dependencies)
get_target_property(qmltui_imported QmlTui::Core IMPORTED)
if(NOT qmltui_imported)
    list(APPEND app_qml_dependencies
        DEPENDENCIES
            TARGET QmlTui::Core
            TARGET QmlTui::Controls
    )
endif()

qt_add_executable(my_app main.cpp)
qt_add_qml_module(my_app
    URI MyApp
    QML_FILES Main.qml
    ${app_qml_dependencies}
)
target_link_libraries(my_app PRIVATE Qt6::Core Qt6::Qml QmlTui::Core QmlTui::Controls)

if(BUILD_TESTING AND TARGET QmlTui::Runner)
    target_link_libraries(my_app PRIVATE QmlTui::Runner)

    # Enable IDE autocomplete (.qmltui/qmltui-runner.d.ts and jsconfig.json):
    qmltui_scenario_editor_support()

    # Register a headless CTest scenario:
    qmltui_add_scenario(
        NAME my_app_smoke
        TARGET my_app
        SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/test_smoke.js"
        COLUMNS 80
        ROWS 24
        CLOCK VIRTUAL
    )

    # Optional: register a deterministic demo asciicast recording (labeled 'Demo';
    # use CLOCK REAL only when capturing PtyView or real wall-clock worker timing):
    qmltui_add_scenario(
        NAME my_app_demo_cast
        TARGET my_app
        SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/test_record.js"
        COLUMNS 80
        ROWS 24
        CLOCK VIRTUAL
        RECORD my_demo.cast
    )
endif()
```

For production builds, configure CMake with `-DBUILD_TESTING=OFF` (and `-DQMLTUI_BUILD_TESTS=OFF -DQMLTUI_ENABLE_RUNNER=OFF` when building QmlTui from source) so `QmlTui::Runner` is not linked into the shipped executable.

### Run and Update Scenarios with CTest

Every test registered with `qmltui_add_scenario()` receives the `Runner` CTest label by default (or `Demo` when `RECORD` is set), and writes its artifacts to `<build>/RunnerArtifacts/<NAME>/` by default:

```bash
# Run all Runner scenarios in the build tree:
ctest --test-dir build -L Runner --output-on-failure

# Run a single scenario by name:
ctest --test-dir build -R "^my_app_smoke$" --output-on-failure

# Update golden snapshots for a scenario after an intentional UI change:
QMLTUI_RUNNER_UPDATE_SNAPSHOTS=1 ctest --test-dir build -R "^my_app_smoke$" --output-on-failure
```

See the [Runner Reference](../cpp-classes/runner.md) for the complete list of `app.*` methods, `qmltui_add_scenario()` parameters, `QMLTUI_RUNNER_*` environment variables, and C++ `qmltui::Runner` constructors.

![Gallery tour recorded demo](../assets/casts/gallery-tour.gif)
