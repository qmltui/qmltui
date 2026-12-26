#pragma once

// Internal: shared editor cursor/selection color, mouse drag, and hardware-cursor
// helpers for TextInput and TextArea.

#include <QmlTui/Core/Engine/Clock_p.h>
#include <QmlTui/Core/Engine/MouseEvent.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Items/Item.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Items/TextCursorPainter.h>
#include <QmlTui/Core/Items/TextEditorState.h>
#include <QmlTui/Core/Primitives/Color.h>

#include <cstdint>
#include <optional>

namespace qmltui::detail {

template <typename ApplyChangeFn>
inline void handleEditorMousePress(Item* item, TextEditorState& editor, MouseEvent* event, int pos,
                                   qint64& lastClickMs, int& lastClickPos, bool& mouseSelecting,
                                   ApplyChangeFn&& applyChange) {
    mouseSelecting = false;
    item->setFocus(true);
    const qint64 now = Clock::instance()->elapsed();
    TextEditorState::Change change;
    if (event->button() == Qt::LeftButton && lastClickMs >= 0 && now - lastClickMs <= 400 &&
        pos == lastClickPos) {
        change = editor.selectWordAt(pos);
        lastClickMs = -1;
        lastClickPos = -1;
    } else {
        change = editor.moveCursor(pos);
        if (event->button() == Qt::LeftButton) {
            lastClickMs = now;
            lastClickPos = pos;
            mouseSelecting = true;
        } else {
            lastClickMs = -1;
            lastClickPos = -1;
        }
    }
    applyChange(change);
    event->setAccepted(true);
}

template <typename ApplyChangeFn>
inline void handleEditorMouseMove(TextEditorState& editor, MouseEvent* event, int pos,
                                  bool mouseSelecting, ApplyChangeFn&& applyChange) {
    if (!mouseSelecting || event->button() != Qt::LeftButton) return;
    applyChange(editor.moveCursor(pos, true));
    event->setAccepted(true);
}

inline void handleEditorMouseRelease(MouseEvent* event, bool& mouseSelecting) {
    if (!mouseSelecting) return;
    if (event->button() == Qt::LeftButton || event->button() == Qt::NoButton) {
        mouseSelecting = false;
        event->setAccepted(true);
    }
}

// Stores an optional cursor/selection color and resolves it through resolveCursorColor().
// Returns true when storedColor changed.
inline bool updateOptionalEditorColor(Color& storedColor, Color newColor, bool& hasResolved,
                                      uint32_t& resolvedArgb) {
    if (storedColor == newColor) return false;
    storedColor = newColor;
    const std::optional<uint32_t> resolved = resolveCursorColor(storedColor);
    hasResolved = resolved.has_value();
    resolvedArgb = resolved.value_or(0);
    return true;
}

// Updates a placeholder color property, resolving invalid to unset and valid to ARGB.
inline bool updatePlaceholderColor(Color& storedColor, Color newColor, bool& hasResolved,
                                   uint32_t& resolvedArgb) {
    if (storedColor == newColor) return false;
    storedColor = newColor;
    if (!storedColor.isValid()) {
        hasResolved = false;
        resolvedArgb = 0;
    } else {
        hasResolved = true;
        resolvedArgb = Color::resolve(storedColor, Color::fromAnsiIndex(8).argb32());
    }
    return true;
}

inline void publishHardwareCursorIfEditable(const Item* item, bool readOnly, int x, int y) {
    if (readOnly || !item) return;
    if (Terminal* term = item->terminal()) {
        if (TerminalEngine* eng = term->engine()) {
            eng->setHardwareCursorPosition(x, y);
        }
    }
}

} // namespace qmltui::detail
