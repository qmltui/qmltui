#include <QmlTui/Core/Engine/StateController_p.h>
#include <QmlTui/Core/Engine/State.h>
#include <QmlTui/Core/Engine/PropertyChanges_p.h>
#include <QmlTui/Core/Engine/Transition.h>
#include <QmlTui/Core/Engine/Animation.h>
#include <QmlTui/Core/Primitives/Color.h>
#include <QmlTui/Core/Primitives/ColorVariant_p.h>
#include <QChildEvent>
#include <QQmlInfo>
#include <QQmlProperty>
#include <QQmlContext>
#include <QThreadStorage>

namespace qmltui {

namespace {

QThreadStorage<QMap<CanonicalProperty, StateController*>>& propertyOwnerStorage() {
    static QThreadStorage<QMap<CanonicalProperty, StateController*>> owners;
    return owners;
}

QMap<CanonicalProperty, StateController*>& propertyOwners() {
    return propertyOwnerStorage().localData();
}

struct ResolvedProperty {
    CanonicalProperty key;
    QObject* target = nullptr;
};

ResolvedProperty resolveCanonicalProperty(QObject* target, const QString& name) {
    ResolvedProperty result;
    result.target = target;
    result.key.targetId = reinterpret_cast<quintptr>(target);
    result.key.name = name;

    if (target && !name.isEmpty()) {
        QQmlProperty prop(target, name);
        if (prop.isValid()) {
            QPointer<QObject> aliasTarget;
            QString aliasName;
            if (resolvePropertyAlias(prop, aliasTarget, aliasName) && aliasTarget) {
                result.target = aliasTarget.data();
                result.key.targetId = reinterpret_cast<quintptr>(result.target);
                result.key.name = aliasName;
                return result;
            }
            result.target = prop.object();
            result.key.targetId = reinterpret_cast<quintptr>(result.target);
            result.key.name = prop.name();
        }
    }

    return result;
}

} // namespace

StateController::StateController(QObject* parent) : QObject(parent) {}

StateController::~StateController() {
    releaseAllOwnership();
    for (const QPointer<Animation>& anim : m_runningTransitionAnimations) {
        if (anim) {
            anim->stop();
            delete anim.data();
        }
    }
    m_runningTransitionAnimations.clear();
}

void StateController::releaseAllOwnership() {
    if (propertyOwnerStorage().hasLocalData()) {
        QMap<CanonicalProperty, StateController*>& owners = propertyOwners();
        for (const CanonicalProperty& prop : m_ownedProperties) {
            if (owners.value(prop) == this) {
                owners.remove(prop);
            }
        }
    }
    m_ownedProperties.clear();
}

void StateController::watchTarget(QObject* target) {
    if (!target || m_watchedTargets.contains(target)) return;
    m_watchedTargets.insert(target);
    connect(target, &QObject::destroyed, this, &StateController::handleTargetDestroyed);
}

void StateController::handleTargetDestroyed(QObject* obj) {
    m_watchedTargets.remove(obj);
    const quintptr deadId = reinterpret_cast<quintptr>(obj);
    for (qsizetype i = m_runningTransitionAnimations.size() - 1; i >= 0; --i) {
        Animation* anim = m_runningTransitionAnimations.at(i).data();
        if (!anim) {
            m_runningTransitionAnimations.removeAt(i);
            continue;
        }
        auto* pAnim = qobject_cast<PropertyAnimation*>(anim);
        if (pAnim && (!pAnim->target() || pAnim->target() == obj)) {
            m_runningTransitionAnimations.removeAt(i);
            anim->stop();
            delete anim;
        }
    }
    for (auto it = m_baseRecords.begin(); it != m_baseRecords.end();) {
        if (it.key().targetId == deadId)
            it = m_baseRecords.erase(it);
        else
            ++it;
    }
    for (auto it = m_revertingBaseRecords.begin(); it != m_revertingBaseRecords.end();) {
        if (it.key().targetId == deadId)
            it = m_revertingBaseRecords.erase(it);
        else
            ++it;
    }
    const bool hasOwnerMap = propertyOwnerStorage().hasLocalData();
    for (auto it = m_ownedProperties.begin(); it != m_ownedProperties.end();) {
        if (it->targetId == deadId) {
            if (hasOwnerMap && propertyOwners().value(*it) == this) propertyOwners().remove(*it);
            it = m_ownedProperties.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = m_appliedCustomProperties.begin(); it != m_appliedCustomProperties.end(); ++it) {
        QSet<CanonicalProperty>& keys = it.value();
        for (auto kit = keys.begin(); kit != keys.end();) {
            if (kit->targetId == deadId)
                kit = keys.erase(kit);
            else
                ++kit;
        }
    }
}

void StateController::childEvent(QChildEvent* event) {
    QObject::childEvent(event);
    if (!event->removed()) return;
    QObject* child = event->child();
    bool removedState = false;
    for (qsizetype i = m_statesList.size() - 1; i >= 0; --i) {
        const QPointer<State>& entry = m_statesList.at(i);
        if (entry.isNull() || static_cast<QObject*>(entry.data()) == child) {
            if (State* liveState = entry.data()) disconnectStateChanges(liveState);
            m_statesList.removeAt(i);
            removedState = true;
        }
    }
    for (qsizetype i = m_transitionsList.size() - 1; i >= 0; --i) {
        const QPointer<Transition>& entry = m_transitionsList.at(i);
        if (entry.isNull() || static_cast<QObject*>(entry.data()) == child) {
            m_transitionsList.removeAt(i);
        }
    }
    if (removedState) evaluateStateConditions();
}

void StateController::setDefaultTarget(QObject* target) {
    m_defaultTarget = target;
}

void StateController::setComponentComplete(bool complete) {
    m_componentComplete = complete;
}

QQmlListProperty<State> StateController::statesProperty() {
    return QQmlListProperty<State>(this, nullptr, &StateController::appendState,
                                   &StateController::stateCount, &StateController::stateAt,
                                   &StateController::clearStates);
}

void StateController::appendState(QQmlListProperty<State>* list, State* state) {
    auto* self = qobject_cast<StateController*>(list->object);
    if (self && state) {
        state->setParent(self);
        self->m_statesList.append(state);
        connect(state, &State::whenChanged, self, &StateController::evaluateStateConditions);

        for (PropertyChanges* pc : state->propertyChangesList()) {
            connect(pc, &PropertyChanges::propertiesChanged, self,
                    [self, pc]() { self->handlePropertiesChanged(pc); });
            connect(pc, &PropertyChanges::targetChanged, self,
                    [self, pc]() { self->handleTargetChanged(pc); });
        }

        self->evaluateStateConditions();
    }
}

qsizetype StateController::stateCount(QQmlListProperty<State>* list) {
    auto* self = qobject_cast<StateController*>(list->object);
    return self ? self->m_statesList.size() : 0;
}

State* StateController::stateAt(QQmlListProperty<State>* list, qsizetype index) {
    auto* self = qobject_cast<StateController*>(list->object);
    return (self && index >= 0 && index < self->m_statesList.size())
               ? self->m_statesList.at(index).data()
               : nullptr;
}

void StateController::clearStates(QQmlListProperty<State>* list) {
    auto* self = qobject_cast<StateController*>(list->object);
    if (self) {
        const QList<QPointer<State>> states = self->m_statesList;
        self->m_statesList.clear();
        for (const QPointer<State>& state : states) {
            if (state) {
                self->disconnectStateChanges(state.data());
                if (state->parent() == self) state->setParent(nullptr);
            }
        }
        self->evaluateStateConditions();
    }
}

QQmlListProperty<Transition> StateController::transitionsProperty() {
    return QQmlListProperty<Transition>(
        this, nullptr, &StateController::appendTransition, &StateController::transitionCount,
        &StateController::transitionAt, &StateController::clearTransitions);
}

void StateController::appendTransition(QQmlListProperty<Transition>* list, Transition* transition) {
    auto* self = qobject_cast<StateController*>(list->object);
    if (self && transition) {
        transition->setParent(self);
        self->m_transitionsList.append(transition);
    }
}

qsizetype StateController::transitionCount(QQmlListProperty<Transition>* list) {
    auto* self = qobject_cast<StateController*>(list->object);
    return self ? self->m_transitionsList.size() : 0;
}

Transition* StateController::transitionAt(QQmlListProperty<Transition>* list, qsizetype index) {
    auto* self = qobject_cast<StateController*>(list->object);
    return (self && index >= 0 && index < self->m_transitionsList.size())
               ? self->m_transitionsList.at(index).data()
               : nullptr;
}

void StateController::clearTransitions(QQmlListProperty<Transition>* list) {
    auto* self = qobject_cast<StateController*>(list->object);
    if (self) {
        const QList<QPointer<Transition>> transitions = self->m_transitionsList;
        self->m_transitionsList.clear();
        for (const QPointer<Transition>& transition : transitions) {
            if (transition && transition->parent() == self) transition->setParent(nullptr);
        }
    }
}

void StateController::disconnectStateChanges(State* state) {
    if (!state) return;
    for (PropertyChanges* pc : state->propertyChangesList()) {
        if (pc) {
            disconnect(pc, nullptr, this, nullptr);
            m_appliedMaps.remove(pc);
            m_appliedTargets.remove(pc);
            m_appliedCustomProperties.remove(pc);
        }
    }
    disconnect(state, nullptr, this, nullptr);
}

void StateController::captureBaseRecord(const CanonicalProperty& key, QObject* target,
                                        bool restore) {
    watchTarget(target);
    if (!m_baseRecords.contains(key)) {
        BasePropertyRecord rec;
        rec.target = target;
        rec.name = key.name;
        rec.restore = restore;
        rec.baseBinding = SavedBinding::takeFrom(target, key.name);
        rec.hadBinding = static_cast<bool>(rec.baseBinding);
        rec.baseValue = target->property(key.name.toUtf8().constData());
        m_baseRecords.insert(key, rec);
    } else if (!restore) {
        m_baseRecords[key].restore = false;
    }
    propertyOwners().insert(key, this);
    m_ownedProperties.insert(key);
}

void StateController::releasePropertyOwnership(const CanonicalProperty& key) {
    if (propertyOwnerStorage().hasLocalData() && propertyOwners().value(key) == this)
        propertyOwners().remove(key);
    m_ownedProperties.remove(key);
}

void StateController::stateRemoved(State* state) {
    if (!state) return;
    disconnectStateChanges(state);
    m_statesList.removeIf(
        [state](const QPointer<State>& s) { return s.isNull() || s.data() == state; });
    evaluateStateConditions();
}

void StateController::transitionRemoved(Transition* transition) {
    if (!transition) return;
    m_transitionsList.removeIf([transition](const QPointer<Transition>& t) {
        return t.isNull() || t.data() == transition;
    });
}

void StateController::evaluateStateConditions() {
    if (!m_componentComplete) return;

    State* activeWhenState = nullptr;
    for (const QPointer<State>& state : m_statesList) {
        State* s = state.data();
        if (s && s->when()) {
            activeWhenState = s;
            break;
        }
    }

    if (activeWhenState) {
        m_isAutomatic = true;
        m_evaluatingWhenConditions = true;
        setState(activeWhenState->name());
        m_evaluatingWhenConditions = false;
    } else {
        if (m_isAutomatic) {
            m_isAutomatic = false;
            m_evaluatingWhenConditions = true;
            setState(QString());
            m_evaluatingWhenConditions = false;
        }
        // If not automatically selected, the user manually set a state:
        // unrelated when condition changes must not clear it!
    }
}

void StateController::setState(const QString& newState) {
    if (!m_evaluatingWhenConditions) {
        m_isAutomatic = false;
    }

    m_pendingState = newState;
    if (m_updatingState) return;

    struct StateGuard {
        bool& flag;
        ~StateGuard() { flag = false; }
    } guard{m_updatingState};
    m_updatingState = true;

    while (m_pendingState) {
        const QString requestedState = std::move(*m_pendingState);
        m_pendingState.reset();
        if (m_stateName != requestedState) {
            applyState(requestedState);
        }
    }
}

void StateController::collectCustomOverrides(
    PropertyChanges* pc, QMap<CanonicalProperty, PropertyOverride>& outOverrides,
    QSet<CanonicalProperty>* outAppliedKeys) {
    if (!pc || !pc->d_func() || !pc->d_func()->hasCustomBindings) return;

    pc->d_func()->decode();
    for (const DecodedBinding& b : pc->d_func()->decodedBindings) {
        QObject* baseTarget = pc->target() ? pc->target() : defaultTarget();
        if (!pc->target() && b.propertyName.contains(QLatin1Char('.'))) {
            const QString firstPart = b.propertyName.section(QLatin1Char('.'), 0, 0);
            if (baseTarget && !firstPart.isEmpty() && !firstPart.at(0).isUpper() &&
                baseTarget->metaObject()->indexOfProperty(firstPart.toUtf8().constData()) < 0) {
                baseTarget = nullptr;
            }
        }
        if (!baseTarget && !b.propertyName.contains(QLatin1Char('.'))) {
            qmlWarning(pc) << "PropertyChanges inside StateGroup requires explicit target "
                              "or ID-qualified property";
            continue;
        }

        QQmlContext* rawContext = qmlContext(pc);
        if (!rawContext && parent()) rawContext = qmlContext(parent());
        if (!rawContext && baseTarget) rawContext = qmlContext(baseTarget);

        QQmlProperty prop = createQmlProperty(baseTarget, b.propertyName, rawContext);
        if (!prop.isValid()) {
            qmlWarning(pc) << "Cannot assign to non-existent property \"" << b.propertyName << "\"";
            continue;
        }
        if (!prop.isWritable()) {
            qmlWarning(pc) << "Cannot assign to read-only property \"" << b.propertyName << "\"";
            continue;
        }

        const ResolvedProperty resolved = resolveCanonicalProperty(prop.object(), prop.name());
        if (!resolved.target) continue;
        PropertyOverride override;
        override.target = resolved.target;
        override.name = resolved.key.name;
        override.restore = pc->restoreEntryValues();

        if (b.isExpression) {
            evaluateDecodedBinding(pc, b, prop, rawContext, override.value, override.binding,
                                   override.isBinding);
        } else {
            override.value = b.literalValue;
            override.isBinding = false;
        }

        outOverrides.insert(resolved.key, override);
        if (outAppliedKeys) outAppliedKeys->insert(resolved.key);
    }
}

void StateController::collectOverridesForState(
    State* state, QMap<CanonicalProperty, PropertyOverride>& outOverrides,
    StagedAppliedChanges& staged) {
    if (!state) return;

    for (PropertyChanges* pc : state->propertyChangesList()) {
        if (!pc) continue;

        if (!pc->properties().isEmpty() && pc->d_func() && pc->d_func()->hasCustomBindings) {
            qmlWarning(pc) << "Cannot mix properties map and direct assignments in PropertyChanges";
            continue;
        }

        if (pc->d_func() && pc->d_func()->hasCustomBindings) {
            staged.targets[pc] = pc->target() ? pc->target() : defaultTarget();
            QSet<CanonicalProperty> appliedKeys;
            collectCustomOverrides(pc, outOverrides, &appliedKeys);
            staged.customProperties[pc] = appliedKeys;
            continue;
        }

        // Process legacy properties map
        QObject* target = pc->target() ? pc->target() : defaultTarget();
        if (!target) {
            if (!pc->properties().isEmpty()) {
                qmlWarning(pc) << "PropertyChanges inside StateGroup requires explicit target";
            }
            continue;
        }

        const QVariantMap props = pc->properties();
        staged.maps[pc] = props;
        staged.targets[pc] = target;
        for (auto it = props.begin(); it != props.end(); ++it) {
            const QString propName = it.key();
            const QVariant val = it.value();

            QQmlContext* rawContext = qmlContext(pc);
            if (!rawContext && parent()) rawContext = qmlContext(parent());
            if (!rawContext && target) rawContext = qmlContext(target);

            QQmlProperty prop = createQmlProperty(target, propName, rawContext);
            if (!prop.isValid()) {
                qmlWarning(pc) << "Cannot assign to non-existent property \"" << propName << "\"";
                continue;
            }
            if (!prop.isWritable()) {
                qmlWarning(pc) << "Cannot assign to read-only property \"" << propName << "\"";
                continue;
            }
            const ResolvedProperty resolved = resolveCanonicalProperty(prop.object(), prop.name());
            if (!resolved.target) continue;
            PropertyOverride override;
            override.target = resolved.target;
            override.name = resolved.key.name;
            override.value = val;
            override.restore = pc->restoreEntryValues();
            override.isBinding = false;
            outOverrides.insert(resolved.key, override);
        }
    }
}

void StateController::handlePropertiesChanged(PropertyChanges* pc) {
    if (!pc) return;

    // Check if the state containing this PropertyChanges is currently active
    bool isActive = false;
    for (const QPointer<State>& state : m_statesList) {
        if (state && state->name() == m_stateName) {
            if (state->propertyChangesList().contains(pc)) {
                isActive = true;
                break;
            }
        }
    }
    if (!isActive) return;

    if (pc->d_func() && pc->d_func()->isExplicit) {
        // explicit: true freezes advanced map values until reentry
        return;
    }

    QObject* target = pc->target() ? pc->target() : defaultTarget();
    if (!target) return;

    const QVariantMap oldMap = m_appliedMaps.value(pc);
    const QVariantMap newMap = pc->properties();
    QVariantMap committedMap;

    for (auto it = oldMap.begin(); it != oldMap.end(); ++it) {
        if (!newMap.contains(it.key())) {
            const ResolvedProperty resolved = resolveCanonicalProperty(target, it.key());
            revertProperty(resolved.key);
            m_baseRecords.remove(resolved.key);
            releasePropertyOwnership(resolved.key);
        }
    }

    QQmlContext* rawContext = qmlContext(pc);
    if (!rawContext && parent()) rawContext = qmlContext(parent());
    if (!rawContext && target) rawContext = qmlContext(target);

    for (auto it = newMap.begin(); it != newMap.end(); ++it) {
        const QString propName = it.key();
        QQmlProperty prop = createQmlProperty(target, propName, rawContext);
        if (!prop.isValid()) {
            qmlWarning(pc) << "Cannot assign to non-existent property \"" << propName << "\"";
            continue;
        }
        if (!prop.isWritable()) {
            qmlWarning(pc) << "Cannot assign to read-only property \"" << propName << "\"";
            continue;
        }
        const ResolvedProperty resolved = resolveCanonicalProperty(prop.object(), prop.name());
        if (!resolved.target) continue;
        if (propertyOwners().contains(resolved.key) &&
            propertyOwners().value(resolved.key) != this) {
            qmlWarning(pc) << "Cannot update PropertyChanges: property " << resolved.key.name
                           << " is owned by another StateGroup/Item";
            continue;
        }
        committedMap.insert(propName, it.value());
        if (!oldMap.contains(propName)) {
            captureBaseRecord(resolved.key, resolved.target, pc->restoreEntryValues());
            installOrWriteProperty(resolved.target, resolved.key.name, it.value(), false,
                                   SavedBinding());
        } else if (oldMap.value(propName) != it.value()) {
            installOrWriteProperty(resolved.target, resolved.key.name, it.value(), false,
                                   SavedBinding());
        }
    }
    m_appliedMaps[pc] = committedMap;
}

void StateController::handleTargetChanged(PropertyChanges* pc) {
    if (!pc || m_stateName.isEmpty()) return;
    if (!m_appliedTargets.contains(pc)) return;

    bool isActive = false;
    for (const QPointer<State>& state : m_statesList) {
        if (state && state->name() == m_stateName && state->propertyChangesList().contains(pc)) {
            isActive = true;
            break;
        }
    }
    if (!isActive) return;

    QObject* oldTarget = m_appliedTargets.value(pc).data();
    QObject* newTarget = pc->target() ? pc->target() : defaultTarget();
    if (oldTarget == newTarget) return;

    m_appliedTargets[pc] = newTarget;

    if (pc->d_func() && pc->d_func()->hasCustomBindings) {
        const QSet<CanonicalProperty> oldKeys = m_appliedCustomProperties.take(pc);
        for (const CanonicalProperty& oldKey : oldKeys) {
            for (qsizetype i = m_runningTransitionAnimations.size() - 1; i >= 0; --i) {
                Animation* anim = m_runningTransitionAnimations.at(i).data();
                if (!anim) {
                    m_runningTransitionAnimations.removeAt(i);
                    continue;
                }
                auto* pAnim = qobject_cast<PropertyAnimation*>(anim);
                if (pAnim && reinterpret_cast<quintptr>(pAnim->target()) == oldKey.targetId &&
                    pAnim->property() == oldKey.name) {
                    m_runningTransitionAnimations.removeAt(i);
                    anim->stop();
                    delete anim;
                }
            }
            revertProperty(oldKey);
            m_baseRecords.remove(oldKey);
            releasePropertyOwnership(oldKey);
        }

        if (newTarget) {
            QMap<CanonicalProperty, PropertyOverride> newOverrides;
            collectCustomOverrides(pc, newOverrides);
            QSet<CanonicalProperty> committedKeys;
            for (auto it = newOverrides.begin(); it != newOverrides.end(); ++it) {
                const CanonicalProperty& canon = it.key();
                const PropertyOverride& override = it.value();
                if (!override.target) continue;
                if (propertyOwners().contains(canon) && propertyOwners().value(canon) != this) {
                    qmlWarning(pc) << "Cannot retarget PropertyChanges: property " << canon.name
                                   << " is owned by another StateGroup/Item";
                    continue;
                }
                captureBaseRecord(canon, override.target.data(), override.restore);
                committedKeys.insert(canon);
                installOrWriteProperty(override.target.data(), canon.name, override.value,
                                       override.isBinding, override.binding);
            }
            m_appliedCustomProperties[pc] = committedKeys;
        }
        return;
    }

    const QVariantMap props = m_appliedMaps.value(pc, pc->properties());

    if (oldTarget) {
        for (auto it = props.begin(); it != props.end(); ++it) {
            const ResolvedProperty resolved = resolveCanonicalProperty(oldTarget, it.key());
            revertProperty(resolved.key);
            m_baseRecords.remove(resolved.key);
            releasePropertyOwnership(resolved.key);
        }
    }

    QVariantMap committedMap;
    if (newTarget) {
        QQmlContext* rawContext = qmlContext(pc);
        if (!rawContext && parent()) rawContext = qmlContext(parent());
        if (!rawContext) rawContext = qmlContext(newTarget);

        const QVariantMap requestedProps = pc->properties();
        for (auto it = requestedProps.begin(); it != requestedProps.end(); ++it) {
            const QString propName = it.key();
            QQmlProperty prop = createQmlProperty(newTarget, propName, rawContext);
            if (!prop.isValid()) {
                qmlWarning(pc) << "Cannot assign to non-existent property \"" << propName << "\"";
                continue;
            }
            if (!prop.isWritable()) {
                qmlWarning(pc) << "Cannot assign to read-only property \"" << propName << "\"";
                continue;
            }
            const ResolvedProperty resolved = resolveCanonicalProperty(prop.object(), prop.name());
            if (!resolved.target) continue;
            if (propertyOwners().contains(resolved.key) &&
                propertyOwners().value(resolved.key) != this) {
                qmlWarning(pc) << "Cannot retarget PropertyChanges: property " << resolved.key.name
                               << " is owned by another StateGroup/Item";
                continue;
            }
            committedMap.insert(propName, it.value());
            captureBaseRecord(resolved.key, resolved.target, pc->restoreEntryValues());
            installOrWriteProperty(resolved.target, resolved.key.name, it.value(), false,
                                   SavedBinding());
        }
    }
    m_appliedMaps[pc] = committedMap;
}

void StateController::revertProperty(const CanonicalProperty& key, Transition* transitionObj,
                                     QSet<CanonicalProperty>* animatedProperties) {
    auto it = m_baseRecords.find(key);
    if (it == m_baseRecords.end()) return;

    const BasePropertyRecord rec = it.value();
    if (!rec.target || !rec.restore) return;

    if (transitionObj && animatedProperties) {
        PropertyOverride revertOverride;
        revertOverride.target = rec.target;
        revertOverride.name = rec.name;
        revertOverride.value = rec.baseValue;
        revertOverride.binding = rec.baseBinding;
        revertOverride.isBinding = rec.hadBinding;
        revertOverride.restore = rec.restore;
        applyOverride(key, revertOverride, transitionObj, *animatedProperties, true, &rec);
        return;
    }

    restoreOrWriteProperty(rec.target.data(), rec.name, rec.baseValue, rec.hadBinding,
                           rec.baseBinding);
}

void StateController::applyOverride(const CanonicalProperty& key, const PropertyOverride& override,
                                    Transition* transitionObj,
                                    QSet<CanonicalProperty>& animatedProperties, bool isRevert,
                                    const BasePropertyRecord* revertRecord) {
    if (!override.target) return;

    QObject* targetObj = override.target.data();
    QString propName = override.name;
    QQmlProperty prop(targetObj, propName);
    const int colorTypeId = QMetaType::fromType<Color>().id();
    const bool isColorProperty = (prop.propertyType() == colorTypeId);

    QVariant fromVal = targetObj->property(propName.toUtf8().constData());
    QVariant toVal = override.value;

    // Check if matching transition animation exists
    PropertyAnimation* matchedAnim = nullptr;
    if (transitionObj) {
        for (const QPointer<Animation>& anim : transitionObj->animationsList()) {
            if (!anim) continue;
            auto* pAnim = qobject_cast<PropertyAnimation*>(anim.data());
            if (!pAnim) continue;
            if (pAnim->target() && pAnim->target() != targetObj) continue;
            if (!pAnim->property().isEmpty() && pAnim->property() != propName) continue;

            bool isColorAnim = (qobject_cast<ColorAnimation*>(pAnim) != nullptr);
            bool isNumberAnim = (qobject_cast<NumberAnimation*>(pAnim) != nullptr);

            if (isColorAnim) {
                bool looksLikeColor =
                    isColorProperty ||
                    propName.contains(QLatin1String("color"), Qt::CaseInsensitive) ||
                    (toVal.userType() == QMetaType::QString &&
                     toVal.toString().startsWith(QLatin1Char('#'))) ||
                    toVal.userType() == colorTypeId;
                if (!looksLikeColor) continue;
            } else if (isNumberAnim) {
                bool isNumeric =
                    (toVal.userType() == QMetaType::Int || toVal.userType() == QMetaType::Double ||
                     toVal.userType() == QMetaType::Float ||
                     toVal.userType() == QMetaType::LongLong ||
                     toVal.userType() == QMetaType::ULongLong);
                if (!isNumeric) continue;
            }
            matchedAnim = pAnim;
            break;
        }
    }

    // Endpoint equality check: do not allocate transition animation for unchanged endpoints
    bool endpointsEqual = (fromVal == toVal);
    if (!endpointsEqual && (isColorProperty || fromVal.metaType() == QMetaType::fromType<Color>() ||
                            toVal.metaType() == QMetaType::fromType<Color>() ||
                            qobject_cast<ColorAnimation*>(matchedAnim) != nullptr)) {
        const Color c1 = detail::extractColorFromVariant(fromVal);
        const Color c2 = detail::extractColorFromVariant(toVal);
        if (c1.isValid() && c2.isValid() && c1 == c2) endpointsEqual = true;
    }

    if (matchedAnim && !endpointsEqual && matchedAnim->duration() > 0) {
        animatedProperties.insert(key);

        PropertyAnimation* newAnim = nullptr;
        if (qobject_cast<ColorAnimation*>(matchedAnim)) {
            newAnim = new ColorAnimation(this);
        } else if (qobject_cast<NumberAnimation*>(matchedAnim)) {
            newAnim = new NumberAnimation(this);
        } else {
            newAnim = new PropertyAnimation(this);
        }

        newAnim->setDuration(matchedAnim->duration());
        newAnim->setEasing(matchedAnim->easing());
        newAnim->setLoops(matchedAnim->loops());
        newAnim->setTarget(targetObj);
        newAnim->setProperty(propName);
        newAnim->setFrom(fromVal);
        newAnim->setTo(toVal);

        SavedBinding destBinding = override.isBinding ? override.binding : SavedBinding();
        if (isRevert && revertRecord) {
            m_revertingBaseRecords.insert(key, *revertRecord);
        }
        connect(newAnim, &Animation::finished, this,
                [this, newAnim, prop, key, destBinding, toVal, isRevert]() mutable {
                    m_runningTransitionAnimations.removeOne(newAnim);
                    newAnim->deleteLater();
                    if (isRevert) {
                        m_revertingBaseRecords.remove(key);
                        releasePropertyOwnership(key);
                    }
                    if (prop.isValid() && prop.object() != nullptr) {
                        if (destBinding) {
                            // Attach and reevaluate destination binding at transition completion
                            destBinding.installOn(prop);
                        } else {
                            // Commit the exact destination value (preserving Color::Transparent,
                            // Color::Invalid, and ANSI palette tags) bypassing Behavior.
                            writePropertyBypassingInterceptor(prop, toVal);
                        }
                    }
                });

        removeBindingFromProperty(prop);
        m_runningTransitionAnimations.append(newAnim);
        newAnim->start();
    } else if (isRevert) {
        restoreOrWriteProperty(targetObj, propName, toVal, override.isBinding, override.binding);
    } else {
        // Not animated or endpoint equal
        installOrWriteProperty(targetObj, propName, toVal, override.isBinding, override.binding);
    }
}

void StateController::applyState(const QString& newState) {
    const QString oldState = m_stateName;
    State* newStateObj = nullptr;
    for (const QPointer<State>& s : m_statesList) {
        if (!s) continue;
        if (s->name() == newState) newStateObj = s.data();
    }

    // 1. Collect requested overrides for newState
    QMap<CanonicalProperty, PropertyOverride> requestedOverrides;
    StagedAppliedChanges staged;
    if (newStateObj) {
        collectOverridesForState(newStateObj, requestedOverrides, staged);
    }

    // 2. Preflight Ownership Check
    for (const CanonicalProperty& canon : requestedOverrides.keys()) {
        if (propertyOwners().contains(canon) && propertyOwners().value(canon) != this) {
            qmlWarning(m_defaultTarget ? m_defaultTarget.data() : this)
                << "Cannot apply state " << newState << ": property " << canon.name
                << " is owned by another StateGroup/Item";
            return; // Reject entire activation, leave current state intact!
        }
    }

    // Preflight passed! Commit tracking tables, update state name, and notify.
    for (auto it = staged.maps.cbegin(); it != staged.maps.cend(); ++it)
        m_appliedMaps.insert(it.key(), it.value());
    for (auto it = staged.targets.cbegin(); it != staged.targets.cend(); ++it)
        m_appliedTargets.insert(it.key(), it.value());
    for (auto it = staged.customProperties.cbegin(); it != staged.customProperties.cend(); ++it)
        m_appliedCustomProperties.insert(it.key(), it.value());

    m_stateName = newState;
    emit stateChanged(m_stateName);

    // 3. Stop running transition animations
    for (const QPointer<Animation>& anim : m_runningTransitionAnimations) {
        if (anim) {
            anim->stop();
            delete anim.data();
        }
    }
    m_runningTransitionAnimations.clear();

    // Reconcile any interrupted reverse-to-base transitions before evaluating the new state.
    if (!m_revertingBaseRecords.isEmpty()) {
        const QMap<CanonicalProperty, BasePropertyRecord> interrupted =
            std::move(m_revertingBaseRecords);
        m_revertingBaseRecords.clear();
        for (auto it = interrupted.cbegin(); it != interrupted.cend(); ++it) {
            const CanonicalProperty& canon = it.key();
            const BasePropertyRecord& rec = it.value();
            if (!rec.target) {
                releasePropertyOwnership(canon);
                continue;
            }
            if (requestedOverrides.contains(canon)) {
                if (!m_baseRecords.contains(canon)) {
                    m_baseRecords.insert(canon, rec);
                }
            } else {
                if (rec.restore) {
                    restoreOrWriteProperty(rec.target.data(), rec.name, rec.baseValue,
                                           rec.hadBinding, rec.baseBinding);
                }
                releasePropertyOwnership(canon);
            }
        }
    }

    // 4. Find matching transition
    Transition* transitionObj = nullptr;
    for (const QPointer<Transition>& t : m_transitionsList) {
        if (t && t->matches(oldState, newState)) {
            transitionObj = t.data();
            break;
        }
    }

    // 5. Properties to revert (present in m_baseRecords, but NOT requested by newStateObj)
    QSet<CanonicalProperty> animatedProperties;
    QList<CanonicalProperty> toRevert;
    for (const CanonicalProperty& canon : m_baseRecords.keys()) {
        if (!requestedOverrides.contains(canon)) {
            toRevert.append(canon);
        }
    }

    for (const CanonicalProperty& canon : toRevert) {
        revertProperty(canon, transitionObj, &animatedProperties);
        m_baseRecords.remove(canon);
        if (!animatedProperties.contains(canon)) releasePropertyOwnership(canon);
    }

    for (auto it = requestedOverrides.begin(); it != requestedOverrides.end(); ++it) {
        const CanonicalProperty& canon = it.key();
        const PropertyOverride& override = it.value();
        if (!override.target) continue;

        captureBaseRecord(canon, override.target.data(), override.restore);
        applyOverride(canon, override, transitionObj, animatedProperties);
    }

    for (auto it = m_baseRecords.begin(); it != m_baseRecords.end();) {
        if (it.value().target.isNull()) {
            releasePropertyOwnership(it.key());
            it = m_baseRecords.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace qmltui
