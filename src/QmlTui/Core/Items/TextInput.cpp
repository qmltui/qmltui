#include <QmlTui/Core/Items/TextInput.h>
#include <QmlTui/Core/Items/TextEditorState.h>
#include <QmlTui/Core/Engine/Clock_p.h>

#include <QmlTui/Core/Engine/KeyEvent.h>
#include <QmlTui/Core/Engine/MouseEvent.h>
#include <QmlTui/Core/Primitives/UnicodeText.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Items/TextCursorPainter.h>

#include <algorithm>
#include <memory>

namespace qmltui {

static_assert(int(TextInput::Block) == int(detail::TextCursorShape::Block) &&
              int(TextInput::Underline) == int(detail::TextCursorShape::Underline) &&
              int(TextInput::Beam) == int(detail::TextCursorShape::Beam) &&
              int(TextInput::HollowBlock) == int(detail::TextCursorShape::HollowBlock));

TextInput::TextInput(QObject* parent)
    : Item(parent), m_editor(std::make_unique<TextEditorState>()) {
    setItemFlag(ItemFlag::BoundedSelfPaint);
    setFocusPolicy(Qt::StrongFocus);
    setClip(true);
    setImplicitWidth(10);
    setImplicitHeight(1);
    connect(this, &Item::widthChanged, this, &TextInput::ensureCursorVisible);
    connect(this, &Item::paddingChanged, this, &TextInput::ensureCursorVisible);
    connect(this, &Item::paddingChanged, this, &TextInput::updateImplicitWidth);

    m_blinkTimer = new ClockTimer(this);
    connect(m_blinkTimer, &ClockTimer::timeout, this, [this]() {
        m_blinkState = !m_blinkState;
        markDirty();
    });

    connect(this, &Item::activeFocusChanged, this, [this]() {
        if (!activeFocus()) m_mouseSelecting = false;
        resetBlinkTimer();
        markDirty();
        if (!activeFocus()) {
            emit editingFinished();
        }
    });
    connect(this, &Item::visibleChanged, this, [this]() {
        if (!isEffectivelyVisible()) m_mouseSelecting = false;
    });
    connect(this, &Item::enabledChanged, this, [this]() {
        if (!isEffectivelyEnabled()) m_mouseSelecting = false;
    });
    connect(this, &Item::parentChanged, this, &TextInput::updateTerminalConnection);
    connect(this, &Item::ancestryChanged, this, &TextInput::updateTerminalConnection);
}

TextInput::~TextInput() = default;

QString TextInput::text() const {
    return m_editor->text();
}

int TextInput::cursorPosition() const {
    return m_editor->cursorPosition();
}

int TextInput::selectionStart() const {
    return m_editor->selectionStart();
}

int TextInput::selectionEnd() const {
    return m_editor->selectionEnd();
}

QString TextInput::selectedText() const {
    return m_editor->selectedText();
}

bool TextInput::canUndo() const {
    return m_editor->canUndo();
}

bool TextInput::canRedo() const {
    return m_editor->canRedo();
}

void TextInput::updateTerminalConnection() {
    Terminal* term = terminal();
    if (m_observedTerminal == term) return;
    if (m_observedTerminal) {
        disconnect(m_appActiveConnection);
    }
    m_observedTerminal = term;
    if (m_observedTerminal) {
        m_appActiveConnection =
            connect(m_observedTerminal, &Terminal::applicationActiveChanged, this, [this]() {
                if (!m_observedTerminal || !m_observedTerminal->applicationActive())
                    m_mouseSelecting = false;
                resetBlinkTimer();
                markDirty();
            });
    }
}

void TextInput::resetBlinkTimer() {
    updateTerminalConnection();
    m_blinkState = true;
    const bool appActive = !m_observedTerminal || m_observedTerminal->applicationActive();
    if (activeFocus() && appActive && m_cursorBlinking && m_cursorBlinkRate > 0) {
        m_blinkTimer->start(m_cursorBlinkRate);
    } else {
        m_blinkTimer->stop();
    }
}

TextInput::EditorStatus TextInput::editorStatus() const {
    return EditorStatus{acceptableInput(), canUndo(), canRedo()};
}

void TextInput::applyEditorChange(const TextEditorState::Change& change,
                                  const EditorStatus& before) {
    if (change.text) {
        updateImplicitWidth();
        emit textChanged();
    }
    if (change.cursor) emit cursorPositionChanged();
    if (change.selection) emit selectionChanged();
    if (before.acceptable != acceptableInput()) emit acceptableInputChanged();
    if (before.canUndo != canUndo()) emit canUndoChanged();
    if (before.canRedo != canRedo()) emit canRedoChanged();
    if (change.any()) {
        ensureCursorVisible();
        resetBlinkTimer();
        markDirty();
    }
}

void TextInput::setText(const QString& text) {
    const EditorStatus before = editorStatus();
    const QString sanitized = TextEditorState::sanitizeSingleLine(text);
    applyEditorChange(
        m_editor->setText(TextEditorState::truncateToGraphemes(sanitized, m_maximumLength)),
        before);
}

void TextInput::setColor(Color color) {
    if (m_color == color) return;
    m_color = color;
    m_resolvedColor = Color::resolve(m_color, Color::DefaultTag);
    emit colorChanged();
    markDirty();
}

void TextInput::setPlaceholderText(const QString& text) {
    const QString sanitized = TextEditorState::sanitizeSingleLine(text);
    if (m_placeholderText == sanitized) return;
    m_placeholderText = sanitized;
    updateImplicitWidth();
    emit placeholderTextChanged();
    markDirty();
}

void TextInput::setCursorPosition(int pos) {
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->moveCursor(pos), before);
}

