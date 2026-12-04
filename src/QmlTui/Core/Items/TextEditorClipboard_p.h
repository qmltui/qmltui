#pragma once

// Internal: OSC 52 async clipboard paste and terminal-active blink helpers for text editors.

#include <QmlTui/Core/Engine/Clock_p.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Items/Terminal.h>

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <memory>
#include <utility>

namespace qmltui::detail {

template <typename OnPasteFn>
inline void requestAsyncClipboardPaste(QObject* receiver, Terminal* term, OnPasteFn&& onPaste) {
    if (!receiver || !term || term->clipboardMode() == Terminal::ClipboardMode::Disabled) return;
    TerminalEngine* eng = term->engine();
    if (!eng) return;

    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = QObject::connect(
        eng, &TerminalEngine::clipboardReadFinished, receiver,
        [conn, fn = std::forward<OnPasteFn>(onPaste)](const QString& text, const QString& code) {
            QObject::disconnect(*conn);
            if (code.isEmpty() && !text.isEmpty()) fn(text);
        });
    if (!eng->requestClipboardText(2000).isEmpty()) QObject::disconnect(*conn);
}

template <typename OnActiveChangedFn>
inline void syncEditorTerminalConnection(QObject* receiver, Terminal* currentTerminal,
                                         QPointer<Terminal>& observedTerminal,
                                         QMetaObject::Connection& connection,
                                         OnActiveChangedFn&& onActiveChanged) {
    if (observedTerminal == currentTerminal) return;
    if (observedTerminal) QObject::disconnect(connection);
    observedTerminal = currentTerminal;
    if (observedTerminal) {
        connection = QObject::connect(observedTerminal, &Terminal::applicationActiveChanged,
                                      receiver, std::forward<OnActiveChangedFn>(onActiveChanged));
    }
}

inline void resetEditorBlinkTimer(const QPointer<Terminal>& observedTerminal, bool activeFocus,
                                  bool cursorBlinking, int cursorBlinkRate, bool& blinkState,
                                  ClockTimer* blinkTimer) {
    blinkState = true;
    const bool appActive = !observedTerminal || observedTerminal->applicationActive();
    if (activeFocus && appActive && cursorBlinking && cursorBlinkRate > 0)
        blinkTimer->start(cursorBlinkRate);
    else
        blinkTimer->stop();
}

} // namespace qmltui::detail
