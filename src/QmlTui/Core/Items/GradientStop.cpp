#include <QmlTui/Core/Items/GradientStop.h>

namespace qmltui {

GradientStop::GradientStop(QObject* parent) : QObject(parent) {}

void GradientStop::setPosition(qreal pos) {
    if (qFuzzyCompare(m_position + 1.0, pos + 1.0)) return;
    m_position = pos;
    emit positionChanged();
    emit updated();
}

void GradientStop::setColor(Color color) {
    if (m_color == color) return;
    m_color = color;
    m_resolvedColor = Color::resolve(m_color, 0xFFFFFFFF);
    emit colorChanged();
    emit updated();
}

} // namespace qmltui
