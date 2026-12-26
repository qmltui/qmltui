pragma ComponentBehavior: Bound
import QtQml

// Non-visual group that links mutually exclusive checkable controls (such as
// RadioButton) by assigning itself to each member's `buttonGroup` property or
// accepting self-registration from controls with `buttonGroup: group`.
QtObject {
    id: group

    property list<QtObject> buttons
    readonly property var registeredButtons: d.registeredButtons
    readonly property QtObject _private: QtObject {
        id: d

        property var registeredButtons: []
        property var prevDeclarativeButtons: []

        function syncDeclarativeButtons() {
            const current = [];
            for (let i = 0; i < group.buttons.length; ++i) {
                const b = group.buttons[i];
                if (b)
                    current.push(b);
            }
            for (let i = 0; i < d.prevDeclarativeButtons.length; ++i) {
                const prev = d.prevDeclarativeButtons[i];
                if (!prev || current.indexOf(prev) !== -1)
                    continue;
                group.removeButton(prev);
                if (prev.buttonGroup === group)
                    prev.buttonGroup = null;
            }
            for (let i = 0; i < current.length; ++i) {
                const b = current[i];
                group.addButton(b);
                if (b.buttonGroup !== undefined && b.buttonGroup !== group)
                    b.buttonGroup = group;
            }
            d.prevDeclarativeButtons = current;
        }
    }

    function addButton(btn) {
        if (!btn)
            return;
        for (let i = 0; i < d.registeredButtons.length; ++i) {
            if (d.registeredButtons[i] === btn)
                return;
        }
        const next = d.registeredButtons.slice();
        next.push(btn);
        d.registeredButtons = next;
    }

    function removeButton(btn) {
        if (!btn)
            return;
        const next = [];
        let changed = false;
        for (let i = 0; i < d.registeredButtons.length; ++i) {
            const cur = d.registeredButtons[i];
            if (cur && cur !== btn)
                next.push(cur);
            else
                changed = true;
        }
        if (changed)
            d.registeredButtons = next;
    }

    function uncheckExcept(activeButton) {
        for (let i = 0; i < d.registeredButtons.length; ++i) {
            const b = d.registeredButtons[i];
            if (b && b !== activeButton && (b.buttonGroup === undefined || b.buttonGroup === group) && b.checked !== undefined)
                b.checked = false;
        }
    }

    onButtonsChanged: d.syncDeclarativeButtons()
}
