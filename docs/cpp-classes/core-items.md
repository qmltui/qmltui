# Installed Core and Controls Headers

In addition to [`Item`](item.md), [`Rectangle`](rectangle.md), [`Text`](text.md), and [`MouseArea`](mousearea.md), QmlTui installs public C++ headers for all built-in Core visual items (`QmlTui::Core`) and C++-backed Controls (`QmlTui::Controls`).

## Installed `QmlTui/Core/Items` Headers

Every Core visual item header below is installed under `<QmlTui/Core/Items/...>` and exported by `QmlTui::Core`:

| Header | Class | QML Type Reference |
| :--- | :--- | :--- |
| `<QmlTui/Core/Items/Anchors.h>`, `<QmlTui/Core/Items/AnchorLine.h>` | `qmltui::Anchors`, `qmltui::AnchorLine` | [Anchors](../qml-types/anchors.md), [AnchorLine](../qml-types/anchorline.md) |
| `<QmlTui/Core/Items/Border.h>` | `qmltui::Border` | [Border](../qml-types/border.md) |
| `<QmlTui/Core/Items/Gradient.h>`, `<QmlTui/Core/Items/GradientStop.h>` | `qmltui::Gradient`, `qmltui::GradientStop` | [Gradient](../qml-types/gradient.md), [GradientStop](../qml-types/gradientstop.md) |
| `<QmlTui/Core/Items/Row.h>`, `<QmlTui/Core/Items/Column.h>`, `<QmlTui/Core/Items/LinearLayout.h>`, `<QmlTui/Core/Items/GridLayout.h>`, `<QmlTui/Core/Items/StackLayout.h>`, `<QmlTui/Core/Items/Layout.h>` | `Row`, `Column`, `RowLayout`, `ColumnLayout`, `GridLayout`, `StackLayout`, `Layout` | [Row](../qml-types/row.md), [Column](../qml-types/column.md), [GridLayout](../qml-types/gridlayout.md), [StackLayout](../qml-types/stacklayout.md) |
| `<QmlTui/Core/Items/FocusScope.h>`, `<QmlTui/Core/Items/Popup.h>` | `qmltui::FocusScope`, `qmltui::Popup` | [FocusScope](../qml-types/focusscope.md), [Popup](../qml-types/popup.md) |
| `<QmlTui/Core/Items/TextInput.h>`, `<QmlTui/Core/Items/TextArea.h>` | `qmltui::TextInput`, `qmltui::TextArea` | [TextInput](../qml-types/textinput.md), [TextArea](../qml-types/textarea.md) |
| `<QmlTui/Core/Items/ScrollView.h>`, `<QmlTui/Core/Items/ListView.h>`, `<QmlTui/Core/Items/GridView.h>`, `<QmlTui/Core/Items/TableView.h>`, `<QmlTui/Core/Items/TreeView.h>` | `ScrollView`, `ListView`, `GridView`, `TableView`, `TreeView` | [ListView](../qml-types/listview.md), [TableView](../qml-types/tableview.md), [TreeView](../qml-types/treeview.md) |
| `<QmlTui/Core/Items/Canvas.h>` | `qmltui::Canvas`, `CanvasShape`, `CanvasRectangle`, `Circle`, `Line`, `Point`, `Polygon` | [Canvas](../qml-types/canvas.md) |
| `<QmlTui/Core/Items/Loader.h>`, `<QmlTui/Core/Items/Repeater.h>` | `qmltui::Loader`, `qmltui::Repeater` | [Loader](../qml-types/loader.md), [Repeater](../qml-types/repeater.md) |
| `<QmlTui/Core/Items/Scrollback.h>` | `qmltui::Scrollback` | [Scrollback](../qml-types/scrollback.md) |

## Additional Installed Headers (`Core/Engine`, `Core/Primitives`, `Controls`)

The following QML-backing and utility headers are also installed as part of the public header set (verified at configure time by `cmake/QmlTuiPublicHeaders.cmake`):

| Header | Target | Purpose |
| :--- | :--- | :--- |
| `<QmlTui/Core/Engine/Animation.h>`, `<QmlTui/Core/Engine/ClockTimer.h>`, `<QmlTui/Core/Engine/State.h>`, `<QmlTui/Core/Engine/StateGroup.h>`, `<QmlTui/Core/Engine/Transition.h>` | `QmlTui::Core` | QML-backing C++ types for declarative animations, virtual-clock-aware timers (`ClockTimer`), and state machines. |
| `<QmlTui/Core/Engine/Clipboard.h>`, `<QmlTui/Core/Engine/Keys.h>` | `QmlTui::Core` | QML-backing C++ types for the `Clipboard` singleton and `Keys` attached object. |
| `<QmlTui/Core/Primitives/QmlTuiGlobal.h>`, `<QmlTui/Core/Primitives/QmlTuiExport.h>` | `QmlTui::Core` | `QmlTui` QML singleton helpers (`span`, `color`, `rgba`, `ansi`) and shared/static symbol export macros. |
| `<QmlTui/Controls/Sparkline.h>`, `<QmlTui/Controls/TabBar.h>`, `<QmlTui/Controls/ToolTip.h>` | `QmlTui::Controls` | C++-backed controls (`qmltui::Sparkline`, `qmltui::TabBar`, `qmltui::ToolTip`). |