void TextInput::setCursorShape(CursorShape shape) {
    if (m_cursorShape == shape) return;
    m_cursorShape = shape;
    emit cursorShapeChanged();
    markDirty();
}

void TextInput::setCursorColor(Color color) {
    if (m_cursorColor == color) return;
    m_cursorColor = color;
    const std::optional<uint32_t> resolved = detail::resolveCursorColor(m_cursorColor);
    m_hasResolvedCursorColor = resolved.has_value();
    m_resolvedCursorColor = resolved.value_or(0);
    emit cursorColorChanged();
    markDirty();
}

void TextInput::setCursorBlinking(bool blinking) {
    if (m_cursorBlinking == blinking) return;
    m_cursorBlinking = blinking;
    resetBlinkTimer();
    emit cursorBlinkingChanged();
    markDirty();
}

void TextInput::setCursorBlinkRate(int rate) {
    const int validRate = (std::max)(50, rate);
    if (m_cursorBlinkRate == validRate) return;
    m_cursorBlinkRate = validRate;
    resetBlinkTimer();
    emit cursorBlinkRateChanged();
    markDirty();
}

void TextInput::setCursorVisible(bool visible) {
    if (m_cursorVisible == visible) return;
    m_cursorVisible = visible;
    emit cursorVisibleChanged();
    markDirty();
}

void TextInput::setCursorDelegate(const QString& delegate) {
    if (m_cursorDelegate == delegate) return;
    m_cursorDelegate = delegate;
    emit cursorDelegateChanged();
    markDirty();
}

void TextInput::setSelectionColor(Color color) {
    if (m_selectionColor == color) return;
    m_selectionColor = color;
    const std::optional<uint32_t> resolved = detail::resolveCursorColor(m_selectionColor);
    m_hasResolvedSelectionColor = resolved.has_value();
    m_resolvedSelectionColor = resolved.value_or(0);
    emit selectionColorChanged();
    markDirty();
}

void TextInput::setSelectedTextColor(Color color) {
    if (m_selectedTextColor == color) return;
    m_selectedTextColor = color;
    const std::optional<uint32_t> resolved = detail::resolveCursorColor(m_selectedTextColor);
    m_hasResolvedSelectedTextColor = resolved.has_value();
    m_resolvedSelectedTextColor = resolved.value_or(0);
    emit selectedTextColorChanged();
    markDirty();
}

void TextInput::setPlaceholderColor(Color color) {
    if (m_placeholderColor == color) return;
    m_placeholderColor = color;
    if (!m_placeholderColor.isValid()) {
        m_hasResolvedPlaceholderColor = false;
        m_resolvedPlaceholderColor = 0;
    } else {
        m_hasResolvedPlaceholderColor = true;
        m_resolvedPlaceholderColor =
            Color::resolve(m_placeholderColor, Color::fromAnsiIndex(8).argb32());
    }
    emit placeholderColorChanged();
    markDirty();
}

void TextInput::setOverwriteMode(bool overwrite) {
    if (m_overwriteMode == overwrite) return;
    m_overwriteMode = overwrite;
    emit overwriteModeChanged();
    markDirty();
}

void TextInput::setAutoScroll(bool autoScroll) {
    if (m_autoScroll == autoScroll) return;
    m_autoScroll = autoScroll;
    emit autoScrollChanged();
}

