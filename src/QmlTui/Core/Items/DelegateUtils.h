#pragma once

// Internal: shared delegate instantiation, context binding, and model helpers for views.

#include <QmlTui/Core/Items/Item.h>
#include <QmlTui/Core/Items/NumericItemRoles_p.h>

#include <QAbstractItemModel>
#include <QByteArrayView>
#include <QHash>
#include <QMetaProperty>
#include <QJSValue>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlInfo>
#include <QQmlListReference>

namespace qmltui::DelegateUtils {

// True when the property at `propertyIndex` was declared in QML (a plain or
// required `property` of the delegate file or one of its QML base files),
// as opposed to a C++ property of the root type such as Text.text,
// Rectangle.color or Item.enabled. Views publish model data only to the
// former: the latter are the type's own API, usually carry a binding, and a
// role that happens to share the name must not overwrite it.
inline bool isDeclaredInQml(const QObject* object, int propertyIndex) {
    const QMetaObject* meta = object->metaObject();
    while (meta && propertyIndex < meta->propertyOffset())
        meta = meta->superClass();
    // Inline objects with declared members are named "<Type>_QML_<n>", file
    // components "<Name>_QMLTYPE_<n>".
    return meta && QByteArrayView(meta->className()).contains("_QML");
}

inline void setPropertyIfExists(QObject* object, const char* name, const QVariant& value) {
    if (!object) return;
    const int index = object->metaObject()->indexOfProperty(name);
    if (index >= 0 && isDeclaredInQml(object, index))
        object->metaObject()->property(index).write(object, value);
}

// Inspects a delegate instance once and caches its QML-declared writable
// property indexes, whether it needs a full `model`/`modelData` map, and
// which standard numeric roles it declares.
inline void resolveDelegateSchema(const QObject* object, const QQmlComponent* component,
                                  QHash<QString, int>& declaredProperties, quint16& standardMask,
                                  bool& needsModelMap) {
    declaredProperties.clear();
    standardMask = NumericItemRoles::ClaimsNothing;
    needsModelMap = !component || !component->isBound() ||
                    QQmlListReference(const_cast<QQmlComponent*>(component), "choices").isValid();
    if (!object) return;
    const QMetaObject* meta = object->metaObject();
    const int count = meta->propertyCount();
    for (int idx = 0; idx < count; ++idx) {
        const QMetaProperty prop = meta->property(idx);
        if (!prop.isWritable() || !isDeclaredInQml(object, idx)) continue;
        const QByteArrayView name(prop.name());
        declaredProperties.insert(QString::fromUtf8(name), idx);
        if (name == "model" || name == "modelData")
            needsModelMap = true;
        else if (name == "foreground")
            standardMask |= NumericItemRoles::ClaimsForeground;
        else if (name == "background")
            standardMask |= NumericItemRoles::ClaimsBackground;
        else if (name == "textAlignment")
            standardMask |= NumericItemRoles::ClaimsAlignment;
        else if (name == "checkState")
            standardMask |= NumericItemRoles::ClaimsCheckState;
        else if (name == "decoration")
            standardMask |= NumericItemRoles::ClaimsDecoration;
        else if (name == "enabled")
            standardMask |= NumericItemRoles::ClaimsEnabled;
        else if (name == "checkable")
            standardMask |= NumericItemRoles::ClaimsCheckable;
        else if (name == "modelIndex")
            standardMask |= NumericItemRoles::ClaimsModelIndex;
    }
    if (needsModelMap) standardMask = NumericItemRoles::ClaimsAll;
}

inline void writeDeclaredProperty(QObject* object, const QHash<QString, int>& declaredProperties,
                                  const QString& name, const QVariant& value) {
    if (!object) return;
    const auto it = declaredProperties.constFind(name);
    if (it != declaredProperties.cend())
        object->metaObject()->property(it.value()).write(object, value);
}

inline QQmlComponent* resolveDelegate(QQmlComponent* delegate, int row, int column,
                                      const QVariantMap& modelMap) {
    if (!delegate) return nullptr;

    QQmlListReference choices(delegate, "choices");
    if (!choices.isValid()) return delegate;

    const QString roleName = delegate->property("role").toString();
    const QVariant roleValue = !roleName.isEmpty() ? modelMap.value(roleName) : QVariant();

    for (qsizetype choiceIndex = 0; choiceIndex < choices.count(); ++choiceIndex) {
        QObject* choice = choices.at(choiceIndex);
        if (!choice) continue;

        const QVariant choiceRowVar = choice->property("row");
        const QVariant choiceColVar = choice->property("column");
        const int choiceRow = choiceRowVar.isValid() ? choiceRowVar.toInt() : -1;
        const int choiceColumn = choiceColVar.isValid() ? choiceColVar.toInt() : -1;
        const QVariant choiceValue = choice->property("roleValue");

        const bool rowMatches = choiceRow < 0 || choiceRow == row;
        const bool columnMatches = choiceColumn < 0 || choiceColumn == column;
        const bool roleMatches = !choiceValue.isValid() || choiceValue == roleValue;
        if (!rowMatches || !columnMatches || !roleMatches) continue;

        const QVariant prop = choice->property("delegate");
        if (auto* comp = prop.value<QQmlComponent*>()) return comp;
        if (auto* obj = prop.value<QObject*>()) {
            if (auto* comp = qobject_cast<QQmlComponent*>(obj)) return comp;
        }
    }
    return nullptr;
}

inline QQmlContext* delegateContext(Item* item) {
    return item ? item->findChild<QQmlContext*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
}

inline QQmlContext* createContext(QQmlComponent* component, QObject* owner) {
    if (!component || !owner) return nullptr;

    QQmlContext* parentContext = component->creationContext();
    if (component->isBound()) return parentContext;
    if (!parentContext) parentContext = qmlContext(owner);
    if (!parentContext && component->engine()) parentContext = component->engine()->rootContext();
    return parentContext ? new QQmlContext(parentContext, owner) : nullptr;
}

inline void setContextProperty(QQmlComponent* component, QQmlContext* context, const QString& name,
                               const QVariant& value) {
    if (component && context && !component->isBound()) context->setContextProperty(name, value);
}

inline void setContextProperty(QQmlComponent* component, QQmlContext* context, const QString& name,
                               QObject* value) {
    if (component && context && !component->isBound()) context->setContextProperty(name, value);
}

inline bool isReady(QQmlComponent* component, QObject* owner) {
    if (!component) return false;
    QQmlListReference choices(component, "choices");
    if (choices.isValid()) return true;
    if (component->status() == QQmlComponent::Ready) return true;
    if (component->status() == QQmlComponent::Error) qmlWarning(owner) << component->errorString();
    return false;
}

inline Item* finalizeCreatedItem(QQmlComponent* component, QObject* object, QQmlContext* context,
                                 bool ownsContext, Item* parentItem, QObject* owner) {
    if (object && !component->errors().isEmpty()) {
        qmlWarning(owner) << component->errorString();
        delete object;
        if (ownsContext) delete context;
        return nullptr;
    }
    Item* item = qobject_cast<Item*>(object);
    if (!item) {
        if (!component->errors().isEmpty())
            qmlWarning(owner) << component->errorString();
        else if (object)
            qmlWarning(owner) << "Delegate root must derive from QmlTui.Item";
        delete object;
        if (ownsContext) delete context;
        return nullptr;
    }

    item->setParentItem(parentItem);
    item->setParent(parentItem ? static_cast<QObject*>(parentItem) : owner);
    if (ownsContext) context->setParent(item);
    return item;
}

inline Item* createItem(QQmlComponent* component, const QVariantMap& initialProperties,
                        QQmlContext* context, Item* parentItem, QObject* owner) {
    if (!component || !context || !owner) return nullptr;

    const bool ownsContext = context != component->creationContext();
    QObject* object = component->beginCreate(context);
    if (object) {
        QVariantMap filteredProperties;
        const QMetaObject* metaObject = object->metaObject();
        for (auto it = initialProperties.cbegin(); it != initialProperties.cend(); ++it) {
            const int idx = metaObject->indexOfProperty(it.key().toUtf8().constData());
            // Only QML-declared properties (required or plain) receive model
            // data: an initial property replaces the binding, so writing a
            // C++ property such as Text.text would discard the delegate's own
            // `text:` expression. Read-only ones (Item's "children") would make
            // setInitialProperties() warn for every delegate it creates.
            if (idx >= 0 && metaObject->property(idx).isWritable() && isDeclaredInQml(object, idx))
                filteredProperties.insert(it.key(), it.value());
        }
        component->setInitialProperties(object, filteredProperties);
        component->completeCreate();
    }
    return finalizeCreatedItem(component, object, context, ownsContext, parentItem, owner);
}

template <typename PopulateFn>
inline Item* createItemWithSchema(QQmlComponent* component, QQmlContext* context, Item* parentItem,
                                  QObject* owner, bool& schemaResolved,
                                  QHash<QString, int>& declaredProperties, quint16& standardMask,
                                  bool& needsModelMap, PopulateFn&& populate) {
    if (!component || !context || !parentItem || !owner) return nullptr;

    const bool ownsContext = context != component->creationContext();
    QObject* object = component->beginCreate(context);
    if (object) {
        if (!schemaResolved) {
            resolveDelegateSchema(object, component, declaredProperties, standardMask,
                                  needsModelMap);
            schemaResolved = true;
        }
        QVariantMap initialProperties;
        populate(initialProperties);
        QVariantMap filteredProperties;
        for (auto it = initialProperties.cbegin(); it != initialProperties.cend(); ++it) {
            if (declaredProperties.contains(it.key()))
                filteredProperties.insert(it.key(), it.value());
        }
        component->setInitialProperties(object, filteredProperties);
        component->completeCreate();
    }
    return finalizeCreatedItem(component, object, context, ownsContext, parentItem, owner);
}

// Non-owning view over a flat model source (list, QAbstractItemModel, or count).
struct FlatRowSource {
    const QVariantList* listValues = nullptr;
    QAbstractItemModel* model = nullptr;
    QModelIndex rootIndex;
    const QHash<int, QString>* roleMap = nullptr;
    quint16 claimedNames = NumericItemRoles::ClaimsNothing;

