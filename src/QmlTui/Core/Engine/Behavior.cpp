#include <QmlTui/Core/Engine/Behavior.h>
#include <QmlTui/Core/Engine/QmlPrivateBridge_p.h>
#include <QmlTui/Core/Primitives/Color.h>
#include <QmlTui/Core/Primitives/ColorVariant_p.h>

namespace qmltui {

Behavior::Behavior(QObject* parent) : QObject(parent) {}

void Behavior::setAnimation(Animation* anim) {
    if (m_animation == anim) return;
    if (m_animation && m_animation->running()) {
        m_animation->stop();
    }
    if (m_animationDestroyed) {
        disconnect(m_animationDestroyed);
        m_animationDestroyed = {};
    }
    m_animation = anim;
    if (m_animation) {
        m_animationDestroyed = connect(m_animation, &QObject::destroyed, this, [this]() {
            m_animationDestroyed = {};
            m_animation.clear();
            emit animationChanged();
        });
    }
    emit animationChanged();

    if (m_animation && m_property.isValid()) {
        PropertyAnimation* propAnim = qobject_cast<PropertyAnimation*>(m_animation);
        if (propAnim) {
            propAnim->setTarget(m_property.object());
            propAnim->setProperty(m_property.name());
        }
    }
}

void Behavior::setTarget(const QQmlProperty& property) {
    m_property = property;

    if (m_animation && m_property.isValid()) {
        PropertyAnimation* propAnim = qobject_cast<PropertyAnimation*>(m_animation);
        if (propAnim) {
            propAnim->setTarget(m_property.object());
            propAnim->setProperty(m_property.name());
        }
    }
}

void Behavior::write(const QVariant& value) {
    if (!m_property.isValid()) return;

    QVariant currentVal = m_property.read();
    if (currentVal == value) return;

    if (m_property.propertyType() == QMetaType::fromType<Color>().id()) {
        const Color c1 = detail::extractColorFromVariant(currentVal);
        const Color c2 = detail::extractColorFromVariant(value);
        if (c1.isValid() && c2.isValid() && c1 == c2) return;
    }

    if (!m_animation) {
        writePropertyBypassingInterceptor(m_property, value);
        return;
    }

    PropertyAnimation* propAnim = qobject_cast<PropertyAnimation*>(m_animation);
    if (propAnim) {
        if (propAnim->running()) {
            propAnim->stop();
        }

        propAnim->setTarget(m_property.object());
        propAnim->setProperty(m_property.name());
        propAnim->setFrom(currentVal);
        propAnim->setTo(value);
        propAnim->start();
    } else {
        writePropertyBypassingInterceptor(m_property, value);
    }
}

} // namespace qmltui
