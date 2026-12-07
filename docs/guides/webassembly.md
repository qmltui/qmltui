# Browser Demos (Qt for WebAssembly)

QmlTui targets native terminals on Linux, macOS, and Windows. It also includes an optional [Qt for WebAssembly](https://doc.qt.io/qt-6/wasm.html) backend (`WasmTerminalBackend`) developed primarily to host interactive browser demos and playgrounds inside [xterm.js](https://xtermjs.org/) without requiring visitors to compile a native binary. Your application's `main.cpp` and `.qml` files stay unchanged: when compiled under Emscripten, `createTerminalBackend()` selects `WasmTerminalBackend` instead of a POSIX TTY or Windows console backend.

> [!NOTE]
> **Intended scope & licensing**: WebAssembly is a secondary target meant for interactive demos and documentation playgrounds rather than production web applications—browser sandboxes restrict local files, PTYs, and native OS APIs, and `.wasm` bundles carry the full Qt runtime. In addition, open-source Qt for WebAssembly is distributed by The Qt Company under the **GPLv3** only (or a commercial Qt license) and links Qt statically, so linking QmlTui (`LGPL-3.0-only`) against open-source Qt for WebAssembly produces a combined binary governed by the GPLv3 (see [LICENSE.md](../../LICENSE.md)). Native desktop and embedded builds link Qt dynamically under `LGPL-3.0-only` and are unaffected.

## Prerequisites

| Requirement | Supported Version | Notes |
| :--- | :--- | :--- |
| [Qt for WebAssembly](https://doc.qt.io/qt-6/wasm.html) kit | 6.8+ `wasm_singlethread` | Installed via [Get and Install Qt](https://doc.qt.io/qt-6/get-and-install-qt.html) alongside a matching desktop host kit (`-DQT_HOST_PATH` if host Qt is system-wide) |
| Emscripten (`emsdk`) | Version required by your Qt 6 minor release (`3.1.56` for Qt 6.8, `4.0.7` for Qt 6.11, `5.0.5` for Qt 6.12) | See Qt's [Qt for WebAssembly](https://doc.qt.io/qt-6/wasm.html) docs for the exact Emscripten version paired with your Qt release |
| Python 3 | any | Optional local HTTP server (`python3 -m http.server`) |

Install and activate the Emscripten version paired with your Qt release (for example `3.1.56` for Qt 6.8, `4.0.7` for Qt 6.11, or `5.0.5` for Qt 6.12; see [Qt for WebAssembly](https://doc.qt.io/qt-6/wasm.html)):

```bash
git clone https://github.com/emscripten-core/emsdk ~/emsdk
~/emsdk/emsdk install 4.0.7 && ~/emsdk/emsdk activate 4.0.7
source ~/emsdk/emsdk_env.sh
```

Use Qt's **single-threaded** kit (`wasm_singlethread`), not `wasm_multithread`. Multi-threaded WebAssembly requires `SharedArrayBuffer` behind `Cross-Origin-Opener-Policy` and `Cross-Origin-Embedder-Policy` response headers that static hosts such as GitHub Pages cannot set, and QmlTui's rendering engine runs on a single thread.

## Building a Browser Demo

Both the QmlTui build tree and `find_package(QmlTui)` automatically include `cmake/QmlTuiWasm.cmake` when `EMSCRIPTEN` is true, providing `qmltui_wasm_app()`. In your `CMakeLists.txt`, call `qmltui_wasm_app(<target>)` in the same directory scope that creates `<target>`:

```cmake
set(app_qml_dependencies)
get_target_property(qmltui_imported QmlTui::Core IMPORTED)
if(NOT qmltui_imported)
    list(APPEND app_qml_dependencies
        DEPENDENCIES TARGET QmlTui::Core TARGET QmlTui::Controls
    )
endif()

qt_add_executable(my_app main.cpp)
qt_add_qml_module(my_app
    URI MyApp
    QML_FILES Main.qml
    ${app_qml_dependencies}
)
target_link_libraries(my_app PRIVATE Qt6::Core Qt6::Qml QmlTui::Core QmlTui::Controls)

if(COMMAND qmltui_wasm_app)
    qmltui_wasm_app(my_app)
endif()
```

Configure with your WebAssembly kit's `qt-cmake` wrapper and build (for example, using [`examples/helloworld/`](../../examples/helloworld/) against your local QmlTui checkout via `-DFETCHCONTENT_SOURCE_DIR_QMLTUI="$PWD"`, or omit that flag to fetch `qmltui/qmltui` from GitHub):

```bash
source ~/emsdk/emsdk_env.sh
~/Qt/6.11.1/wasm_singlethread/bin/qt-cmake -S examples/helloworld -B build-wasm -G Ninja \
  -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DFETCHCONTENT_SOURCE_DIR_QMLTUI="$PWD"
cmake --build build-wasm --parallel
python3 -m http.server -d build-wasm 8000
```

Open `http://localhost:8000/hello_qmltui.html` in a browser. Serve `.wasm` assets with Brotli or gzip compression when hosting demos online (both reduce download size by roughly 4x).

### `qmltui_wasm_app(<target> [OUTPUT_DIRECTORY <dir>])`

`qmltui_wasm_app()` configures `<target>` for terminal-in-browser execution in four steps:

1. **Disables Qt's GUI `<canvas>` shell**: Sets `NO_WASM_DEFAULT_FILES ON` on `<target>` so Qt omits its graphical `wasm_shell.html`, `qtloader.js`, and `qtlogo.svg`.
2. **Applies output directory and initial memory settings**:
   - `OUTPUT_DIRECTORY <dir>` (optional): sets `RUNTIME_OUTPUT_DIRECTORY` on `<target>` (defaulting to the target's existing `RUNTIME_OUTPUT_DIRECTORY` or `${CMAKE_CURRENT_BINARY_DIR}`, and copying `<target>.html` into `$<CONFIG>/` on multi-config generators).
   - `QMLTUI_WASM_INITIAL_MEMORY` (CMake cache string): when non-empty, sets `QT_WASM_INITIAL_MEMORY` on `<target>` (for example `-DQMLTUI_WASM_INITIAL_MEMORY=96MB`).
3. **Resolves target and module factory names**: Respects the target's `OUTPUT_NAME` property for `.html`/`.js` filenames and `QT_WASM_EXPORT_NAME` (or Qt's `<sanitized_target>_entry` convention) for the JavaScript module factory.
4. **Generates `<target>.html` alongside `<target>.js` and `<target>.wasm`**: Writes a ready-to-open `xterm.js` host page (which loads `xterm.js`, addons, and unstripped JetBrains Mono webfonts from `cdn.jsdelivr.net`; use [Embedding in a Custom Web Page](#embedding-in-a-custom-web-page) if you need offline or strict-CSP self-hosted assets) that:
   - Loads `xterm.js` (`scrollback: 1000` for `Terminal.Inline` history, `rescaleOverlappingGlyphs: true`), `@xterm/addon-fit`, `@xterm/addon-unicode-graphemes` (`15-graphemes`) so emoji and grapheme cluster widths match `UnicodeText`, and `@xterm/addon-webgl` (falling back to the DOM renderer when WebGL is unavailable).
   - Connects `qmltuiOnOutput`, `qmltuiFeedInput`, and `qmltuiResize`.
   - Replies to QmlTui's OSC 4/10/11 palette queries and forwards OSC 52 clipboard writes (`Clipboard.copy()`) to `navigator.clipboard.writeText()`.
   - Forwards repeatable `?arg=...` URL query parameters as `argc`/`argv` to `callMain(args)` (for example `my_app.html?arg=--help`).
   - Handles `Qt.quit()` (`onAbort` / `onExit`) by resetting the terminal and offering a restart action.

Do not pass `-sMODULARIZE`, `-sEXPORT_NAME`, `-sEXPORTED_RUNTIME_METHODS`, or `-sASYNCIFY` manually; Qt's WebAssembly finalizer sets the required modularization flags, and Asyncify is not needed.

When `EMSCRIPTEN` is active, QmlTui automatically defaults `QMLTUI_BUILD_EXAMPLES`, `QMLTUI_BUILD_TESTS`, `QMLTUI_BUILD_BENCHMARKS`, and `QMLTUI_ENABLE_RUNNER` to `OFF` (pass `-DQMLTUI_BUILD_EXAMPLES=ON` if configuring the root repository tree directly for Wasm). `QMLTUI_ENABLE_PRIVATE_QT` uses `Qt6::QmlPrivate` when the kit ships it (enabling `Behavior`) and falls back with a warning otherwise.

## Embedding in a Custom Web Page

If you embed `<target>.js` inside your own web application instead of using the generated `<target>.html`, wire `WasmTerminalBackend`'s three JavaScript hooks to an `xterm.js` instance:

| Direction | Hook | Payload |
| :--- | :--- | :--- |
| App to page | `Module.qmltuiOnOutput(bytes)` | `Uint8Array` copy of each ANSI output chunk. Pass raw bytes directly to `term.write(bytes)` so UTF-8 sequences split across chunks reassemble cleanly. |
| Page to app | `instance.qmltuiFeedInput(bytes)` | `Uint8Array` of input bytes delivered to `InputDecoder`. Encode `term.onData` strings with `TextEncoder` so NUL bytes (`Ctrl+Space`) survive intact. |
| Page to app | `instance.qmltuiResize(cols, rows)` | Stores viewport dimensions and emits `resized()`. Call once before `callMain()` so the initial frame renders at the right size. |

```mermaid
sequenceDiagram
    participant XTerm as xterm.js (Browser)
    participant Host as Host Page JS
    participant Wasm as WasmTerminalBackend (Qt / C++)

    Host->>Wasm: factory({ noInitialRun: true, qmltuiOnOutput, onExit, onAbort })
    Wasm-->>Host: Module instance
    Host->>Wasm: qmltuiResize(term.cols, term.rows)
    Host->>Wasm: callMain(args)
    Note over Host,Wasm: QCoreApplication::exec() throws "unwind"<br/>to yield back to the browser event loop

    loop Interactive session
        XTerm->>Host: onData / onBinary / onResize
        Host->>Wasm: qmltuiFeedInput(Uint8Array) / qmltuiResize(cols, rows)
        Wasm->>Host: Module.qmltuiOnOutput(Uint8Array)
        Host->>XTerm: term.write(bytes)
        opt OSC palette queries & clipboard
            XTerm->>Host: OSC 4/10/11 handler → reply
            Host->>Wasm: qmltuiFeedInput(OSC reply)
            XTerm->>Host: OSC 52 handler → navigator.clipboard.writeText()
        end
    end

    Wasm-->>Host: Qt.quit() triggers onAbort / onExit
    Host->>XTerm: term.reset()
```

Minimal initialization sequence for a target built as `my_app`:

```js
const factory = window.my_app_entry; // Qt names the factory <target>_entry
const instance = await factory({
  noInitialRun: true,
  qmltuiOnOutput: (bytes) => term.write(bytes),
  print: (t) => console.log(t),
  printErr: (t) => console.warn(t),
  onExit: () => onFinished(),
  onAbort: () => onFinished(),
});
instance.qmltuiResize(term.cols, term.rows);
term.onData((s) => instance.qmltuiFeedInput(new TextEncoder().encode(s)));
term.onBinary((s) => instance.qmltuiFeedInput(Uint8Array.from(s, (c) => c.charCodeAt(0))));
term.onResize(({ cols, rows }) => instance.qmltuiResize(cols, rows));
try {
  instance.callMain([]);
} catch (e) {
  if (e !== 'unwind') throw e;
}
```

### Startup, Shutdown, and Cell Widths

- **Grapheme widths must match**: `xterm.js` defaults to Unicode 6 width tables where many emoji occupy 1 column instead of 2. Load `@xterm/addon-unicode-graphemes` (`allowProposedApi: true`) and set `term.unicode.activeVersion = '15-graphemes'` so `xterm.js` matches QmlTui's `UnicodeText` grapheme segmentation.
- **Event-loop unwind on startup**: Qt for WebAssembly's `QCoreApplication::exec()` yields back to the browser event loop by throwing `"unwind"` while keeping the C++ stack live. Pass `noInitialRun: true` to the module factory, set initial terminal dimensions, and invoke `callMain([])` yourself.
- **Clean reset on `Qt.quit()`**: Without Asyncify, `Qt.quit()` terminates the WebAssembly instance via `onAbort`. Treat `onAbort` as normal application exit and call `term.reset()` on the `xterm.js` instance.
- **Environment defaults**: `WasmTerminalBackend` sets `TERM=xterm-256color` and `COLORTERM=truecolor` when unset and reports the session as interactive so capability negotiation runs normally against `xterm.js`.

## Browser Constraints

- **Sandbox limits**: Host OS facilities are unavailable inside the browser sandbox: `QProcess`, `/proc`, D-Bus, raw TCP/UDP sockets (use WebSockets or `QNetworkAccessManager` over Fetch/CORS), and the Unix [`QmlTui.PtyView`](https://github.com/qmltui/ptyview) addon. `QFile` reads Emscripten's virtual in-memory filesystem and embedded Qt resources (`qrc:/...`), not the visitor's local disk.
- **Clipboard reads (`OSC 52 ?`)**: The generated `qmltui_wasm_app()` host page bridges OSC 52 clipboard *writes* (`Clipboard.copy()`) to `navigator.clipboard.writeText()`, but does not answer OSC 52 clipboard *reads* (`?`). Consequently, `Clipboard.requestText()` and `TextInput`/`TextArea` `Ctrl+V` time out after 2 seconds in the default page; use native browser paste (which `xterm.js` delivers via bracketed paste) or wire an OSC 52 `?` reply in a custom host page.
- **Graphics protocols & Inline scrollback**: `xterm.js` in the generated page does not enable Kitty or Sixel graphics addons, so `QmlTui.Image` falls back to Unicode `HalfBlock` / `Braille` / `ASCII` rendering. `Terminal.Inline` + `Scrollback` works with the host page's `scrollback: 1000` line buffer.

## Troubleshooting

| Symptom | Cause and Fix |
| :--- | :--- |
| Configure error mentioning the Emscripten version | Your Qt kit pins a specific `emcc` version. Activate that exact version in `emsdk` and `source emsdk_env.sh`. |
| `-std=c99 not allowed with C++` while building `utf8proc` | `CMAKE_AUTOMOC` leaked into a C target. Avoid setting `CMAKE_AUTOMOC ON` globally before `FetchContent_MakeAvailable(QmlTui)`. |
| Blank terminal; console says `module "QmlTui" is not installed` | Static QML plugin was not linked. In `FetchContent` / `add_subdirectory` builds, verify `DEPENDENCIES TARGET QmlTui::Core` on `qt_add_qml_module()`; in `find_package(QmlTui)` builds, link `QmlTui::Core` (whose static interface links `QmlTuiCoreplugin`). |
| Blank terminal with no console error | `qmltuiOnOutput` was attached after calling the module factory, or `qmltuiResize` was not called before `callMain`. |
| Console logs `Terminating since we don't have asyncify` then `Aborted()` | Normal behavior when the app calls `Qt.quit()`. Handle `onAbort` in your host page and reset `xterm.js`. |
| Out of memory on startup | Pass `-DQMLTUI_WASM_INITIAL_MEMORY=96MB` at configure time (growth remains enabled). |
| Browser warns about `.wasm` MIME type | Configure your HTTP server to serve `.wasm` files as `application/wasm` for streaming compilation. |