    bool hasListRow(int index) const {
        return listValues && !listValues->isEmpty() && index >= 0 && index < listValues->size();
    }
    bool isCountModel() const { return (!listValues || listValues->isEmpty()) && !model; }
};

inline QVariantMap extractVariantMap(const QVariant& value) {
    QVariant normalized = value;
    if (normalized.userType() == QMetaType::fromType<QJSValue>().id())
        normalized = normalized.value<QJSValue>().toVariant();
    return normalized.canConvert<QVariantMap>() ? normalized.toMap() : QVariantMap{};
}

inline void extractFlatRow(const FlatRowSource& source, int index, QVariant& outRowValue,
                           QVariantMap& outRowValues) {
    if (source.hasListRow(index)) {
        outRowValue = source.listValues->at(index);
        outRowValues = extractVariantMap(outRowValue);
    } else if (source.model) {
        const QModelIndex modelIndex = source.model->index(index, 0, source.rootIndex);
        if (source.roleMap) {
            for (auto it = source.roleMap->cbegin(); it != source.roleMap->cend(); ++it)
                outRowValues.insert(it.value(), source.model->data(modelIndex, it.key()));
        }
        NumericItemRoles::apply(source.model, modelIndex, outRowValues, true, source.claimedNames);
        outRowValue = outRowValues;
    }
}

inline void populateBoundFlatRowInitialProps(const FlatRowSource& source, int index,
                                             const QHash<QString, int>& declaredProperties,
                                             quint16 standardMask, bool needsModelMap,
                                             QVariantMap& initialProps) {
    if (declaredProperties.contains(QStringLiteral("index")))
        initialProps.insert(QStringLiteral("index"), index);
    if (source.hasListRow(index)) {
        const QVariant& rowValue = source.listValues->at(index);
        if (needsModelMap) {
            initialProps.insert(QStringLiteral("model"), rowValue);
            initialProps.insert(QStringLiteral("modelData"), rowValue);
        }
        const QVariantMap map = extractVariantMap(rowValue);
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            if (declaredProperties.contains(it.key())) initialProps.insert(it.key(), it.value());
        }
    } else if (source.model) {
        const QModelIndex modelIndex = source.model->index(index, 0, source.rootIndex);
        if (needsModelMap) {
            QVariantMap rowValues;
            if (source.roleMap) {
                for (auto it = source.roleMap->cbegin(); it != source.roleMap->cend(); ++it)
                    rowValues.insert(it.value(), source.model->data(modelIndex, it.key()));
            }
            NumericItemRoles::apply(source.model, modelIndex, rowValues, true, source.claimedNames);
            initialProps.insert(QStringLiteral("model"), rowValues);
            initialProps.insert(QStringLiteral("modelData"), rowValues);
            for (auto it = rowValues.cbegin(); it != rowValues.cend(); ++it) {
                if (declaredProperties.contains(it.key()))
                    initialProps.insert(it.key(), it.value());
            }
        } else {
            if (source.roleMap) {
                for (auto it = source.roleMap->cbegin(); it != source.roleMap->cend(); ++it) {
                    if (declaredProperties.contains(it.value())) {
                        initialProps.insert(it.value(), source.model->data(modelIndex, it.key()));
                    }
                }
            }
            if (standardMask != 0) {
                NumericItemRoles::apply(source.model, modelIndex, initialProps, true,
                                        source.claimedNames, standardMask);
            }
        }
    } else if (needsModelMap) {
        initialProps.insert(QStringLiteral("model"), index);
        initialProps.insert(QStringLiteral("modelData"), index);
    }
}