void TextInput::clear() {
    setText("");
    clearSelection();
}

void TextInput::setReadOnly(bool readOnly) {
    if (m_readOnly == readOnly) return;
    m_readOnly = readOnly;
    emit readOnlyChanged();
}

void TextInput::setContentX(int x) {
    const int clamped = (std::max)(0, x);
    if (m_contentX == clamped) return;
    m_contentX = clamped;
    emit contentXChanged();
    markDirty();
}

void TextInput::setMaximumLength(int length) {
    const int clamped = (std::max)(0, length);
    if (m_maximumLength == clamped) return;
    m_maximumLength = clamped;
    emit maximumLengthChanged();
    setText(m_editor->text());
}

void TextInput::setValidator(const QRegularExpression& validator) {
    if (m_validator == validator) return;
    const bool wasAcceptable = acceptableInput();
    m_validator = validator;
    emit validatorChanged();
    if (wasAcceptable != acceptableInput()) emit acceptableInputChanged();
}

bool TextInput::acceptableInput() const {
    if (!m_validator.isValid() || m_validator.pattern().isEmpty()) return true;
    const QRegularExpressionMatch match = m_validator.match(m_editor->text());
    return match.hasMatch() && match.capturedStart() == 0 &&
           match.capturedLength() == m_editor->text().size();
}

void TextInput::setEchoMode(EchoMode mode) {
    if (m_echoMode == mode) return;
    m_echoMode = mode;
    updateImplicitWidth();
    ensureCursorVisible();
    emit echoModeChanged();
    markDirty();
}

void TextInput::setEchoCharacter(const QString& character) {
    GraphemeIterator iterator(character);
    GraphemeRef firstCluster;
    const QString candidate =
        iterator.next(firstCluster) ? firstCluster.utf16.toString() : QStringLiteral("*");
    const QString normalized = UnicodeText::displayWidth(candidate) > 0 ? candidate : QString("*");
    if (m_echoCharacter == normalized) return;
    m_echoCharacter = normalized;
    updateImplicitWidth();
    ensureCursorVisible();
    emit echoCharacterChanged();
    markDirty();
}

void TextInput::select(int start, int end) {
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->select(start, end), before);
}

void TextInput::selectAll() {
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->selectAll(), before);
}

void TextInput::clearSelection() {
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->clearSelection(), before);
}

void TextInput::copy() {
    if (!m_editor->hasSelection()) return;
    if (Terminal* term = terminal()) term->copyToClipboard(m_editor->selectedText());
}

void TextInput::cut() {
    if (m_readOnly || !m_editor->hasSelection()) return;
    copy();
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->deleteSelection(), before);
}

QString TextInput::constrainedReplacement(const QString& replacement) const {
    const QString sanitized = TextEditorState::sanitizeSingleLine(replacement);
    if (m_maximumLength <= 0) return sanitized;
    const int retained = TextEditorState::graphemeCount(m_editor->text()) -
                         TextEditorState::graphemeCount(m_editor->selectedText());
    const int available = m_maximumLength - retained;
    if (available <= 0) return {};
    return TextEditorState::truncateToGraphemes(sanitized, available);
}

void TextInput::paste(const QString& text) {
    if (m_readOnly || text.isEmpty()) return;
    const QString replacement = constrainedReplacement(text);
    if (replacement.isEmpty()) return;
    m_editor->breakUndoCoalescing();
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->replaceSelection(replacement), before);
}

void TextInput::undo() {
    if (m_readOnly) return;
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->undo(), before);
}

void TextInput::redo() {
    if (m_readOnly) return;
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->redo(), before);
}

QString TextInput::displayText() const {
    if (m_editor->text().isEmpty()) return m_placeholderText;
    if (m_echoMode == NoEcho) return {};
    if (m_echoMode == Normal) return m_editor->text();

    QString masked;
    const int count = TextEditorState::graphemeCount(m_editor->text());
    for (int index = 0; index < count; ++index)
        masked.append(m_echoCharacter);
    return masked;
}

int TextInput::displayColumnForPosition(int position) const {
    if (m_echoMode == NoEcho) return 0;
    if (m_echoMode == Normal) return TextEditorState::columnForPosition(m_editor->text(), position);

    const int snapped = TextEditorState::snapToBoundary(m_editor->text(), position);
    int count = 0;
    GraphemeIterator iterator(m_editor->text());
    GraphemeRef cluster;
    while (iterator.next(cluster)) {
        if (cluster.utf16Start >= snapped) break;
        ++count;
    }
    return count * UnicodeText::displayWidth(m_echoCharacter);
}

