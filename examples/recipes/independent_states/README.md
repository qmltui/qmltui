# Independent States and Transitions

Shows how a `StateGroup` and per-item `Item.states` drive independent parts of a
screen at the same time: a connection status bar animates across `disconnected`,
`connecting`, and `connected` while `Tab` moves animated focus states between
two node cards.

Requires `QMLTUI_ENABLE_PRIVATE_QT=ON` for direct `PropertyChanges` assignment
syntax (`statusBar.border.color: ...`).

## Running

```bash
cmake --build build --target qmltui_independent_states_demo
./build/examples/recipes/independent_states/qmltui_independent_states_demo

ctest --test-dir build -R independent_states_scenario --output-on-failure
```

## Keyboard Controls

| Key | Action |
| :--- | :--- |
| `Tab` / `Shift+Tab` | Move focus between Primary and Secondary node cards |
| `C` | Connect or disconnect |
| `R` | Reset to the disconnected state |
| `Escape` | Cancel an in-progress connection, or quit when idle |
| `Q` | Quit |