inline Item* createFlatRowItem(QQmlComponent* delegate, const FlatRowSource& source, int index,
                               Item* parentItem, QObject* owner, bool& schemaResolved,
                               QHash<QString, int>& declaredProperties, quint16& standardMask,
                               bool& needsModelMap, QQmlContext** outUnboundContext = nullptr) {
    if (outUnboundContext) *outUnboundContext = nullptr;
    if (!delegate || !parentItem || !owner) return nullptr;

    const bool isChooser = QQmlListReference(delegate, "choices").isValid();
    if (delegate->isBound() && !isChooser) {
        if (!isReady(delegate, owner)) return nullptr;
        QQmlContext* context = createContext(delegate, owner);
        if (!context) return nullptr;
        return createItemWithSchema(
            delegate, context, parentItem, owner, schemaResolved, declaredProperties, standardMask,
            needsModelMap, [&](QVariantMap& initialProps) {
                populateBoundFlatRowInitialProps(source, index, declaredProperties, standardMask,
                                                 needsModelMap, initialProps);
            });
    }

    QVariant rowValue;
    QVariantMap rowValues;
    extractFlatRow(source, index, rowValue, rowValues);

    QQmlComponent* component = resolveDelegate(delegate, index, 0, rowValues);
    if (!isReady(component, owner)) return nullptr;
    QQmlContext* context = createContext(component, owner);
    if (!context) return nullptr;

    QVariantMap initialProps;
    initialProps.insert(QStringLiteral("index"), index);
    setContextProperty(component, context, QStringLiteral("index"), index);
    const QVariant modelVal = source.isCountModel() ? QVariant(index) : rowValue;
    initialProps.insert(QStringLiteral("model"), modelVal);
    initialProps.insert(QStringLiteral("modelData"), modelVal);
    setContextProperty(component, context, QStringLiteral("model"), modelVal);
    setContextProperty(component, context, QStringLiteral("modelData"), modelVal);
    for (auto it = rowValues.cbegin(); it != rowValues.cend(); ++it) {
        initialProps.insert(it.key(), it.value());
        setContextProperty(component, context, it.key(), it.value());
    }

    Item* item = createItem(component, initialProps, context, parentItem, owner);
    if (outUnboundContext && item && !component->isBound()) *outUnboundContext = context;
    return item;
}

