---
title: MouseArea
kind: qml
import: QmlTui
since: "0.7"
inherits: Item
cpp: qmltui::MouseArea
category: input events
summary: An invisible cell rectangle that reacts to mouse clicks, drags, hover, and the wheel.
---

# MouseArea QML type

An invisible cell rectangle that reacts to mouse clicks, drags, hover, and the wheel. [More...](#detailed-description)

| | |
| :--- | :--- |
| **Import Statement** | `import QmlTui` |
| **Since** | QmlTui 0.7 |
| **Inherits** | [Item](item.md) |

## Properties

| Property | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `acceptedButtons` | `Qt::MouseButtons` | `Qt.LeftButton` | The buttons this area reacts to, e.g. `Qt.LeftButton \| Qt.RightButton`. A press with any other button is left unaccepted, so an ancestor area along the parent chain can take it. |
| `pressed` | `bool` | `false` | Read-only. True while an accepted button is held after pressing this area. Works on every terminal that reports clicks; unlike `containsMouse` it needs no motion reporting. The `pressed(event)` signal shares the name, as in Qt Quick: `onPressed` binds the signal, `area.pressed` reads the property. |
| `pressedButtons` | `Qt::MouseButtons` | `Qt.NoButton` | Read-only. The accepted buttons currently held. |
| `containsPress` | `bool` | `false` | Read-only. `pressed` while the pointer is still inside the area. Button-held motion is reported in the default mouse mode, so this follows a drag out of the area and back without `hoverEnabled` — the property to bind press feedback to. |
| `mouseX` | `int` | `0` | Read-only. The pointer's last reported column, relative to the area. |
| `mouseY` | `int` | `0` | Read-only. The pointer's last reported row, relative to the area. |
| `hoverEnabled` | `bool` | `false` | Whether the area tracks the pointer without a button held: it asks the terminal for any-motion reporting, updates `mouseX`/`mouseY` on movement, and drives `containsMouse`. The request takes effect only while [Terminal](terminal.md)`.mouseReporting` is true. |
| `containsMouse` | `bool` | `false` | Read-only. True while `hoverEnabled` is set and the pointer is over this area or one of its descendants; always false on a terminal that does not report motion, so treat hover as decoration, never as the only path to a feature. |
| `doubleClickInterval` | `int` | `400` | Maximum milliseconds between two clicks at the same cell with the same accepted button to emit `doubleClicked`, measured on QmlTui's process clock (deterministic under Runner `CLOCK VIRTUAL`). Set `<= 0` to disable double-click detection. |

## Signals

| Signal | Description |
| :--- | :--- |
| `pressed(MouseEvent event)` | An accepted button went down inside the area. The `pressed` property is already true and `event.accepted` starts `true`; setting `event.accepted = false` in a handler rolls back press state and lets an ancestor handle the press. |
| `released(MouseEvent event)` | The button came up. Delivered to the area that took the press even when the pointer has left it; `event.accepted` starts `true`, and setting `event.accepted = false` suppresses `clicked`. |
| `clicked(MouseEvent event)` | The button came up inside the area. Follows `released`. |
| `doubleClicked(MouseEvent event)` | Emitted on the second press at the same cell with the same accepted button within `doubleClickInterval` ms (on QmlTui's clock) when a handler is connected. `event.accepted` starts `true` and suppresses the matching release's `clicked(event)`; set `event.accepted = false` to allow `clicked(event)` as well. |
| `entered()` | Emitted when `containsMouse` becomes true. |
| `exited()` | Emitted when `containsMouse` becomes false, including when `hoverEnabled` is switched off or the area is hidden or disabled while hovered. |
| `wheel(MouseEvent event)` | The scroll wheel moved over the area; read `wheelDeltaY` (positive is up). Connecting a handler consumes the event; set `event.accepted = false` inside it to let a [ScrollView](scrollview.md) behind scroll anyway. With no handler connected the event passes through untouched. |

## Detailed Description

MouseArea makes a region of the cell grid clickable. Like every QmlTui item its
geometry is integer cells; `mouseX`/`mouseY` are cell coordinates relative to
the area. Event handlers receive a [MouseEvent](mouseevent.md) whose `button`
holds Qt values, so Qt Quick idioms carry over.

A press is delivered to the deepest area under the pointer whose
`acceptedButtons` include the pressed button; accepting it gives the area an
implicit grab, so the following motion and the release arrive here even when
the pointer leaves the area. `clicked` fires when the release lands inside —
press, drag out, and release elsewhere is a cancelled click, and
`containsPress` reflects exactly that for visual feedback. A press held when
the area becomes hidden or disabled, or when the terminal window loses focus,
ends immediately, because no release will be delivered.

Terminals differ in what they report. Clicks, button-held drags, and the wheel
work in the default mouse mode everywhere mouse reporting exists; `pressed`,
`containsPress`, and `wheel` rely only on those. Hover without a button needs
any-motion reporting, which the engine requests while any visible area sets
`hoverEnabled`; where the terminal does not support it, `containsMouse` simply
stays false. Every mouse feature is inert while `Terminal.mouseReporting` is
false, and keyboard access to the same actions is required regardless — a
terminal user may have no mouse at all.

### Differences from Qt Quick

Deliberately absent: `cursorShape` (there is no pointer to shape),
`pressAndHold` (planned; synthesize with a `Timer` for
now), `positionChanged` (bind to `mouseX`/`mouseY` changes), the `drag`
attached group (build drags from `pressed` plus `mouseX`/`mouseY`),
`propagateComposedEvents`/`preventStealing` (QmlTui's propagation is the plain
unaccepted-events-bubble model), and `scrollGestureEnabled` (no gestures).

### Example

<<< ../../examples/gallery/examples/MouseArea.qml{qml}

### Gallery Example

![MouseArea recorded demo](../assets/casts/components/mouse_area.gif)

See [`examples/gallery/examples/MouseArea.qml`](../../examples/gallery/examples/MouseArea.qml) (`./build/examples/gallery/qmltui_gallery --example MouseArea`).
