#include <QmlTui/Core/Items/MouseArea.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Engine/Clock_p.h>
#include <QMetaMethod>

namespace qmltui {

MouseArea::MouseArea(QObject* parent) : Item(parent) {
    setItemFlag(ItemFlag::NonPaintingContainer);
    setItemFlag(ItemFlag::IgnoresParentPadding, true);
    connect(this, &Item::parentChanged, this, &MouseArea::updateMotionRegistration);
    // An ancestor's reparenting (a Repeater inserting its finished delegate)
    // changes the resolved terminal without this item's own parentChanged
    // firing; without this the motion registration is missed for good.
    connect(this, &Item::ancestryChanged, this, &MouseArea::updateMotionRegistration);
    connect(this, &Item::visibleChanged, this, &MouseArea::updateContainsMouse);
    connect(this, &Item::enabledChanged, this, &MouseArea::updateContainsMouse);
    connect(this, &Item::visibleChanged, this, &MouseArea::resetPressWhenInert);
    connect(this, &Item::enabledChanged, this, &MouseArea::resetPressWhenInert);
}

MouseArea::~MouseArea() {
    if (m_motionTerminal) m_motionTerminal->setMouseMotionRequested(this, false);
}

void MouseArea::setHoverEnabled(bool enabled) {
    if (m_hoverEnabled == enabled) return;
    m_hoverEnabled = enabled;
    updateMotionRegistration();
    emit hoverEnabledChanged();
}

void MouseArea::updateMotionRegistration() {
    Terminal* requestedTerminal = m_hoverEnabled ? terminal() : nullptr;
    if (m_motionTerminal == requestedTerminal) return;
    if (m_motionTerminal) {
        m_motionTerminal->setMouseMotionRequested(this, false);
        disconnect(m_hoverConnection);
    }
    m_motionTerminal = requestedTerminal;
    if (m_motionTerminal) {
        m_motionTerminal->setMouseMotionRequested(this, true);
        m_hoverConnection = connect(m_motionTerminal, &Terminal::hoveredItemChanged, this,
                                    &MouseArea::updateContainsMouse);
    }
    updateContainsMouse();
}

// The router hit-tests the deepest item under the pointer and publishes it as
// Terminal::hoveredItem; this area contains the mouse when that item is the
// area itself or one of its descendants.
void MouseArea::updateContainsMouse() {
    bool inside = false;
    if (m_hoverEnabled && m_motionTerminal && isEffectivelyVisible() && isEffectivelyEnabled()) {
        if (Item* hovered = m_motionTerminal->hoveredItem()) inside = hovered->isDescendantOf(this);
    }
    if (m_containsMouse == inside) return;
    m_containsMouse = inside;
    QPointer<MouseArea> self(this);
    emit containsMouseChanged();
    if (!self) return;
    if (inside)
        emit entered();
    else
        emit exited();
}

void MouseArea::setMousePosition(int x, int y) {
    bool changed = false;
    if (m_mouseX != x) {
        m_mouseX = x;
        emit mouseXChanged();
        changed = true;
    }
    if (m_mouseY != y) {
        m_mouseY = y;
        emit mouseYChanged();
        changed = true;
    }
    if (changed) {
        markDirty();
    }
}

void MouseArea::setAcceptedButtons(Qt::MouseButtons buttons) {
    if (m_acceptedButtons == buttons) return;
    m_acceptedButtons = buttons;
    m_lastClickTimeMs = -1;
    m_lastClickButton = Qt::NoButton;
    emit acceptedButtonsChanged();
}

void MouseArea::setDoubleClickInterval(int intervalMs) {
    if (m_doubleClickInterval == intervalMs) return;
    m_doubleClickInterval = intervalMs;
    if (m_doubleClickInterval <= 0) {
        m_lastClickTimeMs = -1;
        m_lastClickButton = Qt::NoButton;
    }
    emit doubleClickIntervalChanged();
}

void MouseArea::setPressedButtons(Qt::MouseButtons buttons) {
    if (m_pressedButtons == buttons) return;
    const bool wasPressed = isPressed();
    m_pressedButtons = buttons;
    emit pressedButtonsChanged();
    if (wasPressed != isPressed()) emit pressedChanged();
}

void MouseArea::updateContainsPress(bool inside) {
    const bool value = isPressed() && inside;
    if (m_containsPress == value) return;
    m_containsPress = value;
    emit containsPressChanged();
}

void MouseArea::resetPressWhenInert() {
    if (isEffectivelyVisible() && isEffectivelyEnabled()) return;
    m_lastClickTimeMs = -1;
    m_lastClickButton = Qt::NoButton;
    m_activePressButton = Qt::NoButton;
    m_suppressNextClick = false;
    setPressedButtons(Qt::NoButton);
    updateContainsPress(false);
}

void MouseArea::mousePressEvent(MouseEvent* event) {
    const Qt::MouseButton button = event->button();
    if (!(m_acceptedButtons & button)) {
        return; // not ours: the event stays unaccepted for items behind
    }
    QPointer<MouseArea> self(this);
    const int ex = event->x();
    const int ey = event->y();
    setMousePosition(ex, ey);
    if (!self) return;
    const Qt::MouseButtons previousButtons = m_pressedButtons;
    setPressedButtons(m_pressedButtons | button);
    if (!self) return;
    updateContainsPress(true); // a press is hit-tested, so it is inside
    if (!self) return;
    // Accepted up front, as in Qt Quick; a handler can set accepted = false
    // to pass the press through to items behind.
    event->setAccepted(true);
    emit pressed(event);
    if (!self) return;
    if (!event->isAccepted()) {
        setPressedButtons(previousButtons);
        if (self && !isPressed()) {
            updateContainsPress(false);
        }
        return;
    }

    m_activePressButton = button;
    m_suppressNextClick = false;

    const qint64 now = Clock::instance()->elapsed();
    const qint64 delta = m_lastClickTimeMs >= 0 ? (now - m_lastClickTimeMs) : -1;
    const bool isDoubleClick = m_doubleClickInterval > 0 && m_lastClickTimeMs >= 0 && delta >= 0 &&
                               delta <= m_doubleClickInterval && button == m_lastClickButton &&
                               ex == m_lastClickX && ey == m_lastClickY;
    if (isDoubleClick) {
        static const QMetaMethod doubleClickedSignal =
            QMetaMethod::fromSignal(&MouseArea::doubleClicked);
        if (isSignalConnected(doubleClickedSignal)) {
            m_lastClickTimeMs = -1;
            m_lastClickButton = Qt::NoButton;
            event->setAccepted(true);
            emit doubleClicked(event);
            if (self && event->isAccepted()) {
                m_suppressNextClick = true;
            }
        }
    }
}

void MouseArea::mouseReleaseEvent(MouseEvent* event) {
    const Qt::MouseButton button = event->button();
    // A legacy release reports no button; it ends whatever press is held.
    const bool endsPress = button == Qt::NoButton ? isPressed() : m_pressedButtons.testFlag(button);
    if (!endsPress) {
        return;
    }
    const Qt::MouseButton releasedButton = button != Qt::NoButton ? button : m_activePressButton;
    const int ex = event->x();
    const int ey = event->y();
    QPointer<MouseArea> self(this);
    setMousePosition(ex, ey);
    if (!self) return;
    setPressedButtons(button == Qt::NoButton ? Qt::MouseButtons(Qt::NoButton)
                                             : m_pressedButtons & ~Qt::MouseButtons(button));
    if (!self) return;
    if (!isPressed()) {
        m_activePressButton = Qt::NoButton;
        updateContainsPress(false);
        if (!self) return;
    }
    event->setAccepted(true);
    emit released(event);
    if (!self) return;
    const bool suppressClick = m_suppressNextClick;
    m_suppressNextClick = false;
    if (!event->isAccepted()) {
        m_lastClickTimeMs = -1;
        m_lastClickButton = Qt::NoButton;
        return;
    }
    if (ex >= 0 && ex < width() && ey >= 0 && ey < height()) {
        if (!suppressClick) {
            m_lastClickTimeMs = Clock::instance()->elapsed();
            m_lastClickButton = releasedButton;
            m_lastClickX = ex;
            m_lastClickY = ey;
            emit clicked(event);
        }
    } else {
        m_lastClickTimeMs = -1;
        m_lastClickButton = Qt::NoButton;
    }
}

void MouseArea::mouseMoveEvent(MouseEvent* event) {
    const bool buttonMotion = event->isMotion() && event->button() != Qt::NoButton;
    if (!event->isMotion() || buttonMotion || m_hoverEnabled) {
        setMousePosition(event->x(), event->y());
    }
    if (isPressed()) {
        updateContainsPress(event->x() >= 0 && event->x() < width() && event->y() >= 0 &&
                            event->y() < height());
        event->setAccepted(true);
    }
}

void MouseArea::wheelEvent(MouseEvent* event) {
    static const QMetaMethod wheelSignal = QMetaMethod::fromSignal(&MouseArea::wheel);
    if (!isSignalConnected(wheelSignal)) {
        return; // no handler: a scrolling container behind keeps the event
    }
    setMousePosition(event->x(), event->y());
    // Accepted up front, as in Qt Quick; a handler can set accepted = false
    // to let the event through after inspecting it.
    event->setAccepted(true);
    emit wheel(event);
}

} // namespace qmltui