inline void rebindFlatRowItem(Item* item, QQmlComponent* delegate, const FlatRowSource& source,
                              int index, bool schemaResolved,
                              const QHash<QString, int>& declaredProperties, quint16 standardMask,
                              bool needsModelMap, bool writeIndex) {
    if (!item || !delegate) return;

    if (delegate->isBound() && schemaResolved) {
        if (writeIndex)
            writeDeclaredProperty(item, declaredProperties, QStringLiteral("index"), index);
        if (source.hasListRow(index)) {
            const QVariant& rowValue = source.listValues->at(index);
            if (needsModelMap) {
                writeDeclaredProperty(item, declaredProperties, QStringLiteral("model"), rowValue);
                writeDeclaredProperty(item, declaredProperties, QStringLiteral("modelData"),
                                      rowValue);
            }
            const QVariantMap rowValues = extractVariantMap(rowValue);
            for (auto it = rowValues.cbegin(); it != rowValues.cend(); ++it)
                writeDeclaredProperty(item, declaredProperties, it.key(), it.value());
        } else if (source.model) {
            const QModelIndex modelIndex = source.model->index(index, 0, source.rootIndex);
            if (needsModelMap) {
                QVariantMap rowValues;
                if (source.roleMap) {
                    for (auto it = source.roleMap->cbegin(); it != source.roleMap->cend(); ++it)
                        rowValues.insert(it.value(), source.model->data(modelIndex, it.key()));
                }
                NumericItemRoles::apply(source.model, modelIndex, rowValues, true,
                                        source.claimedNames);
                writeDeclaredProperty(item, declaredProperties, QStringLiteral("model"), rowValues);
                writeDeclaredProperty(item, declaredProperties, QStringLiteral("modelData"),
                                      rowValues);
                for (auto it = rowValues.cbegin(); it != rowValues.cend(); ++it)
                    writeDeclaredProperty(item, declaredProperties, it.key(), it.value());
            } else {
                if (source.roleMap) {
                    for (auto it = source.roleMap->cbegin(); it != source.roleMap->cend(); ++it) {
                        const auto propIt = declaredProperties.constFind(it.value());
                        if (propIt != declaredProperties.cend()) {
                            item->metaObject()
                                ->property(propIt.value())
                                .write(item, source.model->data(modelIndex, it.key()));
                        }
                    }
                }
                if (standardMask != 0) {
                    QVariantMap standard;
                    NumericItemRoles::apply(source.model, modelIndex, standard, true,
                                            source.claimedNames, standardMask);
                    for (auto it = standard.cbegin(); it != standard.cend(); ++it)
                        writeDeclaredProperty(item, declaredProperties, it.key(), it.value());
                }
            }
        } else if (needsModelMap) {
            writeDeclaredProperty(item, declaredProperties, QStringLiteral("model"), index);
            writeDeclaredProperty(item, declaredProperties, QStringLiteral("modelData"), index);
        }
        return;
    }

    QVariant rowValue;
    QVariantMap rowValues;
    extractFlatRow(source, index, rowValue, rowValues);
    QQmlComponent* component = resolveDelegate(delegate, index, 0, rowValues);
    QQmlContext* context = delegateContext(item);
    if (writeIndex) {
        setContextProperty(component, context, QStringLiteral("index"), index);
        setPropertyIfExists(item, "index", index);
    }
    const QVariant modelVal = source.isCountModel() ? QVariant(index) : rowValue;
    setContextProperty(component, context, QStringLiteral("model"), modelVal);
    setContextProperty(component, context, QStringLiteral("modelData"), modelVal);
    setPropertyIfExists(item, "model", modelVal);
    setPropertyIfExists(item, "modelData", modelVal);
    for (auto it = rowValues.cbegin(); it != rowValues.cend(); ++it) {
        setContextProperty(component, context, it.key(), it.value());
        setPropertyIfExists(item, it.key().toUtf8().constData(), it.value());
    }
}

