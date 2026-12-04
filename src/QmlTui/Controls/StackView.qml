pragma ComponentBehavior: Bound
import QtQml
import QmlTui

// A stack of pages where only the top one is visible. push() and replace()
// accept a QML file URL, a Component, or an existing Item; pages the view
// created are destroyed when popped or replaced, while externally supplied
// Items are only hidden.
Item {
    id: stackViewRoot

    property var initialItem: null
    readonly property alias currentItem: containerItem.currentItem
    readonly property alias depth: d.depth

    function push(itemOrUrl, properties) {
        const entry = d.instantiate(itemOrUrl, properties);
        if (!entry.item)
            return null;

        const newItem = entry.item;
        d.sizePage(newItem);

        let hadFocus = false;
        let savedFocus = null;
        if (containerItem.currentItem) {
            savedFocus = d.findFocusedWithin(containerItem.currentItem);
            hadFocus = savedFocus !== null;
            containerItem.currentItem.visible = false;
        }

        d.entries.push({
            item: newItem,
            created: entry.created,
            savedFocus: savedFocus
        });
        d.depth = d.entries.length;
        containerItem.currentItem = newItem;
        newItem.visible = true;

        if (hadFocus || stackViewRoot.activeFocus)
            d.focusPage(newItem, null);

        return newItem;
    }

    function replace(itemOrUrl, properties) {
        const entry = d.instantiate(itemOrUrl, properties);
        if (!entry.item)
            return null;

        const newItem = entry.item;
        d.sizePage(newItem);

        let hadFocus = stackViewRoot.activeFocus;
        let preservedSavedFocus = null;
        if (d.entries.length > 0) {
            const oldEntry = d.entries.pop();
            preservedSavedFocus = oldEntry.savedFocus;
            if (d.findFocusedWithin(oldEntry.item) !== null)
                hadFocus = true;
            oldEntry.item.visible = false;
            if (oldEntry.created)
                oldEntry.item.destroy();
        }

        d.entries.push({
            item: newItem,
            created: entry.created,
            savedFocus: preservedSavedFocus
        });
        d.depth = d.entries.length;
        containerItem.currentItem = newItem;
        newItem.visible = true;

        if (hadFocus)
            d.focusPage(newItem, null);

        return newItem;
    }

    function pop() {
        if (d.entries.length <= 1)
            return null;

        const poppedEntry = d.entries.pop();
        const hadFocus = d.findFocusedWithin(poppedEntry.item) !== null || stackViewRoot.activeFocus;

        d.depth = d.entries.length;
        poppedEntry.item.visible = false;
        if (poppedEntry.created)
            poppedEntry.item.destroy();

        const prevItem = d.entries[d.entries.length - 1].item;
        containerItem.currentItem = prevItem;
        if (prevItem) {
            d.sizePage(prevItem);
            prevItem.visible = true;
            if (hadFocus)
                d.focusPage(prevItem, poppedEntry.savedFocus);
        }

        return prevItem;
    }

    function clear() {
        while (d.entries.length > 0) {
            const poppedEntry = d.entries.pop();
            poppedEntry.item.visible = false;
            if (poppedEntry.created)
                poppedEntry.item.destroy();
        }
        d.depth = 0;
        containerItem.currentItem = null;
    }

    onWidthChanged: {
        if (containerItem.currentItem)
            containerItem.currentItem.width = stackViewRoot.width;
    }

    onHeightChanged: {
        if (containerItem.currentItem)
            containerItem.currentItem.height = stackViewRoot.height;
    }

    Component.onCompleted: {
        if (stackViewRoot.initialItem !== null && stackViewRoot.initialItem !== undefined && d.entries.length === 0)
            stackViewRoot.push(stackViewRoot.initialItem);
    }

    QtObject {
        id: d

        property int depth: 0
        property var entries: []

        function instantiate(itemOrUrl, properties) {
            if (itemOrUrl === null || itemOrUrl === undefined)
                return {
                    item: null,
                    created: false
                };

            if (itemOrUrl instanceof Component) {
                const obj = itemOrUrl.createObject(containerItem, properties || {});
                return {
                    item: obj as Item,
                    created: obj !== null
                };
            }

            if (itemOrUrl instanceof Item) {
                itemOrUrl.parent = containerItem;
                return {
                    item: itemOrUrl,
                    created: false
                };
            }

            if (typeof itemOrUrl === "string" || !(itemOrUrl instanceof QtObject)) {
                const urlStr = String(itemOrUrl);
                if (urlStr.length === 0)
                    return {
                        item: null,
                        created: false
                    };
                const component = Qt.createComponent(itemOrUrl);
                if (component.status === Component.Ready) {
                    const obj = component.createObject(containerItem, properties || {});
                    component.destroy();
                    return {
                        item: obj as Item,
                        created: obj !== null
                    };
                }
                console.error("StackView failed to load QML:", itemOrUrl, component.errorString());
                component.destroy();
            }
            return {
                item: null,
                created: false
            };
        }

        function sizePage(page: Item) {
            page.x = 0;
            page.y = 0;
            page.width = stackViewRoot.width;
            page.height = stackViewRoot.height;
        }

        function findFocusedWithin(item: Item): Item {
            if (!item)
                return null;
            if (item.activeFocus)
                return item;
            const kids = item.children;
            for (let i = 0; i < kids.length; ++i) {
                const found = d.findFocusedWithin(kids[i]);
                if (found)
                    return found;
            }
            return null;
        }

        function findFirstFocusable(item: Item): Item {
            if (!item || !item.visible || !item.enabled)
                return null;
            if (item.focusPolicy !== Qt.NoFocus)
                return item;
            const kids = item.children;
            for (let i = 0; i < kids.length; ++i) {
                const found = d.findFirstFocusable(kids[i]);
                if (found)
                    return found;
            }
            return null;
        }

        function focusPage(page: Item, preferred: Item) {
            if (preferred && preferred.visible && preferred.enabled) {
                preferred.forceActiveFocus();
                return;
            }
            const target = d.findFirstFocusable(page);
            if (target)
                target.forceActiveFocus();
            else if (page)
                page.forceActiveFocus();
        }
    }

    Item {
        id: containerItem
        property Item currentItem: null
        anchors.fill: parent
    }
}
