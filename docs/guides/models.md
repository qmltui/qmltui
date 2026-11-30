# Models in QmlTui Views

QmlTui views accept the same model kinds as [Qt QML](https://doc.qt.io/qt-6/qtqml-index.html) and [Qt Model/View](https://doc.qt.io/qt-6/model-view-programming.html): an integer count, a
JavaScript array or list of maps, [`ListModel`](https://doc.qt.io/qt-6/qml-qtqml-models-listmodel.html), and any C++ [`QAbstractItemModel`](https://doc.qt.io/qt-6/qabstractitemmodel.html)
(including `QStandardItemModel`, `QStringListModel`, [`QSortFilterProxyModel`](https://doc.qt.io/qt-6/qsortfilterproxymodel.html),
and custom list, table, or tree models).

## Quickstart: `ListView` and `TableView` in QML

For strict typing and the fastest delegate path, prefer
[`pragma ComponentBehavior: Bound`](https://doc.qt.io/qt-6/qtqml-documents-structure.html#componentbehavior)
and declare each model role as a `required property` on the delegate (unbound
context-property delegates are also supported):

```qml
pragma ComponentBehavior: Bound
import QtQml
import QtQml.Models
import QmlTui

Terminal {
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            Qt.quit();
            event.accepted = true;
        }
    }

    ListModel {
        id: servicesModel
        ListElement { service: "api-gateway"; status: "Running"; cpu: "12%" }
        ListElement { service: "auth-worker"; status: "Running"; cpu: "4%" }
        ListElement { service: "batch-indexer"; status: "Idle"; cpu: "0%" }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 2

        ListView {
            Layout.preferredWidth: 28
            Layout.fillHeight: true
            focus: true
            currentIndex: 0
            model: servicesModel
            delegate: Text {
                required property string service
                required property string status
                text: (ListView.isCurrentItem ? "▸ " : "  ") + service + " [" + status + "]"
                color: ListView.isCurrentItem ? "cyan" : "default"
                bold: ListView.isCurrentItem
            }
        }

        TableView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            showOuterBorder: true
            showColumnGrid: true
            model: servicesModel
            columns: [
                { title: "Service", role: "service", width: 16 },
                { title: "Status", role: "status", width: 10 },
                { title: "CPU", role: "cpu", width: 6 }
            ]
        }
    }
}
```

For C++ `QAbstractListModel`, `QAbstractTableModel`, and `QSortFilterProxyModel` implementations, see Qt's [Using C++ Models with Views](https://doc.qt.io/qt-6/qtquick-modelviewsdata-cppmodels.html) and [QAbstractTableModel Subclassing Reference](https://doc.qt.io/qt-6/qabstracttablemodel.html#subclassing), alongside the runnable QmlTui recipes in [`examples/recipes/table_view/`](../../examples/recipes/table_view/) (interactive column sorting and filtering) and [`examples/recipes/lazy_model/`](../../examples/recipes/lazy_model/) (on-demand hierarchical tree loading). For Python models via PySide6, see [Python and PySide6](python-pyside6.md).

## Support matrix

Everything below is exercised by `tests/Core/test_model_contracts.cpp` (the
view by model matrix), `tests/Core/test_tree_view.cpp`, and
`tests/Core/test_table_view_hardening.cpp`.

| Capability | ListView | GridView | Repeater | TableView | TreeView | Scrollback |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| Flat rows, named roles as delegate properties | yes | yes | yes | yes | yes | yes |
| Live updates (`dataChanged`, insert, remove, move, reset) | yes | yes | yes | yes | yes | append and reset only |
| Only the viewport's delegates exist (virtualized) | yes | yes | no, eager by contract | yes | yes | n/a, writes rows once |
| Model columns | column 0 | column 0 | column 0 | all, via `index(row, column)` | column 0 | column 0 |
| `headerData()` drives titles and alignment | n/a | n/a | n/a | yes, when `columns` is unset | n/a | n/a |
| Nested rows (tree models) | via `rootIndex` | via `rootIndex` | via `rootIndex` | top level only | yes | top level only |
| Lazy population (`canFetchMore` / `fetchMore`) | on scroll | on scroll | eagerly, all pages | on selection scroll | on expand | when caught up |
| Standard item roles (`ForegroundRole`, `CheckStateRole`, ...) | via `StandardItemDelegate` | via `StandardItemDelegate` | via `StandardItemDelegate` | built-in painter and `StandardItemDelegate` | built-in painter and `StandardItemDelegate` | as named values |

Every view also exposes the standard styling roles and item flags to
delegates under Widgets-style names; see "Standard item roles" below.

## Delegate properties and compatibility

All views accept ready inline components and components that become ready
asynchronously. Delegate creation preserves the component's lexical QML context,
including `pragma ComponentBehavior: Bound`. A delegate root that is not a
`QmlTui.Item`, or a component that enters the error state, is rejected with a QML
warning instead of being partially installed.

Every model row provides its roles to the delegate both as context properties and
as `required property` bindings. A C++ property of the delegate's root type
(`Text.text`, `Rectangle.color`, `Item.enabled`) is never overwritten by a model
role, so a role named `color` cannot clobber a `Text` delegate's color binding;
declare `required property string color` to receive it.

| Type | Standard delegate properties | `modelData` | QmlTui-specific behavior |
| --- | --- | --- | --- |
| `ListView` | `index`, `model`, named roles; attached `ListView.view` and `ListView.isCurrentItem` | Row value or role map | Cell-based scrolling and highlighting; `rootIndex` selects the level of a tree model |
| `GridView` | `index`, `model`, named roles | Row value or role map | Fixed `cellWidth` and `cellHeight`; only the viewport's cells are instantiated; `rootIndex` as ListView |
| `Repeater` | `index`, `model`, named roles | Row value or role map | Inserts delegates into its visual parent; `rootIndex` as ListView |
| `TableView.delegate` | `row`, `column`, `index`, `current`, `selected`, `model`, named roles | Cell text (JS array models) or cell role map (C++ models with `roleNames()`) | One delegate instance per cell |
| `TreeView` | `treeView`, `isTreeNode`, `row`, `column`, `current`, `selected`, `depth`, `expanded`, `hasChildren`, `model`, named roles | Node role map | Column 0 is the tree column |
| `Scrollback` | `index`, `model`, named roles | Row role map | Appends rendered rows; existing output is not rewritten |

`currentIndex`, `selectedRow`, and `currentColumn` use `-1` for no
current item where applicable. Model destruction clears the view safely. Model
replacement disconnects the old model before a new generation is observed.

## Showing one level of a tree model

`ListView`, `GridView`, and `Repeater` show a single level. Bound to a tree
model they show the top level and emit one warning:

```
qmltui::ListView: model has nested rows; this view shows one level.
Use TreeView, or set rootIndex to show a subtree.
```

Set `rootIndex` to show the children of one node instead, exactly like
`DelegateModel.rootIndex` in Qt Quick. The index is held persistently, so
inserts above it do not retarget the view:

<!-- check-docs: ignore -->
```qml no-playground
ListView {
    model: fileSystemModel
    rootIndex: fileSystemModel.index(2, 0) // children of the third top-level row
    delegate: Text { required property string display; text: display }
}
```

Use `TreeView` to show several levels at once.

## TableView columns from the model

With no `columns` descriptors and a C++ model, `TableView` takes its column
count from `columnCount()` and its titles from
`headerData(section, Qt::Horizontal)`. Width is shared evenly. A header row is
shown only when at least one section returns a string; the default
`headerData()` of `QAbstractItemModel` returns section numbers, which do not
count. `Qt::TextAlignmentRole` on a header section becomes the default
alignment for that column's cells. `headerDataChanged` repaints the header.

Explicit `columns` descriptors always win, and JavaScript array models keep the
historical default of five columns. When a column descriptor specifies `role` or
`key` (as in the `ListModel` quickstart above), `TableView` resolves that named
role from `roleNames()` on column `0` of the C++ model, or reads the matching
property from a JavaScript row map.

## Lazily populated models

Views call `canFetchMore()` and `fetchMore()` the way `QTreeView` and
`QListView` do:

- `ListView`, `GridView`, and `TableView` fetch when the materialized window,
  including overscan, reaches the end of the loaded rows, and keep fetching
  until the viewport is filled or the model has no more.
- `Repeater` instantiates every row, so it also loads every page up front.
- `TreeView` fetches a branch the first time it is expanded. A branch that
  reports `hasChildren()` while `rowCount()` is still zero shows an expander
  and fills in when `rowsInserted` arrives, which is the `QFileSystemModel`
  contract.
- `Scrollback` asks for the next page once it has written every loaded row.

A model that fetches asynchronously simply emits `rowsInserted` later; the view
resumes from there. See `examples/recipes/lazy_model/` for a directory tree
that loads on expansion and counts its fetches.

## TreeView state across model changes

For C++ models, expansion is keyed by `QPersistentModelIndex`, not by display
text. Renaming a node, inserting siblings above it, sorting through a proxy,
and moving rows keep it expanded and keep the current node current.
`dataChanged` updates the affected visible nodes in place without rebuilding
the tree or re-creating delegates, except when a node changes shape, such as a
leaf gaining children, or when an expanded branch is renamed, which changes
every descendant's path.

Two limits follow from Qt's own semantics. `modelReset` invalidates all
persistent indexes, so everything is collapsed after a reset. A
`QSortFilterProxyModel` invalidates the indexes of rows it filters out, so a
branch that is filtered away and later returns comes back collapsed.

## Standard item roles

Qt Widgets styles items through numeric roles that have no entry in
`roleNames()`: `Qt::ForegroundRole`, `Qt::BackgroundRole`,
`Qt::TextAlignmentRole`, `Qt::CheckStateRole`, `Qt::DecorationRole`, plus the
`Qt::ItemIsEnabled` and `Qt::ItemIsUserCheckable` flags. `QStyledItemDelegate`
paints them; Qt Quick views ignore them. QmlTui does what Widgets does.

For every C++ model row, views add these delegate properties when the model
has not claimed the name itself in `roleNames()`:

| Name | Value | Source |
| :--- | :--- | :--- |
| `foreground`, `background` | color string such as `#ff0000` or `red`, empty when unset | `ForegroundRole`, `BackgroundRole` as `QColor`, `QBrush`, or string |
| `textAlignment` | `left`, `center`, `right`, or empty | `TextAlignmentRole` |
| `checkState` | `Qt.Unchecked`, `Qt.PartiallyChecked`, `Qt.Checked`, or `-1` when the item has no check state | `CheckStateRole` |
| `decoration` | glyph string; images are dropped | `DecorationRole` when it is a string or character |
| `enabled`, `checkable` | booleans | `flags()` |
| `modelIndex` | the `QModelIndex`, for `setData()` calls from QML; present for all valid C++ model rows | the view |

A property is added when a delegate is created only if it carries a value:
a set color, an explicit alignment (including `Qt::AlignLeft`, which publishes
`"left"`), a check state, a glyph, a disabled or checkable item, or a valid
`modelIndex`. Rows without styling cost nothing extra. When a row's data
changes or a pooled delegate is rebound to another row, every name is
published, including cleared ones, so read them with a fallback
(`model.foreground || textColor`) rather than as required properties.

The `StandardItemDelegate` recipe in
`examples/recipes/standard_item_delegate/StandardItemDelegate.qml` renders
them: decoration glyph, `[x]`, `[ ]`, or `[-]` for checkable items, colored and
aligned text, dimmed text for disabled items, and reversed text for the current
row. Clicking the delegate with the mouse calls its `toggle()` method to write
`Qt::CheckStateRole` back through `setData()` (as does pressing `Space` when
the delegate itself holds focus, such as inside a `Repeater`). Inside a focused
`ListView`, `Space` and `Return` are consumed by the view and emitted as
`itemActivated(index)`, so wire `onItemActivated` to toggle from the keyboard:

<!-- check-docs: ignore -->
```qml no-playground
// Copy StandardItemDelegate.qml from examples/recipes/standard_item_delegate/:
ListView {
    model: standardItemModel
    delegate: StandardItemDelegate {}
    onItemActivated: index => standardItemModel.toggle(index)
}
```

The built-in painters of `TableView` and `TreeView` apply the same roles, so
`TableView { model: m }` without a delegate matches the delegate's look. The
selected row keeps the view's selection colors.
`examples/recipes/standard_item_delegate/` shows one styled
`QStandardItemModel` in all three views, with Space toggling a check box
through the model. When Qt Widgets is available it also builds
`qmltui_standard_item_delegate_widgets`, the same model in `QListView`,
`QTableView`, and `QTreeView` with their default `QStyledItemDelegate`, for a
side-by-side comparison (`QMLTUI_BUILD_WIDGETS_REFERENCE` turns it off).

`QColor` and `QBrush` are decoded through their `QDataStream` form, which
QtGui registers on the metatype, so QmlTuiCore still does not link QtGui. Only
RGB colors decode; HSV, HSL, CMYK, and extended-RGB colors are treated as
unset. Models that store colors as strings work in any process.

`QStandardItemModel` does not name these roles either, so
`setItemRoleNames()` is not required; a model that does name, for example,
`foreground` keeps its own value under that name.

## Scrollback is append-only

`Scrollback` renders each model row once into the terminal's scrollback and
never rewrites emitted output. `dataChanged` on an emitted row is therefore
not reflected, `rowsRemoved` only adjusts the consumed-row counter, and
`modelReset` starts consuming from row zero again. Use `ListView` or
`TableView` for rows that change after they are shown.

## What is deliberately not interpreted

- `QIcon` and `QPixmap` in `Qt::DecorationRole`: terminals draw glyphs, not
  images. A `QString` or `QChar` decoration is drawn as a leading glyph. Although it is possible to add this in the future using the Image QML type in Kitty/Sixel-capable terminals.
- Gradient and texture brushes: only a brush's solid color is used.
- `Qt::FontRole`: font families and sizes have no terminal meaning. Use the
  `bold`, `italic`, and `underline` role names, or a delegate.
- `Qt::ToolTipRole`, `Qt::StatusTipRole`, `Qt::WhatsThisRole`: exposed by name
  as Qt does, not rendered.

For larger multi-view C++ model setups (`QAbstractTableModel` + `QSortFilterProxyModel` + `TreeView`), see [`qtop`](https://github.com/qmltui/apps/tree/main/apps/qtop) and [`container_fleet`](https://github.com/qmltui/apps/tree/main/apps/container_fleet) in [qmltui/apps](https://github.com/qmltui/apps). For measured delegate vs. built-in painter costs, `pragma ComponentBehavior: Bound` fast-path numbers, and 100k–1M-row benchmarks, see [Performance and Benchmarks](performance.md#practical-performance-guide).

![StandardItemDelegate recorded demo](../assets/casts/components/standard_item_delegate.gif)

![TableView recorded demo](../assets/casts/components/table_view.gif)
