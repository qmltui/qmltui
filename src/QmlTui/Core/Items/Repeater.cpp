#include <QmlTui/Core/Items/Repeater.h>
#include <QmlTui/Core/Items/DelegateUtils.h>
#include <QmlTui/Core/Items/ModelSignalConnections_p.h>
#include <QmlTui/Core/Items/NumericItemRoles_p.h>
#include <QQmlEngine>
#include <QQmlContext>
#include <QJSValue>
#include <QAbstractItemModel>
#include <utility>

namespace qmltui {

using DelegateUtils::setPropertyIfExists;

Repeater::Repeater(QObject* parent) : Item(parent) {
    setItemFlag(ItemFlag::NonPaintingContainer);
    setVisible(false); // Repeater itself is not visible, it just injects children
}

Repeater::~Repeater() {
    disconnectModelSignals();
    clearItems();
}

void Repeater::setRootIndex(const QModelIndex& rootIndex) {
    if (m_rootIndex == rootIndex) return;
    m_rootIndex = rootIndex;
    m_nestedWarned = false;
    emit rootIndexChanged();
    if (qobject_cast<QAbstractItemModel*>(m_objectModel.data())) generateItems();
}

void Repeater::setModel(const QVariant& model) {
    if (m_model == model) return;
    m_nestedWarned = false;
    disconnectModelSignals();
    if (m_objectModel) disconnect(m_objectModel, nullptr, this, nullptr);
    ++m_modelGeneration;
    m_model = model;
    m_objectModel = model.canConvert<QObject*>() ? model.value<QObject*>() : nullptr;
    if (m_objectModel) {
        connect(m_objectModel, &QObject::destroyed, this, [this]() {
            m_objectModel.clear();
            m_model.clear();
            clearItems();
            emit modelChanged();
        });
    }
    emit modelChanged();
    generateItems();
}

void Repeater::setDelegate(QQmlComponent* delegate) {
    if (m_delegate == delegate) return;
    if (m_delegate) disconnect(m_delegate, nullptr, this, nullptr);
    m_delegate = delegate;
    m_delegateProperties.clear();
    m_delegateStandardMask = 0;
    m_delegateSchemaResolved = false;
    m_delegateNeedsModelMap = true;
    if (m_delegate) {
        connect(m_delegate, &QObject::destroyed, this, [this]() {
            m_delegate.clear();
            m_delegateProperties.clear();
            m_delegateStandardMask = 0;
            m_delegateSchemaResolved = false;
            m_delegateNeedsModelMap = true;
            clearItems();
            emit delegateChanged();
        });
        connect(m_delegate, &QQmlComponent::statusChanged, this,
                [this](QQmlComponent::Status status) {
                    if (status == QQmlComponent::Ready)
                        generateItems();
                    else if (status == QQmlComponent::Error)
                        DelegateUtils::isReady(m_delegate, this);
                });
    }
    emit delegateChanged();
    generateItems();
}

void Repeater::clearItems() {
    // Detach created-item storage before deleting delegates so re-entrant
    // ChildRemoved observers never inspect freed pointers.
    const auto items = std::exchange(m_createdItems, {});
    m_contexts.clear();
    m_roleMap.clear();
    m_claimedNames = 0;
    for (Item* item : items) {
        if (item) {
            item->setParentItem(nullptr);
            delete item;
        }
    }
}

void Repeater::disconnectModelSignals() {
    ModelSignalConnections::disconnectAll(m_modelConnections);
}

void Repeater::generateItems() {
    clearItems();
    disconnectModelSignals();
    if (!DelegateUtils::isReady(m_delegate, this)) return;

    Item* parentVis = parentItem();
    if (!parentVis) return;

    QVariantList list;
    int count = 0;
    const bool isStatic = DelegateUtils::unpackStaticModel(m_model, count, list);

    if (isStatic) {
        const bool hasList = !list.isEmpty();
        const int total = hasList ? static_cast<int>(list.size()) : count;
        for (int i = 0; i < total; ++i) {
            const QVariant itemVal = hasList ? list.at(i) : QVariant(i);
            const QVariantMap rowValues =
                hasList ? DelegateUtils::extractVariantMap(itemVal) : QVariantMap{};

            QVariantMap resolverMap = rowValues;
            resolverMap.insert(QStringLiteral("index"), i);
            resolverMap.insert(QStringLiteral("modelData"), itemVal);
            QQmlComponent* comp = DelegateUtils::resolveDelegate(m_delegate, i, 0, resolverMap);
            if (!DelegateUtils::isReady(comp, this)) {
                m_createdItems.append(nullptr);
                m_contexts.append(nullptr);
                continue;
            }

            QQmlContext* context = DelegateUtils::createContext(comp, this);
            if (!context) {
                m_createdItems.append(nullptr);
                m_contexts.append(nullptr);
                continue;
            }

            QVariantMap initialProps;
            initialProps[QStringLiteral("index")] = i;
            initialProps[QStringLiteral("model")] = itemVal;
            initialProps[QStringLiteral("modelData")] = itemVal;

            DelegateUtils::setContextProperty(comp, context, QStringLiteral("index"), i);
            DelegateUtils::setContextProperty(comp, context, QStringLiteral("model"), itemVal);
            DelegateUtils::setContextProperty(comp, context, QStringLiteral("modelData"), itemVal);

            for (auto it = rowValues.cbegin(); it != rowValues.cend(); ++it) {
                initialProps[it.key()] = it.value();
                DelegateUtils::setContextProperty(comp, context, it.key(), it.value());
            }

            Item* item = DelegateUtils::createItem(comp, initialProps, context, parentVis, this);
            m_createdItems.append(item);
            m_contexts.append(item && !comp->isBound() ? context : nullptr);
        }
    } else if (auto* model = qobject_cast<QAbstractItemModel*>(m_model.value<QObject*>())) {
        DelegateUtils::warnIfNested(model, m_rootIndex, this, m_nestedWarned);
        m_roleMap.clear();
        const QHash<int, QByteArray> roles = model->roleNames();
        for (auto it = roles.cbegin(); it != roles.cend(); ++it) {
            m_roleMap.insert(it.key(), QString::fromUtf8(it.value()));
        }
        m_claimedNames = NumericItemRoles::claimedNames(model);

        ModelSignalConnections::connectGuardedFlatRowSignals(
            m_modelConnections, model, this, m_objectModel, m_modelGeneration, m_rootIndex,
            [this](QAbstractItemModel* liveModel, int firstRow, int lastRow,
                   const QList<int>& changedRoles) {
                for (int row = firstRow; row <= lastRow; ++row) {
                    if (row < 0 || row >= m_createdItems.size()) continue;
                    Item* item = m_createdItems.at(row);
                    if (!item) continue;
                    QQmlContext* ctx = (row < m_contexts.size()) ? m_contexts.at(row) : nullptr;
                    ModelSignalConnections::updateDelegateRowData(
                        item, m_delegate, ctx, liveModel, liveModel->index(row, 0, m_rootIndex),
                        m_roleMap, changedRoles, m_delegateSchemaResolved, m_delegateNeedsModelMap,
                        m_delegateProperties, m_claimedNames, m_delegateStandardMask);
                }
                markDirty();
            },
            [this](QAbstractItemModel* liveModel, int first, int last) {
                onRowsInserted(liveModel, first, last);
            },
            [this](int first, int last) { onRowsRemoved(first, last); },
            [this](int first, int last, int destination) { onRowsMoved(first, last, destination); },
            [this]() { generateItems(); }, [this]() { generateItems(); });

        const int rowCount = (std::max)(0, model->rowCount(m_rootIndex));
        for (int i = 0; i < rowCount; ++i)
            instantiateModelRow(model, i, parentVis, true);
    }
    parentVis->reorderChildItemsAfter(this, m_createdItems);
    maybeFetchMore();
}

void Repeater::instantiateModelRow(QAbstractItemModel* model, int row, Item* parentVis,
                                   bool append) {
    const auto recordRow = [this, row, append](Item* item, QQmlContext* context) {
        if (append) {
            m_createdItems.append(item);
            m_contexts.append(context);
        } else {
            m_createdItems.insert(row, item);
            m_contexts.insert(row, context);
        }
    };

    if (!m_delegate) {
        recordRow(nullptr, nullptr);
        return;
    }

    const DelegateUtils::FlatRowSource source{nullptr, model, m_rootIndex, &m_roleMap,
                                              m_claimedNames};
    QQmlContext* unboundContext = nullptr;
    Item* item = DelegateUtils::createFlatRowItem(
        m_delegate, source, row, parentVis, this, m_delegateSchemaResolved, m_delegateProperties,
        m_delegateStandardMask, m_delegateNeedsModelMap, &unboundContext);
    recordRow(item, unboundContext);
}

void Repeater::maybeFetchMore() {
    auto* model = qobject_cast<QAbstractItemModel*>(m_objectModel.data());
    if (!model) return;
    // A Repeater instantiates every row, so it also loads every row.
    DelegateUtils::fetchMoreIfNeeded(model, m_rootIndex, 0, m_fetching,
                                     [this] { return int(m_createdItems.size()) - 1; });
}

static void reindexRange(const QList<Item*>& items, const QList<QQmlContext*>& contexts,
                         int startRow) {
    for (int row = startRow; row < contexts.size(); ++row) {
        if (contexts[row]) contexts[row]->setContextProperty(QStringLiteral("index"), row);
        if (row < items.size() && items[row]) setPropertyIfExists(items[row], "index", row);
    }
}

void Repeater::onRowsInserted(QAbstractItemModel* model, int first, int last) {
    if (!model || first < 0 || first > last) return;
    Item* parentVis = parentItem();
    if (!parentVis || !m_delegate) return;

    if (m_roleMap.isEmpty()) {
        const QHash<int, QByteArray> roles = model->roleNames();
        for (auto it = roles.cbegin(); it != roles.cend(); ++it) {
            m_roleMap.insert(it.key(), QString::fromUtf8(it.value()));
        }
        m_claimedNames = NumericItemRoles::claimedNames(model);
    }

    for (int i = first; i <= last; ++i)
        instantiateModelRow(model, i, parentVis, false);

    reindexRange(m_createdItems, m_contexts, last + 1);
    parentVis->reorderChildItemsAfter(this, m_createdItems);
    markDirty();
    maybeFetchMore();
}

void Repeater::onRowsRemoved(int first, int last) {
    if (first < 0 || first > last) return;
    for (int i = last; i >= first; --i) {
        Item* item = i >= 0 && i < m_createdItems.size() ? m_createdItems.takeAt(i) : nullptr;
        QQmlContext* context = i >= 0 && i < m_contexts.size() ? m_contexts.takeAt(i) : nullptr;
        if (item) {
            item->setParentItem(nullptr);
            delete item;
        } else {
            delete context;
        }
    }

    reindexRange(m_createdItems, m_contexts, first);
    markDirty();
}

void Repeater::onRowsMoved(int first, int last, int destination) {
    if (first < 0 || last < first || last >= m_createdItems.size()) return;
    QList<Item*> movedItems;
    QList<QQmlContext*> movedContexts;
    for (int row = first; row <= last; ++row) {
        movedItems.append(m_createdItems.takeAt(first));
        movedContexts.append(m_contexts.takeAt(first));
    }
    int insertion = destination > first ? destination - movedItems.size() : destination;
    insertion = std::clamp(insertion, 0, static_cast<int>(m_createdItems.size()));
    for (int index = 0; index < movedItems.size(); ++index) {
        m_createdItems.insert(insertion + index, movedItems[index]);
        m_contexts.insert(insertion + index, movedContexts[index]);
    }
    reindexRange(m_createdItems, m_contexts, 0);
    if (Item* parentVis = parentItem()) parentVis->reorderChildItemsAfter(this, m_createdItems);
    markDirty();
}

} // namespace qmltui
