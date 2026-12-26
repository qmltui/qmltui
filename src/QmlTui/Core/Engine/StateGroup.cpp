#include <QmlTui/Core/Engine/StateGroup.h>
#include <QmlTui/Core/Engine/StateController_p.h>
#include <QmlTui/Core/Engine/State.h>
#include <QmlTui/Core/Engine/Transition.h>
#include <QChildEvent>

namespace qmltui {

StateGroup::StateGroup(QObject* parent)
    : QObject(parent), m_stateController(new StateController(this)) {
    m_stateController->setDefaultTarget(nullptr);
    connect(m_stateController.data(), &StateController::stateChanged, this,
            &StateGroup::stateChanged);
}

StateGroup::~StateGroup() {
    delete m_stateController.data();
}

void StateGroup::childEvent(QChildEvent* event) {
    QObject::childEvent(event);
    if (!event->removed()) return;
    QObject* child = event->child();
    if (child == m_stateController.data()) return;
    if (m_stateController) {
        if (State* state = qobject_cast<State*>(child))
            m_stateController->stateRemoved(state);
        else if (Transition* transition = qobject_cast<Transition*>(child))
            m_stateController->transitionRemoved(transition);
    }
}

QString StateGroup::state() const {
    return m_stateController->state();
}

void StateGroup::setState(const QString& state) {
    m_stateController->setState(state);
}

QQmlListProperty<State> StateGroup::statesProperty() {
    return m_stateController->statesProperty();
}

QQmlListProperty<Transition> StateGroup::transitionsProperty() {
    return m_stateController->transitionsProperty();
}

void StateGroup::classBegin() {
    m_stateController->setComponentComplete(false);
}

void StateGroup::componentComplete() {
    m_stateController->setComponentComplete(true);
    m_stateController->evaluateStateConditions();
}

} // namespace qmltui