int TextInput::positionForDisplayColumn(int column) const {
    if (m_echoMode == Normal) return TextEditorState::positionForColumn(m_editor->text(), column);
    if (m_echoMode == NoEcho) return 0;

    const int maskWidth = (std::max)(1, UnicodeText::displayWidth(m_echoCharacter));
    const int targetIndex = (std::max)(0, column) / maskWidth;
    GraphemeIterator iterator(m_editor->text());
    GraphemeRef cluster;
    int index = 0;
    while (iterator.next(cluster)) {
        if (index == targetIndex) return cluster.utf16Start;
        ++index;
    }
    return m_editor->text().size();
}

int TextInput::positionAtMouse(int x) const {
    return positionForDisplayColumn(m_contentX + (std::max)(0, x - leftPadding()));
}

void TextInput::ensureCursorVisible() {
    if (!m_autoScroll) return;
    const int viewportWidth = (std::max)(1, width() - leftPadding() - rightPadding());
    const int column = displayColumnForPosition(m_editor->cursorPosition());
    if (column < m_contentX)
        setContentX(column);
    else if (column >= m_contentX + viewportWidth)
        setContentX(column - viewportWidth + 1);
    else if (UnicodeText::displayWidth(displayText()) < viewportWidth)
        setContentX(0);
}

void TextInput::updateImplicitWidth() {
    setImplicitWidth(
        (std::max)(10, UnicodeText::displayWidth(displayText()) + leftPadding() + rightPadding()));
}

void TextInput::keyPressEvent(KeyEvent* event) {
    const int key = event->key();
    const bool shift = event->modifiers() & Qt::ShiftModifier;
    const bool control = event->modifiers() & Qt::ControlModifier;
    const bool alt = event->modifiers() & Qt::AltModifier;
    const bool wordModifier = control || alt;

    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) return;

    const EditorStatus before = editorStatus();
    TextEditorState::Change change;
    if (control && key == Qt::Key_A) {
        change = m_editor->selectAll();
    } else if (control && key == Qt::Key_C) {
        if (!m_editor->hasSelection()) return;
        copy();
    } else if (control && key == Qt::Key_X) {
        if (!m_editor->hasSelection()) return;
        if (!m_readOnly) {
            copy();
            change = m_editor->deleteSelection();
        }
    } else if (control && key == Qt::Key_V) {
        if (!m_readOnly) {
            if (Terminal* term = terminal()) {
                if (term->clipboardMode() != Terminal::ClipboardMode::Disabled) {
                    if (TerminalEngine* eng = term->engine()) {
                        auto conn = std::make_shared<QMetaObject::Connection>();
                        *conn = connect(eng, &TerminalEngine::clipboardReadFinished, this,
                                        [this, conn](const QString& text, const QString& code) {
                                            disconnect(*conn);
                                            if (code.isEmpty() && !text.isEmpty()) paste(text);
                                        });
                        if (!eng->requestClipboardText(2000).isEmpty()) disconnect(*conn);
                    }
                }
            }
        }
        event->setAccepted(true);
        return;
    } else if (control && key == Qt::Key_Z && shift) {
        if (!m_readOnly) change = m_editor->redo();
    } else if (control && key == Qt::Key_Z) {
        if (!m_readOnly) change = m_editor->undo();
    } else if (control && key == Qt::Key_Y) {
        if (!m_readOnly) change = m_editor->redo();
    } else if (key == Qt::Key_Left) {
        int position =
            m_editor->hasSelection() && !shift
                ? m_editor->selectionStart()
                : (wordModifier ? (m_echoMode == Normal ? m_editor->previousWordPosition() : 0)
                                : UnicodeText::previousBoundary(m_editor->text(),
                                                                m_editor->cursorPosition()));
        change = m_editor->moveCursor(position, shift);
    } else if (key == Qt::Key_Right) {
        int position =
            m_editor->hasSelection() && !shift
                ? m_editor->selectionEnd()
                : (wordModifier
                       ? (m_echoMode == Normal ? (shift ? m_editor->nextWordEndPosition()
                                                        : m_editor->nextWordPosition())
                                               : m_editor->text().size())
                       : UnicodeText::nextBoundary(m_editor->text(), m_editor->cursorPosition()));
        change = m_editor->moveCursor(position, shift);
    } else if (key == Qt::Key_Home) {
        change = m_editor->moveCursor(0, shift);
    } else if (key == Qt::Key_End || (control && key == Qt::Key_E)) {
        change = m_editor->moveCursor(m_editor->text().size(), shift);
    } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        emit accepted();
        emit editingFinished();
    } else if (key == Qt::Key_Backspace || (control && key == Qt::Key_H)) {
        if (!m_readOnly)
            change = wordModifier && key == Qt::Key_Backspace ? m_editor->deletePreviousWord()
                                                              : m_editor->deletePreviousCharacter();
    } else if (key == Qt::Key_Delete || (control && key == Qt::Key_D)) {
        if (!m_readOnly)
            change = wordModifier && key == Qt::Key_Delete ? m_editor->deleteNextWord()
                                                           : m_editor->deleteNextCharacter();
    } else if (key == Qt::Key_Insert) {
        setOverwriteMode(!m_overwriteMode);
        event->setAccepted(true);
        return;
    } else if (control && key == Qt::Key_W) {
        if (!m_readOnly) change = m_editor->deletePreviousWord();
    } else if (control && key == Qt::Key_U) {
        if (!m_readOnly) change = m_editor->deleteToStart();
    } else if (control && key == Qt::Key_K) {
        if (!m_readOnly) change = m_editor->deleteToEnd();
    } else if (!control && !alt && !event->text().isEmpty()) {
        if (!m_readOnly) {
            if (m_overwriteMode && !m_editor->hasSelection() &&
                m_editor->cursorPosition() < m_editor->text().size()) {
                const int currentPos = m_editor->cursorPosition();
                const int nextPos = UnicodeText::nextBoundary(m_editor->text(), currentPos);
                m_editor->select(currentPos, nextPos);
            }
            const QString replacement = constrainedReplacement(event->text());
            if (!replacement.isEmpty()) change = m_editor->replaceSelection(replacement);
        }
    } else {
        return;
    }

    applyEditorChange(change, before);
    event->setAccepted(true);
}

