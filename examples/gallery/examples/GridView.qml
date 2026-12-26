pragma ComponentBehavior: Bound
import QmlTui

// GridView: Virtualized 2D grid laying out delegates in cellWidth × cellHeight cells.
Column {
    id: gridDemo

    property int currentIndex: 0
    readonly property var fruits: [
        {
            glyph: "🍎",
            name: "apple"
        },
        {
            glyph: "🍋",
            name: "lemon"
        },
        {
            glyph: "🍇",
            name: "grape"
        },
        {
            glyph: "🍓",
            name: "berry"
        },
        {
            glyph: "🥝",
            name: "kiwi"
        },
        {
            glyph: "🍑",
            name: "peach"
        },
        {
            glyph: "🍒",
            name: "cherry"
        },
        {
            glyph: "🥭",
            name: "mango"
        },
        {
            glyph: "🍍",
            name: "pineapple"
        },
        {
            glyph: "🫐",
            name: "blueberry"
        },
        {
            glyph: "🍈",
            name: "melon"
        },
        {
            glyph: "🍐",
            name: "pear"
        }
    ]

    function moveSelection(delta: int) {
        const next = Math.max(0, Math.min(fruits.length - 1, currentIndex + delta));
        currentIndex = next;
        const cols = Math.max(1, Math.floor(fruitGrid.width / fruitGrid.cellWidth));
        const row = Math.floor(currentIndex / cols);
        const topY = row * fruitGrid.cellHeight;
        const bottomY = topY + fruitGrid.cellHeight;
        if (topY < fruitGrid.contentY)
            fruitGrid.contentY = topY;
        else if (bottomY > fruitGrid.contentY + fruitGrid.height)
            fruitGrid.contentY = Math.max(0, bottomY - fruitGrid.height);
    }

    anchors.centerIn: parent
    spacing: 1

    Text {
        text: "Arrows or click select a cell; GridView lays out cellWidth × cellHeight."
        color: "#8b949e"
    }

    Rectangle {
        width: 46
        height: 8
        color: "#161b22"

        GridView {
            id: fruitGrid
            anchors {
                fill: parent
                margins: 1
            }
            focus: true
            clip: true
            cellWidth: 14
            cellHeight: 2
            model: gridDemo.fruits

            delegate: Rectangle {
                id: cell
                required property int index
                required property var modelData
                readonly property bool isCurrent: index === gridDemo.currentIndex

                width: fruitGrid.cellWidth
                height: fruitGrid.cellHeight
                color: cell.isCurrent ? "#122d24" : "transparent"

                Row {
                    x: 1
                    y: 0
                    spacing: 1

                    Text {
                        text: cell.modelData.glyph
                    }

                    Text {
                        text: cell.modelData.name
                        color: cell.isCurrent ? "#00ff66" : (cell.index % 2 === 0 ? "#c9d1d9" : "#2cde85")
                        bold: cell.isCurrent
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: gridDemo.currentIndex = cell.index
                }
            }

            Keys.onPressed: event => {
                const cols = Math.max(1, Math.floor(fruitGrid.width / fruitGrid.cellWidth));
                if (event.key === Qt.Key_Left) {
                    gridDemo.moveSelection(-1);
                } else if (event.key === Qt.Key_Right) {
                    gridDemo.moveSelection(1);
                } else if (event.key === Qt.Key_Up) {
                    gridDemo.moveSelection(-cols);
                } else if (event.key === Qt.Key_Down) {
                    gridDemo.moveSelection(cols);
                } else {
                    return;
                }
                event.accepted = true;
            }
        }
    }

    Text {
        text: "Selected: " + gridDemo.fruits[gridDemo.currentIndex].glyph + " " + gridDemo.fruits[gridDemo.currentIndex].name + " (" + (gridDemo.currentIndex + 1) + "/" + gridDemo.fruits.length + ")"
        color: "#2cde85"
        bold: true
    }
}