// Flat views show one level of a model. Warn once when the level shown has
// nested rows that the view will silently skip.
inline void warnIfNested(QAbstractItemModel* model, const QModelIndex& root, QObject* owner,
                         bool& warned) {
    if (warned || !model) return;
    const QModelIndex first = model->index(0, 0, root);
    if (!first.isValid() || !model->hasChildren(first)) return;
    warned = true;
    qmlWarning(owner) << owner->metaObject()->className()
                      << ": model has nested rows; this view shows one level. "
                         "Use TreeView, or set rootIndex to show a subtree.";
}

// Drives lazily populated models (canFetchMore/fetchMore). Keeps fetching
// while the shown window still reaches the end of the loaded rows and the
// model grows synchronously; an asynchronous model continues through its own
// rowsInserted, which brings the caller back here. `fetching` is the caller's
// re-entrancy guard, `lastShown()` the highest row index it currently shows
// (-1 for none) and `threshold` how close to the end counts as "at the end".
template <typename LastShownFn>
inline void fetchMoreIfNeeded(QAbstractItemModel* model, const QModelIndex& parent, int threshold,
                              bool& fetching, LastShownFn lastShown) {
    if (!model || fetching) return;
    fetching = true;
    for (int guard = 0; guard < 4096; ++guard) {
        const int count = model->rowCount(parent);
        if (!model->canFetchMore(parent) || lastShown() + 1 + threshold < count) break;
        model->fetchMore(parent);
        if (model->rowCount(parent) == count) break;
    }
    fetching = false;
}