void TextInput::mousePressEvent(MouseEvent* event) {
    m_mouseSelecting = false;
    setFocus(true);
    const EditorStatus before = editorStatus();
    const int pos = positionAtMouse(event->x());
    const qint64 now = Clock::instance()->elapsed();
    TextEditorState::Change change = m_editor->moveCursor(pos);
    if (event->button() == Qt::LeftButton) {
        if (m_lastClickMs >= 0 && now - m_lastClickMs <= 400 && pos == m_lastClickPos) {
            int start = 0;
            int end = 0;
            if (pos < m_editor->text().size() && !m_editor->text()[pos].isSpace()) {
                end = m_editor->nextWordEndPosition();
                m_editor->moveCursor(end);
                start = m_editor->previousWordPosition();
            } else {
                start = m_editor->previousWordPosition();
                m_editor->moveCursor(start);
                end = m_editor->nextWordEndPosition();
            }
            m_editor->moveCursor(pos);
            const TextEditorState::Change selChange = m_editor->select(start, end);
            change.text = change.text || selChange.text;
            change.cursor = change.cursor || selChange.cursor;
            change.selection = change.selection || selChange.selection;
            m_lastClickMs = -1;
            m_lastClickPos = -1;
        } else {
            m_lastClickMs = now;
            m_lastClickPos = pos;
            m_mouseSelecting = true;
        }
    } else {
        m_lastClickMs = -1;
        m_lastClickPos = -1;
    }
    applyEditorChange(change, before);
    event->setAccepted(true);
}

void TextInput::mouseMoveEvent(MouseEvent* event) {
    if (!m_mouseSelecting || event->button() != Qt::LeftButton) return;
    const EditorStatus before = editorStatus();
    applyEditorChange(m_editor->moveCursor(positionAtMouse(event->x()), true), before);
    event->setAccepted(true);
}

void TextInput::mouseReleaseEvent(MouseEvent* event) {
    if (!m_mouseSelecting) return;
    if (event->button() == Qt::LeftButton || event->button() == Qt::NoButton) {
        m_mouseSelecting = false;
        event->setAccepted(true);
    }
}

