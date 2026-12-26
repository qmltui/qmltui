pragma ComponentBehavior: Bound
import QtQml
import QmlTui

// Bordered container that places optional `title` and `titleTrailing` items
// inline on the top border row, plus `footer` and `footerTrailing` items on
// the bottom border row, padded by one space cell on each side.
Rectangle {
    id: control

    property Item title: null
    property int titleAlignment: Qt.AlignLeft
    property Item titleTrailing: null
    property Item footer: null
    property Item footerTrailing: null

    border.style: Border.Single

    onTitleChanged: d.layout()
    onTitleAlignmentChanged: d.layout()
    onTitleTrailingChanged: d.layout()
    onFooterChanged: d.layout()
    onFooterTrailingChanged: d.layout()
    onWidthChanged: d.layout()
    onHeightChanged: d.layout()
    Component.onCompleted: d.layout()

    QtObject {
        id: d

        property Item prevTitle: null
        property Item prevTitleTrailing: null
        property Item prevFooter: null
        property Item prevFooterTrailing: null
        property int savedTitleWidth: 0
        property int savedTitleTrailingWidth: 0
        property int savedFooterWidth: 0
        property int savedFooterTrailingWidth: 0
        property bool updatingLayout: false

        readonly property bool hasBorder: control.border.style !== Border.None
        property int titleTrailingWidth: 0
        property bool titleTrailingActive: false
        property int titleTrailingSpanWidth: 0
        property int titleTrailingStartX: 1
        property int titleWidth: 0
        property bool titleActive: false
        property int titleSpanWidth: 0
        property int titleStartX: 2
        property int footerTrailingWidth: 0
        property bool footerTrailingActive: false
        property int footerTrailingSpanWidth: 0
        property int footerTrailingStartX: 1
        property int footerWidth: 0
        property bool footerActive: false
        property int footerSpanWidth: 0
        property int footerStartX: 2
        property int bottomRowY: 0

        function rawSlotWidth(item: Item, savedWidth: int): int {
            if (!item || !item.visible)
                return 0;
            if (item.implicitWidth > 0)
                return item.implicitWidth;
            return savedWidth > 0 ? savedWidth : item.width;
        }

        function syncSlot(item: Item, prevItem: Item, xPos: int, yPos: int, slotW: int, zOrder: real): Item {
            if (prevItem && prevItem !== item) {
                prevItem.visible = false;
                prevItem.parent = null;
            }
            if (item) {
                item.parent = control;
                item.x = xPos;
                item.y = yPos;
                item.width = slotW;
                item.height = Math.max(1, item.implicitHeight > 0 ? item.implicitHeight : 1);
                item.clip = true;
                item.z = zOrder;
            }
            return item;
        }

        function layout() {
            if (d.updatingLayout)
                return;
            d.updatingLayout = true;

            if (control.title !== d.prevTitle)
                d.savedTitleWidth = control.title ? control.title.width : 0;
            else if (control.title && control.title.implicitWidth <= 0 && d.savedTitleWidth <= 0 && control.title.width > 0)
                d.savedTitleWidth = control.title.width;

            if (control.titleTrailing !== d.prevTitleTrailing)
                d.savedTitleTrailingWidth = control.titleTrailing ? control.titleTrailing.width : 0;
            else if (control.titleTrailing && control.titleTrailing.implicitWidth <= 0 && d.savedTitleTrailingWidth <= 0 && control.titleTrailing.width > 0)
                d.savedTitleTrailingWidth = control.titleTrailing.width;

            if (control.footer !== d.prevFooter)
                d.savedFooterWidth = control.footer ? control.footer.width : 0;
            else if (control.footer && control.footer.implicitWidth <= 0 && d.savedFooterWidth <= 0 && control.footer.width > 0)
                d.savedFooterWidth = control.footer.width;

            if (control.footerTrailing !== d.prevFooterTrailing)
                d.savedFooterTrailingWidth = control.footerTrailing ? control.footerTrailing.width : 0;
            else if (control.footerTrailing && control.footerTrailing.implicitWidth <= 0 && d.savedFooterTrailingWidth <= 0 && control.footerTrailing.width > 0)
                d.savedFooterTrailingWidth = control.footerTrailing.width;

            const maxSlotWidth = Math.max(0, control.width - 4);
            const rawTitleW = d.rawSlotWidth(control.title, d.savedTitleWidth);
            const rawTitleTrailingW = d.rawSlotWidth(control.titleTrailing, d.savedTitleTrailingWidth);
            const rawFooterW = d.rawSlotWidth(control.footer, d.savedFooterWidth);
            const rawFooterTrailingW = d.rawSlotWidth(control.footerTrailing, d.savedFooterTrailingWidth);

            const ttW = Math.min(rawTitleTrailingW, maxSlotWidth);
            const ttActive = ttW > 0;
            const ttSpanW = ttActive ? Math.min(Math.max(0, control.width - 2), ttW + 2) : 0;
            const ttStartX = Math.max(1, control.width - ttSpanW - 2);

            const availTitleSpan = Math.max(0, (ttActive ? ttStartX : (control.width - 1)) - 2);
            const tW = Math.min(rawTitleW, Math.max(0, availTitleSpan - 2), maxSlotWidth);
            const tActive = tW > 0;
            const tSpanW = tActive ? tW + 2 : 0;

            let tStartX = 2;
            if (control.titleAlignment === Qt.AlignLeft) {
                tStartX = Math.min(2, Math.max(1, (ttActive ? ttStartX : (control.width - 1)) - tSpanW));
            } else {
                const maxStartX = ttActive ? (ttStartX - tSpanW) : (control.width - tSpanW - 2);
                if (control.titleAlignment === Qt.AlignHCenter) {
                    const centeredX = Math.floor((control.width - tSpanW) / 2);
                    tStartX = Math.max(1, Math.min(centeredX, maxStartX));
                } else if (control.titleAlignment === Qt.AlignRight) {
                    tStartX = Math.max(1, maxStartX);
                }
            }

            const ftW = Math.min(rawFooterTrailingW, maxSlotWidth);
            const ftActive = ftW > 0;
            const ftSpanW = ftActive ? Math.min(Math.max(0, control.width - 2), ftW + 2) : 0;
            const ftStartX = Math.max(1, control.width - ftSpanW - 2);

            const availFooterSpan = Math.max(0, (ftActive ? ftStartX : (control.width - 1)) - 2);
            const fW = Math.min(rawFooterW, Math.max(0, availFooterSpan - 2), maxSlotWidth);
            const fActive = fW > 0;
            const fSpanW = fActive ? fW + 2 : 0;
            const fStartX = 2;
            const bottomY = Math.max(0, control.height - 1);

            d.titleTrailingWidth = ttW;
            d.titleTrailingActive = ttActive;
            d.titleTrailingSpanWidth = ttSpanW;
            d.titleTrailingStartX = ttStartX;
            d.titleWidth = tW;
            d.titleActive = tActive;
            d.titleSpanWidth = tSpanW;
            d.titleStartX = tStartX;
            d.footerTrailingWidth = ftW;
            d.footerTrailingActive = ftActive;
            d.footerTrailingSpanWidth = ftSpanW;
            d.footerTrailingStartX = ftStartX;
            d.footerWidth = fW;
            d.footerActive = fActive;
            d.footerSpanWidth = fSpanW;
            d.footerStartX = fStartX;
            d.bottomRowY = bottomY;

            d.prevTitleTrailing = d.syncSlot(control.titleTrailing, d.prevTitleTrailing, ttStartX + 1, 0, ttW, 0.2);
            d.prevTitle = d.syncSlot(control.title, d.prevTitle, tStartX + 1, 0, tW, 0.4);
            d.prevFooter = d.syncSlot(control.footer, d.prevFooter, fStartX + 1, bottomY, fW, 0.2);
            d.prevFooterTrailing = d.syncSlot(control.footerTrailing, d.prevFooterTrailing, ftStartX + 1, bottomY, ftW, 0.4);

            d.updatingLayout = false;
        }
    }

    Connections {
        target: control.title
        function onVisibleChanged() {
            d.layout();
        }
        function onImplicitWidthChanged() {
            d.layout();
        }
        function onImplicitHeightChanged() {
            d.layout();
        }
        function onWidthChanged() {
            if (!d.updatingLayout && control.title && control.title.implicitWidth <= 0) {
                d.savedTitleWidth = control.title.width;
                d.layout();
            }
        }
    }

    Connections {
        target: control.titleTrailing
        function onVisibleChanged() {
            d.layout();
        }
        function onImplicitWidthChanged() {
            d.layout();
        }
        function onImplicitHeightChanged() {
            d.layout();
        }
        function onWidthChanged() {
            if (!d.updatingLayout && control.titleTrailing && control.titleTrailing.implicitWidth <= 0) {
                d.savedTitleTrailingWidth = control.titleTrailing.width;
                d.layout();
            }
        }
    }

    Connections {
        target: control.footer
        function onVisibleChanged() {
            d.layout();
        }
        function onImplicitWidthChanged() {
            d.layout();
        }
        function onImplicitHeightChanged() {
            d.layout();
        }
        function onWidthChanged() {
            if (!d.updatingLayout && control.footer && control.footer.implicitWidth <= 0) {
                d.savedFooterWidth = control.footer.width;
                d.layout();
            }
        }
    }

    Connections {
        target: control.footerTrailing
        function onVisibleChanged() {
            d.layout();
        }
        function onImplicitWidthChanged() {
            d.layout();
        }
        function onImplicitHeightChanged() {
            d.layout();
        }
        function onWidthChanged() {
            if (!d.updatingLayout && control.footerTrailing && control.footerTrailing.implicitWidth <= 0) {
                d.savedFooterTrailingWidth = control.footerTrailing.width;
                d.layout();
            }
        }
    }

    Text {
        id: titleTrailingMask

        x: d.titleTrailingStartX
        y: 0
        z: 0.1
        visible: d.hasBorder && d.titleTrailingActive
        text: " ".repeat(d.titleTrailingSpanWidth)
    }

    Text {
        id: titleMask

        x: d.titleStartX
        y: 0
        z: 0.3
        visible: d.hasBorder && d.titleActive
        text: " ".repeat(d.titleSpanWidth)
    }

    Text {
        id: footerMask

        x: d.footerStartX
        y: d.bottomRowY
        z: 0.1
        visible: d.hasBorder && d.footerActive
        text: " ".repeat(d.footerSpanWidth)
    }

    Text {
        id: footerTrailingMask

        x: d.footerTrailingStartX
        y: d.bottomRowY
        z: 0.3
        visible: d.hasBorder && d.footerTrailingActive
        text: " ".repeat(d.footerTrailingSpanWidth)
    }
}