// TreeView's historical contract: a name the delegate does not declare is
// published as a dynamic property; a declared one is written; a C++ property
// of the root type is left alone.
inline void setDelegateProperty(QObject* object, const char* name, const QVariant& value) {
    if (!object) return;
    const int index = object->metaObject()->indexOfProperty(name);
    if (index < 0)
        object->setProperty(name, value);
    else if (isDeclaredInQml(object, index))
        object->metaObject()->property(index).write(object, value);
}

constexpr int MaxMaterializedModelItems = 10000;

inline bool unpackStaticModel(const QVariant& modelVariant, int& modelCount,
                              QVariantList& listValues) {
    if (!modelVariant.isValid() || modelVariant.isNull()) return false;
    if (modelVariant.userType() == qMetaTypeId<QJSValue>()) {
        const QJSValue value = modelVariant.value<QJSValue>();
        if (value.isArray()) {
            const int length =
                std::clamp(value.property("length").toInt(), 0, MaxMaterializedModelItems);
            listValues.reserve(length);
            for (int index = 0; index < length; ++index)
                listValues.append(value.property(index).toVariant());
            modelCount = static_cast<int>(listValues.size());
            return true;
        }
        if (value.isNumber()) {
            modelCount = std::clamp(value.toInt(), 0, MaxMaterializedModelItems);
            return true;
        }
        const QVariant v = value.toVariant();
        if (v.typeId() == QMetaType::QVariantList || v.canConvert<QVariantList>()) {
            listValues = v.toList().mid(0, MaxMaterializedModelItems);
            modelCount = static_cast<int>(listValues.size());
            return true;
        }
        return false;
    }
    if (modelVariant.typeId() == QMetaType::QVariantList ||
        modelVariant.typeId() == QMetaType::QStringList ||
        modelVariant.canConvert<QVariantList>()) {
        listValues = modelVariant.toList().mid(0, MaxMaterializedModelItems);
        modelCount = static_cast<int>(listValues.size());
        return true;
    }
    if (modelVariant.canConvert<QStringList>()) {
        const QStringList strList = modelVariant.toStringList();
        const int length =
            std::clamp(static_cast<int>(strList.size()), 0, MaxMaterializedModelItems);
        listValues.reserve(length);
        for (int index = 0; index < length; ++index)
            listValues.append(strList.at(index));
        modelCount = length;
        return true;
    }
    if (modelVariant.typeId() == QMetaType::Int || modelVariant.typeId() == QMetaType::UInt ||
        modelVariant.typeId() == QMetaType::Double || modelVariant.canConvert<int>()) {
        modelCount = std::clamp(modelVariant.toInt(), 0, MaxMaterializedModelItems);
        return true;
    }
    return false;
}

} // namespace qmltui::DelegateUtils