void TextInput::paint(TextGridBuffer& buffer, int absX, int absY, const ClipRect& clipRect) const {
    if (!visible()) return;

    const int viewportWidth = (std::max)(0, width() - leftPadding() - rightPadding());
    const int viewportHeight = (std::max)(0, height() - topPadding() - bottomPadding());
    if (viewportWidth == 0 || viewportHeight == 0) return;

    const int y = absY + topPadding();
    const int contentLeft = absX + leftPadding();
    const int contentRight = contentLeft + viewportWidth;
    const ClipRect contentClip = clipRect.intersected(ClipRect{contentLeft, y, viewportWidth, 1});
    const bool placeholder = m_editor->text().isEmpty() && !m_placeholderText.isEmpty();
    const uint32_t displayColor =
        placeholder && m_hasResolvedPlaceholderColor ? m_resolvedPlaceholderColor : m_resolvedColor;
    const TextAttribute displayAttributes =
        !isEffectivelyEnabled() || (placeholder && !m_hasResolvedPlaceholderColor)
            ? TextAttribute::Dim
            : TextAttribute::None;

    if (placeholder) {
        int column = 0;
        GraphemeIterator iterator(m_placeholderText, /*sanitizeControls=*/true);
        GraphemeRef cluster;
        while (iterator.next(cluster)) {
            const int x = contentLeft + column - m_contentX;
            const int width = (std::max)(1, cluster.width);
            if (x >= contentLeft && x + width <= contentRight && contentClip.contains(x, y) &&
                contentClip.contains(x + width - 1, y))
                buffer.setGrapheme(x, y, cluster.utf16, cluster.width, displayColor, 0,
                                   displayAttributes, (std::max)(contentLeft, contentClip.x));
            column += cluster.width;
        }
    } else if (m_echoMode != NoEcho) {
        int column = 0;
        const bool masked = m_echoMode == Password;
        const int maskWidth =
            masked ? (std::max)(1, UnicodeText::displayWidth(m_echoCharacter)) : 1;
        GraphemeIterator iterator(m_editor->text(), /*sanitizeControls=*/true);
        GraphemeRef cluster;
        while (iterator.next(cluster)) {
            const int width = masked ? maskWidth : (std::max)(1, cluster.width);
            const int x = contentLeft + column - m_contentX;
            if (x >= contentLeft && x + width <= contentRight && contentClip.contains(x, y) &&
                contentClip.contains(x + width - 1, y)) {
                if (masked)
                    buffer.writeText(x, y, m_echoCharacter, displayColor, 0, displayAttributes);
                else
                    buffer.setGrapheme(x, y, cluster.utf16, cluster.width, displayColor, 0,
                                       displayAttributes, (std::max)(contentLeft, contentClip.x));
                const int clusterStart = cluster.utf16Start;
                const int clusterEnd = clusterStart + cluster.utf16Length();
                if (clusterEnd > selectionStart() && clusterStart < selectionEnd()) {
                    for (int dx = 0; dx < width; ++dx) {
                        Cell* selectionCell = buffer.tryCellAt(x + dx, y);
                        if (!selectionCell) continue;
                        detail::paintSelectionCell(
                            *selectionCell, m_hasResolvedSelectionColor, m_resolvedSelectionColor,
                            m_hasResolvedSelectedTextColor, m_resolvedSelectedTextColor);
                    }
                }
            }
            column += width;
        }
    }

    if (activeFocus()) {
        const int x =
            contentLeft + displayColumnForPosition(m_editor->cursorPosition()) - m_contentX;
        if (contentClip.contains(x, y)) {
            if (!m_readOnly) {
                if (Terminal* term = terminal()) {
                    if (TerminalEngine* eng = term->engine()) {
                        eng->setHardwareCursorPosition(x, y);
                    }
                }
            }
            const bool appActive = !terminal() || terminal()->applicationActive();
            if (m_cursorVisible && (m_blinkState || !appActive)) {
                Cell* cursorCell = buffer.tryCellAt(x, y);
                if (!cursorCell) return;
                Cell& cell = *cursorCell;
                const std::optional<uint32_t> cursorColor =
                    m_hasResolvedCursorColor ? std::optional<uint32_t>(m_resolvedCursorColor)
                                             : std::nullopt;

                if (!m_cursorDelegate.isEmpty()) {
                    if (detail::isBlankCursorCell(cell)) {
                        cell.setCharacter(m_cursorDelegate.toUtf8());
                        if (cursorColor)
                            cell.fgColor = *cursorColor;
                        else
                            cell.attributes = cell.attributes | TextAttribute::Reversed;
                    } else {
                        detail::paintBlockCursor(cell, cursorColor);
                    }
                } else {
                    detail::paintTextCursor(
                        cell, static_cast<detail::TextCursorShape>(m_cursorShape), cursorColor);
                }
            }
        }
    }
}

} // namespace qmltui
