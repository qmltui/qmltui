---
title: QmlTui
kind: qml
import: QmlTui
since: "0.4"
inherits: 
cpp: qmltui::QmlTuiGlobal
category: core
summary: Global QmlTui engine singleton providing helper factory methods.
---

# QmlTui Singleton

Global QmlTui engine singleton providing helper factory methods. [More...](#detailed-description)

| | |
| :--- | :--- |
| **Import Statement** | `import QmlTui` |
| **Since** | QmlTui 0.4 |
| **Inherits** | none |
| **Instantiation** | Singleton, use by name |

## Properties

| Property | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `defaultColor` | `color` | `"default"` | Read-only. Holds the terminal's default foreground/background color (`Color::Default`). |
| `transparent` | `color` | `"transparent"` | Read-only. Holds the transparent color sentinel (`Color::Transparent`). |
| `invalidColor` | `color` | invalid (`!valid`) | Read-only. Holds the unset/invalid color sentinel (`Color::Invalid`) for clearing optional color overrides. |

## Methods

| Method | Description |
| :--- | :--- |
| `span span(string text)` | Creates a literal span with inherited style. |
| `span span(string text, QVariantMap options)` | Creates a span with explicit style overrides. |
| `color color(string value)` | Constructs a color value from a named color, hex string, or `"ansi:"` specification. |
| `color rgba(real red, real green, real blue, real alpha = 1.0)` | Constructs a color value from channel components in the 0.0 to 1.0 range. |
| `color ansi(int index)` | Constructs a color value for ANSI palette index `0` through `15`. |

## Detailed Description

`QmlTui.span(text)` creates a [span](span.md) with inherited style.
`QmlTui.span(text, options)` accepts `color`, `backgroundColor`, `bold`, `dim`,
`italic`, `underline`, `reversed`, `strikethrough`, and `link`. Colors accept
strings or QmlTui `color` values; attributes require booleans; `link` requires a
string (emitted as an OSC 8 hyperlink). Unknown options and invalid values emit
warnings and are ignored, leaving the corresponding overrides unset.

`QmlTui.color(value)` parses a color string, `QmlTui.rgba(red, green, blue, alpha = 1.0)`
constructs a color value directly from normalized channel floats (0.0 to 1.0),
`QmlTui.ansi(index)` constructs an ANSI palette color (`0` to `15`), and
`QmlTui.defaultColor`, `QmlTui.transparent`, and `QmlTui.invalidColor` provide
pre-constructed `color` sentinels without string parsing.

Use the returned spans in [Text.spans](text.md).

### Example

<<< ../../examples/gallery/examples/Color.qml{qml}

### Gallery Example

See [`examples/gallery/examples/Color.qml`](../../examples/gallery/examples/Color.qml) (`./build/examples/gallery/qmltui_gallery --example Color`).
