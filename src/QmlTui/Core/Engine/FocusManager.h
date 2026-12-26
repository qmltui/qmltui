#pragma once

// Internal: keyboard focus traversal helpers used by InputRouter.

namespace qmltui {

class Terminal;
class Item;

// Keyboard focus traversal helpers used by InputRouter.
class FocusManager {
public:
    // Advances active focus to the next (or previous) focusable Item within
    // scope, or within the root Terminal when scope is null.
    static void cycleFocus(Terminal* terminal, bool forward, Item* scope = nullptr);
    // Returns the item from which focus traversal or key dispatch should start
    // when activeModalScope is open.
    static Item* resolveModalFocusOrigin(Terminal* terminal, Item* activeModalScope);
};

} // namespace qmltui
