// Side-by-side model/view benchmark comparing QmlTui against Qt Quick and Qt
// Widgets over the same QAbstractListModel (100k flat rows) and a 3-level
// hierarchical QAbstractItemModel (100k tree nodes) with equivalent viewport
// capacity (24 visible rows, or 4x24 cells for GridView).
//
// Usage: benchmark_view_compare [--rows N] [--steps N] [--json <path>]

#include <QAbstractItemModel>
#include <QAbstractListModel>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

#include <QmlTui/Core/Items/GridView.h>
#include <QmlTui/Core/Items/ListView.h>
#include <QmlTui/Core/Items/Repeater.h>
#include <QmlTui/Core/Items/TableView.h>
#include <QmlTui/Core/Items/TreeView.h>
#include <QmlTui/Core/Primitives/Cell.h>
#include "../TestPaint.h"

#ifdef QMLTUI_BENCHMARK_HAS_QUICK
#include <QGuiApplication>
#include <QImage>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QSGRendererInterface>
#endif

#ifdef QMLTUI_BENCHMARK_HAS_WIDGETS
#include <QApplication>
#include <QFrame>
#include <QHeaderView>
#include <QImage>
#include <QListView>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTreeView>
#endif

namespace {

constexpr int kTerminalCols = 80;
constexpr int kTerminalRows = 24;
constexpr int kPixelWidth = 640;
constexpr int kRowHeightPx = 20;
constexpr int kPixelHeight = kTerminalRows * kRowHeightPx; // 480 px = 24 rows

double percentileUs(std::vector<qint64> values, double fraction) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const auto idx = static_cast<size_t>(
        std::clamp<double>(std::ceil(values.size() * fraction) - 1.0, 0.0, values.size() - 1.0));
    return values[idx] / 1000.0;
}

qint64 percentileInt(std::vector<qint64> values, double fraction) {
    if (values.empty()) return 0;
    std::sort(values.begin(), values.end());
    const auto idx = static_cast<size_t>(
        std::clamp<double>(std::ceil(values.size() * fraction) - 1.0, 0.0, values.size() - 1.0));
    return values[idx];
}

int warmUpCount(int steps) {
    return std::min(20, std::max(1, steps / 5));
}

// Flat 1-column model shared across QmlTui, Qt Quick, and Qt Widgets views.
// Counts data() calls to verify that scrolling and mutations fetch visible rows.
class CountModel final : public QAbstractListModel {
public:
    explicit CountModel(int count) : m_count(count) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : m_count;
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) return {};
        ++reads;
        if (role != Qt::DisplayRole) return {};
        return QVariant(QStringLiteral("Row %1").arg(index.row() + m_generation));
    }

    QHash<int, QByteArray> roleNames() const override { return {{Qt::DisplayRole, "display"}}; }

    void touch(int row) {
        ++m_generation;
        const QModelIndex idx = index(row, 0);
        emit dataChanged(idx, idx, {Qt::DisplayRole});
    }

    mutable qint64 reads = 0;

private:
    int m_count = 0;
    int m_generation = 0;
};

// Zero-allocation 3-level hierarchical model (groups -> subgroups -> leaves)
// shared across QmlTui TreeView, Qt Quick TreeView, and Qt Widgets QTreeView.
// Parent identity is encoded in QModelIndex::internalId():
//   0                       => parent is invalid root (node is group g)
//   1 + g                   => parent is group g (node is subgroup s)
//   1 + G + g * S + s       => parent is subgroup (g, s) (node is leaf l)
class HierarchicalTreeModel final : public QAbstractItemModel {
public:
    HierarchicalTreeModel(int groups, int subgroups, int leaves)
        : m_groups(groups), m_subgroups(subgroups), m_leaves(leaves) {}

    int totalNodes() const { return m_groups + m_groups * m_subgroups * (1 + m_leaves); }
    int groupCount() const { return m_groups; }
    int subgroupCount() const { return m_subgroups; }
    int leafCount() const { return m_leaves; }

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override {
        if (column != 0 || row < 0) return {};
        if (!parent.isValid()) {
            return row < m_groups ? createIndex(row, 0, quintptr(0)) : QModelIndex();
        }
        const quintptr pid = parent.internalId();
        if (pid == 0) {
            const int g = parent.row();
            if (g < 0 || g >= m_groups || row >= m_subgroups) return {};
            return createIndex(row, 0, quintptr(1 + g));
        }
        if (pid <= quintptr(m_groups)) {
            const int g = int(pid - 1);
            const int s = parent.row();
            if (g < 0 || g >= m_groups || s < 0 || s >= m_subgroups || row >= m_leaves) return {};
            return createIndex(row, 0, quintptr(1 + m_groups + g * m_subgroups + s));
        }
        return {};
    }

    QModelIndex parent(const QModelIndex& child) const override {
        if (!child.isValid()) return {};
        const quintptr pid = child.internalId();
        if (pid == 0) return {};
        if (pid <= quintptr(m_groups)) {
            return createIndex(int(pid - 1), 0, quintptr(0));
        }
        const quintptr offset = pid - quintptr(1 + m_groups);
        const int g = int(offset / quintptr(m_subgroups));
        const int s = int(offset % quintptr(m_subgroups));
        return createIndex(s, 0, quintptr(1 + g));
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        if (!parent.isValid()) return m_groups;
        if (parent.column() != 0) return 0;
        const quintptr pid = parent.internalId();
        if (pid == 0) return m_subgroups;
        if (pid <= quintptr(m_groups)) return m_leaves;
        return 0;
    }

    int columnCount(const QModelIndex& parent = {}) const override {
        Q_UNUSED(parent);
        return 1;
    }

    bool hasChildren(const QModelIndex& parent = {}) const override { return rowCount(parent) > 0; }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) return {};
        ++reads;
        if (role != Qt::DisplayRole) return {};
        const quintptr pid = index.internalId();
        if (pid == 0) {
            return QStringLiteral("Group %1").arg(index.row());
        }
        if (pid <= quintptr(m_groups)) {
            return QStringLiteral("Service %1.%2").arg(int(pid - 1)).arg(index.row());
        }
        const quintptr offset = pid - quintptr(1 + m_groups);
        const int g = int(offset / quintptr(m_subgroups));
        const int s = int(offset % quintptr(m_subgroups));
        return QStringLiteral("Node %1.%2.%3 [%4]")
            .arg(g)
            .arg(s)
            .arg(index.row())
            .arg(m_generation);
    }

    QHash<int, QByteArray> roleNames() const override { return {{Qt::DisplayRole, "display"}}; }

    void touchLeaf(int g, int s, int l) {
        ++m_generation;
        const QModelIndex gIdx = index(g, 0);
        const QModelIndex sIdx = index(s, 0, gIdx);
        const QModelIndex lIdx = index(l, 0, sIdx);
        if (lIdx.isValid()) emit dataChanged(lIdx, lIdx, {Qt::DisplayRole});
    }

    mutable qint64 reads = 0;

private:
    int m_groups = 0;
    int m_subgroups = 0;
    int m_leaves = 0;
    int m_generation = 0;
};

// Per-phase timings and counters for one flat-model framework + view + mode.
struct BenchmarkRow {
    QString framework;
    QString view;
    QString mode;
    int delegatesCreated = 0;
    double createUs = 0.0;
    double perDelegateUs = 0.0;
    double scrollSyncUs = 0.0;
    double scrollSyncP95Us = 0.0;
    double scrollUs = 0.0;
    double scrollP95Us = 0.0;
    double scrollDiffUs = -1.0;
    double scrollEndToEndUs = -1.0;
    qint64 scrollDiffBytes = -1;
    double changeSyncUs = 0.0;
    double changeUs = 0.0;
    double changeP95Us = 0.0;
    double changeDiffUs = -1.0;
    double changeEndToEndUs = -1.0;
    qint64 changeDiffBytes = -1;
    double idleLayoutUs = 0.0;
    double idlePaintUs = 0.0;
    double readsPerScrollStep = 0.0;
};

// Hierarchical tree metrics across QmlTui, Qt Quick, and Qt Widgets.
struct TreeHierarchyRow {
    QString framework;
    QString mode;
    int totalNodes = 0;
    int visibleRowsAfterExpand = 0;
    int delegatesCreated = 0;
    double createCollapsedUs = 0.0;
    double toggleBranchUs = 0.0;
    double toggleBranchP95Us = 0.0;
    double scrollSyncUs = 0.0;
    double scrollUs = 0.0;
    double scrollP95Us = 0.0;
    double scrollDiffUs = -1.0;
    double changeUs = 0.0;
    double readsPerScrollStep = 0.0;
};

qint64 allocatedHeapBytes() {
#if defined(__GLIBC__)
    return static_cast<qint64>(mallinfo2().uordblks);
#else
    QFile statm(QStringLiteral("/proc/self/statm"));
    if (!statm.open(QIODevice::ReadOnly)) return -1;
    const QList<QByteArray> fields = statm.readAll().split(' ');
    return fields.size() > 1 ? fields[1].toLongLong() * 4096 : -1;
#endif
}

QString qmlTuiViewSource(const QString& view, const QString& mode, bool hierarchical = false) {
    if (mode == QLatin1String("builtin")) {
        if (view == QLatin1String("TableView")) {
            return QStringLiteral("import QmlTui\n"
                                  "TableView { width: 80; height: 24; model: benchmarkModel; "
                                  "columns: [{title: \"Row\", width: 80}] }");
        }
        if (view == QLatin1String("TreeView")) {
            return QStringLiteral("import QmlTui\n"
                                  "TreeView { width: 80; height: 24; model: benchmarkModel }");
        }
    }
    if (hierarchical && view == QLatin1String("TreeView")) {
        return QStringLiteral(
            "pragma ComponentBehavior: Bound\n"
            "import QmlTui\n"
            "TreeView {\n"
            "    width: 80; height: 24; model: benchmarkModel\n"
            "    delegate: Item {\n"
            "        id: dlg\n"
            "        required property int depth\n"
            "        required property bool hasChildren\n"
            "        required property bool expanded\n"
            "        required property string display\n"
            "        width: 80; height: 1\n"
            "        Text {\n"
            "            x: dlg.depth * 2\n"
            "            text: (dlg.hasChildren ? (dlg.expanded ? \"▾ \" : \"▸ \") : \"  \") "
            "+ dlg.display\n"
            "        }\n"
            "    }\n"
            "}\n");
    }
    const QString delegate =
        QStringLiteral("Text { required property string display; text: display }");
    QString body;
    if (view == QLatin1String("ListView")) {
        body = QStringLiteral(
            "ListView { width: 80; height: 24; model: benchmarkModel; delegate: %1 }");
    } else if (view == QLatin1String("GridView")) {
        body = QStringLiteral("GridView { width: 80; height: 24; cellWidth: 20; cellHeight: 1; "
                              "model: benchmarkModel; delegate: %1 }");
    } else if (view == QLatin1String("TableView")) {
        body = QStringLiteral("TableView { width: 80; height: 24; model: benchmarkModel; "
                              "columns: [{title: \"Row\", width: 80}]; delegate: %1 }");
    } else {
        body = QStringLiteral(
            "TreeView { width: 80; height: 24; model: benchmarkModel; delegate: %1 }");
    }
    return QStringLiteral("pragma ComponentBehavior: Bound\nimport QmlTui\n") + body.arg(delegate);
}

BenchmarkRow measureQmlTui(QQmlEngine& engine, const QString& view, const QString& mode, int rows,
                           int steps) {
    BenchmarkRow result{QStringLiteral("QmlTui"), view, mode};
    CountModel model(rows);
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);

    QQmlComponent component(&engine);
    component.setData(qmlTuiViewSource(view, mode).toUtf8(), QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << "QmlTui" << view << component.errorString();
        return result;
    }

    qmltui::TextGridBuffer previous;
    qmltui::TextGridBuffer buffer;
    previous.resize(kTerminalCols, kTerminalRows);
    buffer.resize(kTerminalCols, kTerminalRows);
    std::string ansi;
    ansi.reserve(8192);
    const qmltui::AnsiEncodeOptions encodeOpts{};

    QElapsedTimer timer;
    timer.start();
    std::unique_ptr<QObject> object(component.create());
    auto* root = qobject_cast<qmltui::Item*>(object.get());
    if (!root) return result;
    buffer.clear();
    qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
    result.createUs = timer.nsecsElapsed() / 1000.0;
    result.delegatesCreated = int(root->childItems().size());
    result.perDelegateUs =
        result.delegatesCreated > 0 ? result.createUs / result.delegatesCreated : 0.0;
    previous.swap(buffer);

    const auto scrollStep = [&](int i) {
        if (auto* list = qobject_cast<qmltui::ListView*>(root))
            list->setContentY(i);
        else if (auto* grid = qobject_cast<qmltui::GridView*>(root))
            grid->setContentY(i);
        else if (auto* table = qobject_cast<qmltui::TableView*>(root))
            table->setSelectedRow(kTerminalRows + i);
        else if (auto* tree = qobject_cast<qmltui::TreeView*>(root))
            tree->setCurrentIndex(kTerminalRows + i);
    };

    const int warm = warmUpCount(steps);
    const int scrollSteps = (std::min)(steps, (std::max)(1, rows - (kTerminalRows + warm + 2)));
    for (int i = 1; i <= warm; ++i) {
        scrollStep(i);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
        previous.swap(buffer);
    }

    std::vector<qint64> scrollSyncNs, scrollTotalNs, scrollDiffNs, scrollE2eNs, scrollBytes;
    scrollSyncNs.reserve(static_cast<size_t>(scrollSteps));
    scrollTotalNs.reserve(static_cast<size_t>(scrollSteps));
    scrollDiffNs.reserve(static_cast<size_t>(scrollSteps));
    scrollE2eNs.reserve(static_cast<size_t>(scrollSteps));
    scrollBytes.reserve(static_cast<size_t>(scrollSteps));

    model.reads = 0;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        scrollStep(warm + i);
        qmltui::ItemPaintTraversal::layoutSubtree(root);
        const qint64 t1 = timer.nsecsElapsed();
        buffer.clear();
        qmltui::ItemPaintTraversal::paintSubtree(root, buffer, 0, 0);
        const qint64 t2 = timer.nsecsElapsed();
        ansi.clear();
        previous.diff(buffer, ansi, encodeOpts);
        const qint64 t3 = timer.nsecsElapsed();
        previous.swap(buffer);

        scrollSyncNs.push_back(t1 - t0);
        scrollTotalNs.push_back(t2 - t0);
        scrollDiffNs.push_back(t3 - t2);
        scrollE2eNs.push_back(t3 - t0);
        scrollBytes.push_back(static_cast<qint64>(ansi.size()));
    }
    result.scrollSyncUs = percentileUs(scrollSyncNs, 0.5);
    result.scrollSyncP95Us = percentileUs(scrollSyncNs, 0.95);
    result.scrollUs = percentileUs(scrollTotalNs, 0.5);
    result.scrollP95Us = percentileUs(scrollTotalNs, 0.95);
    result.scrollDiffUs = percentileUs(scrollDiffNs, 0.5);
    result.scrollEndToEndUs = percentileUs(scrollE2eNs, 0.5);
    result.scrollDiffBytes = percentileInt(scrollBytes, 0.5);
    result.readsPerScrollStep = double(model.reads) / scrollSteps;

    const int colsPerRow = (view == QLatin1String("GridView")) ? 4 : 1;
    const int visibleBase = std::min(rows - 11, (warm + scrollSteps) * colsPerRow + 5);
    for (int i = 0; i < warm; ++i) {
        model.touch(visibleBase + (i % 10));
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
        previous.swap(buffer);
    }

    std::vector<qint64> changeSyncNs, changeTotalNs, changeDiffNs, changeE2eNs, changeBytes;
    changeSyncNs.reserve(static_cast<size_t>(steps));
    changeTotalNs.reserve(static_cast<size_t>(steps));
    changeDiffNs.reserve(static_cast<size_t>(steps));
    changeE2eNs.reserve(static_cast<size_t>(steps));
    changeBytes.reserve(static_cast<size_t>(steps));

    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        model.touch(visibleBase + (i % 10));
        qmltui::ItemPaintTraversal::layoutSubtree(root);
        const qint64 t1 = timer.nsecsElapsed();
        buffer.clear();
        qmltui::ItemPaintTraversal::paintSubtree(root, buffer, 0, 0);
        const qint64 t2 = timer.nsecsElapsed();
        ansi.clear();
        previous.diff(buffer, ansi, encodeOpts);
        const qint64 t3 = timer.nsecsElapsed();
        previous.swap(buffer);

        changeSyncNs.push_back(t1 - t0);
        changeTotalNs.push_back(t2 - t0);
        changeDiffNs.push_back(t3 - t2);
        changeE2eNs.push_back(t3 - t0);
        changeBytes.push_back(static_cast<qint64>(ansi.size()));
    }
    result.changeSyncUs = percentileUs(changeSyncNs, 0.5);
    result.changeUs = percentileUs(changeTotalNs, 0.5);
    result.changeP95Us = percentileUs(changeTotalNs, 0.95);
    result.changeDiffUs = percentileUs(changeDiffNs, 0.5);
    result.changeEndToEndUs = percentileUs(changeE2eNs, 0.5);
    result.changeDiffBytes = percentileInt(changeBytes, 0.5);

    std::vector<qint64> idleLayNs, idlePaintNs;
    idleLayNs.reserve(static_cast<size_t>(steps));
    idlePaintNs.reserve(static_cast<size_t>(steps));
    for (int i = 0; i < warm; ++i) {
        qmltui::ItemPaintTraversal::layoutSubtree(root);
        qmltui::ItemPaintTraversal::paintSubtree(root, buffer, 0, 0);
    }
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        qmltui::ItemPaintTraversal::layoutSubtree(root);
        idleLayNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.idleLayoutUs = percentileUs(idleLayNs, 0.5);

    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        qmltui::ItemPaintTraversal::paintSubtree(root, buffer, 0, 0);
        idlePaintNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.idlePaintUs = percentileUs(idlePaintNs, 0.5);

    object.reset();
    engine.collectGarbage();
    return result;
}

TreeHierarchyRow measureQmlTuiHierarchy(QQmlEngine& engine, const QString& mode, int groups,
                                        int subgroups, int leaves, int openGroups,
                                        int openSubgroups, int steps) {
    TreeHierarchyRow result{QStringLiteral("QmlTui"), mode};
    HierarchicalTreeModel model(groups, subgroups, leaves);
    result.totalNodes = model.totalNodes();
    result.visibleRowsAfterExpand =
        groups + openGroups * subgroups + openGroups * openSubgroups * leaves;
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);

    QQmlComponent component(&engine);
    component.setData(qmlTuiViewSource(QStringLiteral("TreeView"), mode, true).toUtf8(), QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << "QmlTui TreeView hierarchy" << component.errorString();
        return result;
    }

    qmltui::TextGridBuffer previous;
    qmltui::TextGridBuffer buffer;
    previous.resize(kTerminalCols, kTerminalRows);
    buffer.resize(kTerminalCols, kTerminalRows);
    std::string ansi;
    ansi.reserve(8192);
    const qmltui::AnsiEncodeOptions encodeOpts{};

    QElapsedTimer timer;
    timer.start();
    std::unique_ptr<QObject> object(component.create());
    auto* tree = qobject_cast<qmltui::TreeView*>(object.get());
    if (!tree) return result;
    buffer.clear();
    qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
    result.createCollapsedUs = timer.nsecsElapsed() / 1000.0;
    result.delegatesCreated = int(tree->childItems().size());
    previous.swap(buffer);

    // Expand openGroups top-level branches and openSubgroups nested branches in reverse order
    // so earlier flattened row indexes stay stable.
    for (int g = openGroups - 1; g >= 0; --g) {
        tree->expand(g);
        for (int s = openSubgroups - 1; s >= 0; --s)
            tree->expand(g + 1 + s);
    }
    buffer.clear();
    qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
    previous.swap(buffer);

    // Toggle collapse + expand on top-level Group 0 (which holds subgroups + expanded leaves).
    const int toggleSteps = std::min(steps, 100);
    const int warmToggle = warmUpCount(toggleSteps);
    for (int i = 0; i < warmToggle; ++i) {
        tree->collapse(0);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
        tree->expand(0);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
    }
    std::vector<qint64> toggleNs;
    toggleNs.reserve(static_cast<size_t>(toggleSteps) * 2);
    timer.restart();
    for (int i = 0; i < toggleSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        tree->collapse(0);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
        const qint64 t1 = timer.nsecsElapsed();
        tree->expand(0);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
        const qint64 t2 = timer.nsecsElapsed();
        toggleNs.push_back(t1 - t0);
        toggleNs.push_back(t2 - t1);
    }
    result.toggleBranchUs = percentileUs(toggleNs, 0.5);
    result.toggleBranchP95Us = percentileUs(toggleNs, 0.95);
    previous.swap(buffer);

    // Scroll through the expanded multi-depth rows.
    const int warm = warmUpCount(steps);
    const int maxRow = result.visibleRowsAfterExpand - 1;
    const int scrollSteps = std::min(steps, std::max(1, maxRow - (kTerminalRows + warm + 1)));
    for (int i = 1; i <= warm; ++i) {
        tree->setCurrentIndex(kTerminalRows + i);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
        previous.swap(buffer);
    }
    std::vector<qint64> scrollSyncNs, scrollTotalNs, scrollDiffNs;
    scrollSyncNs.reserve(static_cast<size_t>(scrollSteps));
    scrollTotalNs.reserve(static_cast<size_t>(scrollSteps));
    scrollDiffNs.reserve(static_cast<size_t>(scrollSteps));
    model.reads = 0;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        tree->setCurrentIndex(kTerminalRows + warm + i);
        qmltui::ItemPaintTraversal::layoutSubtree(tree);
        const qint64 t1 = timer.nsecsElapsed();
        buffer.clear();
        qmltui::ItemPaintTraversal::paintSubtree(tree, buffer, 0, 0);
        const qint64 t2 = timer.nsecsElapsed();
        ansi.clear();
        previous.diff(buffer, ansi, encodeOpts);
        const qint64 t3 = timer.nsecsElapsed();
        previous.swap(buffer);
        scrollSyncNs.push_back(t1 - t0);
        scrollTotalNs.push_back(t2 - t0);
        scrollDiffNs.push_back(t3 - t2);
    }
    result.scrollSyncUs = percentileUs(scrollSyncNs, 0.5);
    result.scrollUs = percentileUs(scrollTotalNs, 0.5);
    result.scrollP95Us = percentileUs(scrollTotalNs, 0.95);
    result.scrollDiffUs = percentileUs(scrollDiffNs, 0.5);
    result.readsPerScrollStep = double(model.reads) / scrollSteps;

    // Single nested-leaf dataChanged while Group 0 is scrolled into view.
    tree->setCurrentIndex(0);
    buffer.clear();
    qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
    std::vector<qint64> changeNs;
    changeNs.reserve(static_cast<size_t>(steps));
    for (int i = 0; i < warm; ++i) {
        model.touchLeaf(0, 0, i % leaves);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
    }
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        model.touchLeaf(0, 0, i % leaves);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(tree, buffer, 0, 0);
        changeNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.changeUs = percentileUs(changeNs, 0.5);

    object.reset();
    engine.collectGarbage();
    return result;
}

double qmlTuiBytesPerDelegate(int count) {
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../qml"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    QQmlComponent component(&engine);
    component.setData("pragma ComponentBehavior: Bound\n"
                      "import QmlTui\n"
                      "Column { width: 80; Repeater { model: benchmarkModel; "
                      "delegate: Text { required property string display; text: display } } }",
                      QUrl());
    if (!component.isReady()) return -1.0;
    {
        CountModel warmModel(1);
        engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &warmModel);
        std::unique_ptr<QObject> warmObj(component.create());
    }
    engine.collectGarbage();

    CountModel model(count);
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);
    const qint64 before = allocatedHeapBytes();
    std::unique_ptr<QObject> object(component.create());
    const qint64 after = allocatedHeapBytes();
    auto* root = qobject_cast<qmltui::Item*>(object.get());
    const int created = root ? int(root->childItems().size()) : 0;
    return (created > 0 && before > 0 && after >= before) ? double(after - before) / created : 0.0;
}

#ifdef QMLTUI_BENCHMARK_HAS_QUICK

QString qtQuickViewSource(const QString& view, bool reuseItems, bool hierarchical = false) {
    const QString reuseProp =
        reuseItems ? QStringLiteral("reuseItems: true; ") : QStringLiteral("reuseItems: false; ");
    if (view == QLatin1String("ListView")) {
        return QStringLiteral("pragma ComponentBehavior: Bound\n"
                              "import QtQuick\n"
                              "ListView {\n"
                              "    width: 640; height: 480; clip: true; cacheBuffer: 40; %1\n"
                              "    model: benchmarkModel\n"
                              "    delegate: Text {\n"
                              "        required property string display\n"
                              "        width: 640; height: 20\n"
                              "        text: display\n"
                              "    }\n"
                              "}\n")
            .arg(reuseProp);
    }
    if (view == QLatin1String("GridView")) {
        return QStringLiteral("pragma ComponentBehavior: Bound\n"
                              "import QtQuick\n"
                              "GridView {\n"
                              "    width: 640; height: 480; cellWidth: 160; cellHeight: 20;\n"
                              "    clip: true; cacheBuffer: 40; %1\n"
                              "    model: benchmarkModel\n"
                              "    delegate: Text {\n"
                              "        required property string display\n"
                              "        width: 160; height: 20\n"
                              "        text: display\n"
                              "    }\n"
                              "}\n")
            .arg(reuseProp);
    }
    if (view == QLatin1String("TableView")) {
        return QStringLiteral("pragma ComponentBehavior: Bound\n"
                              "import QtQuick\n"
                              "TableView {\n"
                              "    width: 640; height: 480; clip: true; %1\n"
                              "    columnWidthProvider: (col) => 640\n"
                              "    rowHeightProvider: (row) => 20\n"
                              "    model: benchmarkModel\n"
                              "    delegate: Text {\n"
                              "        required property string display\n"
                              "        width: 640; height: 20\n"
                              "        text: display\n"
                              "    }\n"
                              "}\n")
            .arg(reuseProp);
    }
    if (hierarchical) {
        return QStringLiteral("pragma ComponentBehavior: Bound\n"
                              "import QtQuick\n"
                              "TreeView {\n"
                              "    width: 640; height: 480; clip: true; %1\n"
                              "    columnWidthProvider: (col) => 640\n"
                              "    rowHeightProvider: (row) => 20\n"
                              "    model: benchmarkModel\n"
                              "    delegate: Item {\n"
                              "        id: dlg\n"
                              "        required property TreeView treeView\n"
                              "        required property bool isTreeNode\n"
                              "        required property bool expanded\n"
                              "        required property bool hasChildren\n"
                              "        required property int depth\n"
                              "        required property string display\n"
                              "        implicitWidth: 640; implicitHeight: 20\n"
                              "        Text {\n"
                              "            x: dlg.depth * 16\n"
                              "            text: (dlg.hasChildren ? (dlg.expanded ? \"▾ \" : \"▸ "
                              "\") : \"  \") + dlg.display\n"
                              "        }\n"
                              "    }\n"
                              "}\n")
            .arg(reuseProp);
    }
    return QStringLiteral("pragma ComponentBehavior: Bound\n"
                          "import QtQuick\n"
                          "TreeView {\n"
                          "    width: 640; height: 480; clip: true; %1\n"
                          "    columnWidthProvider: (col) => 640\n"
                          "    rowHeightProvider: (row) => 20\n"
                          "    model: benchmarkModel\n"
                          "    delegate: Item {\n"
                          "        id: dlg\n"
                          "        required property TreeView treeView\n"
                          "        required property bool isTreeNode\n"
                          "        required property bool expanded\n"
                          "        required property bool hasChildren\n"
                          "        required property int depth\n"
                          "        required property string display\n"
                          "        implicitWidth: 640; implicitHeight: 20\n"
                          "        Text { text: dlg.display }\n"
                          "    }\n"
                          "}\n")
        .arg(reuseProp);
}

int countQuickDelegates(QQuickItem* view) {
    auto* content = view->property("contentItem").value<QQuickItem*>();
    if (!content) return 0;
    int count = 0;
    for (QQuickItem* child : content->childItems()) {
        if (child->isVisible() && child->height() > 0) ++count;
    }
    return count;
}

BenchmarkRow measureQtQuick(QQmlEngine& engine, const QString& view, bool reuseItems, int rows,
                            int steps) {
    const QString mode = reuseItems ? QStringLiteral("reused") : QStringLiteral("default");
    BenchmarkRow result{QStringLiteral("QtQuick"), view, mode};
    CountModel model(rows);
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);

    QImage renderImage(kPixelWidth, kPixelHeight, QImage::Format_ARGB32_Premultiplied);
    QQuickRenderControl renderControl;
    QQuickWindow window(&renderControl);
    window.setGeometry(0, 0, kPixelWidth, kPixelHeight);
    window.setRenderTarget(QQuickRenderTarget::fromPaintDevice(&renderImage));

    const auto renderFrame = [&]() {
        renderControl.polishItems();
        renderControl.sync();
        renderControl.render();
    };

    QQmlComponent component(&engine);
    component.setData(qtQuickViewSource(view, reuseItems).toUtf8(), QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << "QtQuick" << view << component.errorString();
        return result;
    }

    QElapsedTimer timer;
    timer.start();
    std::unique_ptr<QObject> object(component.create());
    auto* root = qobject_cast<QQuickItem*>(object.get());
    if (!root) return result;
    root->setParentItem(window.contentItem());
    renderFrame();
    result.createUs = timer.nsecsElapsed() / 1000.0;
    result.delegatesCreated = countQuickDelegates(root);
    result.perDelegateUs =
        result.delegatesCreated > 0 ? result.createUs / result.delegatesCreated : 0.0;

    const int warm = warmUpCount(steps);
    const int scrollSteps = (std::min)(steps, (std::max)(1, rows - (kTerminalRows + warm + 2)));
    for (int i = 1; i <= warm; ++i) {
        root->setProperty("contentY", double(i * kRowHeightPx));
        renderFrame();
    }

    std::vector<qint64> scrollSyncNs, scrollTotalNs;
    scrollSyncNs.reserve(static_cast<size_t>(scrollSteps));
    scrollTotalNs.reserve(static_cast<size_t>(scrollSteps));
    model.reads = 0;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        root->setProperty("contentY", double((warm + i) * kRowHeightPx));
        renderControl.polishItems();
        renderControl.sync();
        const qint64 t1 = timer.nsecsElapsed();
        renderControl.render();
        const qint64 t2 = timer.nsecsElapsed();
        scrollSyncNs.push_back(t1 - t0);
        scrollTotalNs.push_back(t2 - t0);
    }
    result.scrollSyncUs = percentileUs(scrollSyncNs, 0.5);
    result.scrollSyncP95Us = percentileUs(scrollSyncNs, 0.95);
    result.scrollUs = percentileUs(scrollTotalNs, 0.5);
    result.scrollP95Us = percentileUs(scrollTotalNs, 0.95);
    result.readsPerScrollStep = double(model.reads) / scrollSteps;

    const int colsPerRow = (view == QLatin1String("GridView")) ? 4 : 1;
    const int visibleBase = std::min(rows - 11, (warm + scrollSteps) * colsPerRow + 5);
    for (int i = 0; i < warm; ++i) {
        model.touch(visibleBase + (i % 10));
        renderFrame();
    }
    std::vector<qint64> changeSyncNs, changeTotalNs;
    changeSyncNs.reserve(static_cast<size_t>(steps));
    changeTotalNs.reserve(static_cast<size_t>(steps));
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        model.touch(visibleBase + (i % 10));
        renderControl.polishItems();
        renderControl.sync();
        const qint64 t1 = timer.nsecsElapsed();
        renderControl.render();
        const qint64 t2 = timer.nsecsElapsed();
        changeSyncNs.push_back(t1 - t0);
        changeTotalNs.push_back(t2 - t0);
    }
    result.changeSyncUs = percentileUs(changeSyncNs, 0.5);
    result.changeUs = percentileUs(changeTotalNs, 0.5);
    result.changeP95Us = percentileUs(changeTotalNs, 0.95);

    std::vector<qint64> idleLayNs, idlePaintNs;
    idleLayNs.reserve(static_cast<size_t>(steps));
    idlePaintNs.reserve(static_cast<size_t>(steps));
    for (int i = 0; i < warm; ++i)
        renderControl.polishItems();
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        renderControl.polishItems();
        idleLayNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.idleLayoutUs = percentileUs(idleLayNs, 0.5);

    auto* content = root->property("contentItem").value<QQuickItem*>();
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        if (content) {
            for (QQuickItem* child : content->childItems())
                child->update();
        }
        renderControl.sync();
        renderControl.render();
        idlePaintNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.idlePaintUs = percentileUs(idlePaintNs, 0.5);

    object.reset();
    engine.collectGarbage();
    return result;
}

TreeHierarchyRow measureQtQuickHierarchy(QQmlEngine& engine, int groups, int subgroups, int leaves,
                                         int openGroups, int openSubgroups, int steps) {
    TreeHierarchyRow result{QStringLiteral("QtQuick"), QStringLiteral("reused")};
    HierarchicalTreeModel model(groups, subgroups, leaves);
    result.totalNodes = model.totalNodes();
    result.visibleRowsAfterExpand =
        groups + openGroups * subgroups + openGroups * openSubgroups * leaves;
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);

    QImage renderImage(kPixelWidth, kPixelHeight, QImage::Format_ARGB32_Premultiplied);
    QQuickRenderControl renderControl;
    QQuickWindow window(&renderControl);
    window.setGeometry(0, 0, kPixelWidth, kPixelHeight);
    window.setRenderTarget(QQuickRenderTarget::fromPaintDevice(&renderImage));

    const auto renderFrame = [&]() {
        renderControl.polishItems();
        renderControl.sync();
        renderControl.render();
    };

    QQmlComponent component(&engine);
    component.setData(qtQuickViewSource(QStringLiteral("TreeView"), true, true).toUtf8(), QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << "QtQuick TreeView hierarchy" << component.errorString();
        return result;
    }

    QElapsedTimer timer;
    timer.start();
    std::unique_ptr<QObject> object(component.create());
    auto* root = qobject_cast<QQuickItem*>(object.get());
    if (!root) return result;
    root->setParentItem(window.contentItem());
    renderFrame();
    result.createCollapsedUs = timer.nsecsElapsed() / 1000.0;
    result.delegatesCreated = countQuickDelegates(root);

    for (int g = openGroups - 1; g >= 0; --g) {
        QMetaObject::invokeMethod(root, "expand", Q_ARG(int, g));
        for (int s = openSubgroups - 1; s >= 0; --s)
            QMetaObject::invokeMethod(root, "expand", Q_ARG(int, g + 1 + s));
    }
    renderFrame();

    const int toggleSteps = std::min(steps, 100);
    const int warmToggle = warmUpCount(toggleSteps);
    for (int i = 0; i < warmToggle; ++i) {
        QMetaObject::invokeMethod(root, "collapse", Q_ARG(int, 0));
        renderFrame();
        QMetaObject::invokeMethod(root, "expand", Q_ARG(int, 0));
        renderFrame();
    }
    std::vector<qint64> toggleNs;
    toggleNs.reserve(static_cast<size_t>(toggleSteps) * 2);
    timer.restart();
    for (int i = 0; i < toggleSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        QMetaObject::invokeMethod(root, "collapse", Q_ARG(int, 0));
        renderFrame();
        const qint64 t1 = timer.nsecsElapsed();
        QMetaObject::invokeMethod(root, "expand", Q_ARG(int, 0));
        renderFrame();
        const qint64 t2 = timer.nsecsElapsed();
        toggleNs.push_back(t1 - t0);
        toggleNs.push_back(t2 - t1);
    }
    result.toggleBranchUs = percentileUs(toggleNs, 0.5);
    result.toggleBranchP95Us = percentileUs(toggleNs, 0.95);

    const int warm = warmUpCount(steps);
    const int maxRow = result.visibleRowsAfterExpand - 1;
    const int scrollSteps = std::min(steps, std::max(1, maxRow - (kTerminalRows + warm + 1)));
    for (int i = 1; i <= warm; ++i) {
        root->setProperty("contentY", double(i * kRowHeightPx));
        renderFrame();
    }
    std::vector<qint64> scrollSyncNs, scrollTotalNs;
    scrollSyncNs.reserve(static_cast<size_t>(scrollSteps));
    scrollTotalNs.reserve(static_cast<size_t>(scrollSteps));
    model.reads = 0;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        root->setProperty("contentY", double((warm + i) * kRowHeightPx));
        renderControl.polishItems();
        renderControl.sync();
        const qint64 t1 = timer.nsecsElapsed();
        renderControl.render();
        const qint64 t2 = timer.nsecsElapsed();
        scrollSyncNs.push_back(t1 - t0);
        scrollTotalNs.push_back(t2 - t0);
    }
    result.scrollSyncUs = percentileUs(scrollSyncNs, 0.5);
    result.scrollUs = percentileUs(scrollTotalNs, 0.5);
    result.scrollP95Us = percentileUs(scrollTotalNs, 0.95);
    result.readsPerScrollStep = double(model.reads) / scrollSteps;

    root->setProperty("contentY", 0.0);
    renderFrame();
    for (int i = 0; i < warm; ++i) {
        model.touchLeaf(0, 0, i % leaves);
        renderFrame();
    }
    std::vector<qint64> changeNs;
    changeNs.reserve(static_cast<size_t>(steps));
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        model.touchLeaf(0, 0, i % leaves);
        renderFrame();
        changeNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.changeUs = percentileUs(changeNs, 0.5);

    object.reset();
    engine.collectGarbage();
    return result;
}

double qtQuickBytesPerDelegate(int count) {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData("pragma ComponentBehavior: Bound\n"
                      "import QtQuick\n"
                      "Column { width: 640; Repeater { model: benchmarkModel; "
                      "delegate: Text { required property string display; text: display } } }",
                      QUrl());
    if (!component.isReady()) return -1.0;
    {
        CountModel warmModel(1);
        engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &warmModel);
        std::unique_ptr<QObject> warmObj(component.create());
    }
    engine.collectGarbage();

    CountModel model(count);
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);
    const qint64 before = allocatedHeapBytes();
    std::unique_ptr<QObject> object(component.create());
    const qint64 after = allocatedHeapBytes();
    auto* root = qobject_cast<QQuickItem*>(object.get());
    const int created = root ? int(root->childItems().size()) : 0;
    return (created > 0 && before > 0 && after >= before) ? double(after - before) / created : 0.0;
}

#endif // QMLTUI_BENCHMARK_HAS_QUICK

#ifdef QMLTUI_BENCHMARK_HAS_WIDGETS

// Enforces a fixed 20px row height so Qt Widgets views show the exact same 24
// rows (or 4x24 cells in Grid mode) in a 640x480 viewport as QmlTui at 80x24.
class FixedRowDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const QSize base = QStyledItemDelegate::sizeHint(option, index);
        return QSize(std::max(base.width(), 160), kRowHeightPx);
    }
};

BenchmarkRow measureQtWidgets(const QString& viewName, int rows, int steps) {
    BenchmarkRow result{QStringLiteral("QtWidgets"), viewName, QStringLiteral("styled")};
    CountModel model(rows);
    FixedRowDelegate delegate;
    QImage renderImage(kPixelWidth, kPixelHeight, QImage::Format_ARGB32_Premultiplied);

    QElapsedTimer timer;
    timer.start();

    std::unique_ptr<QAbstractItemView> view;
    if (viewName == QLatin1String("ListView")) {
        auto* list = new QListView;
        list->setUniformItemSizes(true);
        view.reset(list);
    } else if (viewName == QLatin1String("GridView")) {
        auto* grid = new QListView;
        grid->setViewMode(QListView::IconMode);
        grid->setUniformItemSizes(true);
        grid->setResizeMode(QListView::Adjust);
        grid->setMovement(QListView::Static);
        grid->setGridSize(QSize(160, kRowHeightPx));
        view.reset(grid);
    } else if (viewName == QLatin1String("TableView")) {
        auto* table = new QTableView;
        table->horizontalHeader()->hide();
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(kRowHeightPx);
        table->horizontalHeader()->setDefaultSectionSize(kPixelWidth);
        view.reset(table);
    } else {
        auto* tree = new QTreeView;
        tree->setHeaderHidden(true);
        tree->setUniformRowHeights(true);
        tree->setIndentation(0);
        view.reset(tree);
    }

    view->setFrameShape(QFrame::NoFrame);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setItemDelegate(&delegate);
    view->resize(kPixelWidth, kPixelHeight);
    view->setModel(&model);
    view->show();
    view->viewport()->render(&renderImage);

    result.createUs = timer.nsecsElapsed() / 1000.0;
    result.delegatesCreated = 0; // QStyledItemDelegate is a shared flyweight painter.
    result.perDelegateUs = 0.0;

    const int warm = warmUpCount(steps);
    const int scrollSteps = (std::min)(steps, (std::max)(1, rows - (kTerminalRows + warm + 2)));
    for (int i = 1; i <= warm; ++i) {
        view->verticalScrollBar()->setValue(i * kRowHeightPx);
        view->viewport()->render(&renderImage);
    }

    std::vector<qint64> scrollSyncNs, scrollTotalNs;
    scrollSyncNs.reserve(static_cast<size_t>(scrollSteps));
    scrollTotalNs.reserve(static_cast<size_t>(scrollSteps));
    model.reads = 0;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        view->verticalScrollBar()->setValue((warm + i) * kRowHeightPx);
        const qint64 t1 = timer.nsecsElapsed();
        view->viewport()->render(&renderImage);
        const qint64 t2 = timer.nsecsElapsed();
        scrollSyncNs.push_back(t1 - t0);
        scrollTotalNs.push_back(t2 - t0);
    }
    result.scrollSyncUs = percentileUs(scrollSyncNs, 0.5);
    result.scrollSyncP95Us = percentileUs(scrollSyncNs, 0.95);
    result.scrollUs = percentileUs(scrollTotalNs, 0.5);
    result.scrollP95Us = percentileUs(scrollTotalNs, 0.95);
    result.readsPerScrollStep = double(model.reads) / scrollSteps;

    const int colsPerRow = (viewName == QLatin1String("GridView")) ? 4 : 1;
    const int visibleBase = std::min(rows - 11, (warm + scrollSteps) * colsPerRow + 5);
    for (int i = 0; i < warm; ++i) {
        const int touchedRow = visibleBase + (i % 10);
        model.touch(touchedRow);
        const QRect dirtyRect = view->visualRect(model.index(touchedRow, 0));
        view->viewport()->render(&renderImage, dirtyRect.topLeft(), QRegion(dirtyRect));
    }
    std::vector<qint64> changeSyncNs, changeTotalNs;
    changeSyncNs.reserve(static_cast<size_t>(steps));
    changeTotalNs.reserve(static_cast<size_t>(steps));
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const int touchedRow = visibleBase + (i % 10);
        const qint64 t0 = timer.nsecsElapsed();
        model.touch(touchedRow);
        const QRect dirtyRect = view->visualRect(model.index(touchedRow, 0));
        const qint64 t1 = timer.nsecsElapsed();
        view->viewport()->render(&renderImage, dirtyRect.topLeft(), QRegion(dirtyRect));
        const qint64 t2 = timer.nsecsElapsed();
        changeSyncNs.push_back(t1 - t0);
        changeTotalNs.push_back(t2 - t0);
    }
    result.changeSyncUs = percentileUs(changeSyncNs, 0.5);
    result.changeUs = percentileUs(changeTotalNs, 0.5);
    result.changeP95Us = percentileUs(changeTotalNs, 0.95);

    const QModelIndex probeIdx = model.index(warm + scrollSteps, 0);
    int dummyY = 0;
    std::vector<qint64> idleLayNs, idlePaintNs;
    idleLayNs.reserve(static_cast<size_t>(steps));
    idlePaintNs.reserve(static_cast<size_t>(steps));
    for (int i = 0; i < warm; ++i)
        dummyY += view->visualRect(probeIdx).y();
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        dummyY += view->visualRect(probeIdx).y();
        idleLayNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.idleLayoutUs = percentileUs(idleLayNs, 0.5);
    if (dummyY == -999999) qWarning() << dummyY;

    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        view->viewport()->render(&renderImage);
        idlePaintNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.idlePaintUs = percentileUs(idlePaintNs, 0.5);

    return result;
}

TreeHierarchyRow measureQtWidgetsHierarchy(int groups, int subgroups, int leaves, int openGroups,
                                           int openSubgroups, int steps) {
    TreeHierarchyRow result{QStringLiteral("QtWidgets"), QStringLiteral("styled")};
    HierarchicalTreeModel model(groups, subgroups, leaves);
    result.totalNodes = model.totalNodes();
    result.visibleRowsAfterExpand =
        groups + openGroups * subgroups + openGroups * openSubgroups * leaves;
    FixedRowDelegate delegate;
    QImage renderImage(kPixelWidth, kPixelHeight, QImage::Format_ARGB32_Premultiplied);

    QElapsedTimer timer;
    timer.start();
    QTreeView tree;
    tree.setHeaderHidden(true);
    tree.setUniformRowHeights(true);
    tree.setIndentation(16);
    tree.setFrameShape(QFrame::NoFrame);
    tree.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree.setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    tree.setItemDelegate(&delegate);
    tree.resize(kPixelWidth, kPixelHeight);
    tree.setModel(&model);
    tree.show();
    tree.viewport()->render(&renderImage);
    result.createCollapsedUs = timer.nsecsElapsed() / 1000.0;
    result.delegatesCreated = 0;

    for (int g = openGroups - 1; g >= 0; --g) {
        const QModelIndex gIdx = model.index(g, 0);
        tree.expand(gIdx);
        for (int s = openSubgroups - 1; s >= 0; --s)
            tree.expand(model.index(s, 0, gIdx));
    }
    tree.viewport()->render(&renderImage);

    const QModelIndex group0 = model.index(0, 0);
    const int toggleSteps = std::min(steps, 100);
    const int warmToggle = warmUpCount(toggleSteps);
    for (int i = 0; i < warmToggle; ++i) {
        tree.collapse(group0);
        tree.viewport()->render(&renderImage);
        tree.expand(group0);
        tree.viewport()->render(&renderImage);
    }
    std::vector<qint64> toggleNs;
    toggleNs.reserve(static_cast<size_t>(toggleSteps) * 2);
    timer.restart();
    for (int i = 0; i < toggleSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        tree.collapse(group0);
        tree.viewport()->render(&renderImage);
        const qint64 t1 = timer.nsecsElapsed();
        tree.expand(group0);
        tree.viewport()->render(&renderImage);
        const qint64 t2 = timer.nsecsElapsed();
        toggleNs.push_back(t1 - t0);
        toggleNs.push_back(t2 - t1);
    }
    result.toggleBranchUs = percentileUs(toggleNs, 0.5);
    result.toggleBranchP95Us = percentileUs(toggleNs, 0.95);

    const int warm = warmUpCount(steps);
    const int maxRow = result.visibleRowsAfterExpand - 1;
    const int scrollSteps = std::min(steps, std::max(1, maxRow - (kTerminalRows + warm + 1)));
    for (int i = 1; i <= warm; ++i) {
        tree.verticalScrollBar()->setValue(i * kRowHeightPx);
        tree.viewport()->render(&renderImage);
    }
    std::vector<qint64> scrollSyncNs, scrollTotalNs;
    scrollSyncNs.reserve(static_cast<size_t>(scrollSteps));
    scrollTotalNs.reserve(static_cast<size_t>(scrollSteps));
    model.reads = 0;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        tree.verticalScrollBar()->setValue((warm + i) * kRowHeightPx);
        const qint64 t1 = timer.nsecsElapsed();
        tree.viewport()->render(&renderImage);
        const qint64 t2 = timer.nsecsElapsed();
        scrollSyncNs.push_back(t1 - t0);
        scrollTotalNs.push_back(t2 - t0);
    }
    result.scrollSyncUs = percentileUs(scrollSyncNs, 0.5);
    result.scrollUs = percentileUs(scrollTotalNs, 0.5);
    result.scrollP95Us = percentileUs(scrollTotalNs, 0.95);
    result.readsPerScrollStep = double(model.reads) / scrollSteps;

    tree.verticalScrollBar()->setValue(0);
    tree.viewport()->render(&renderImage);
    const QModelIndex sub0 = model.index(0, 0, group0);
    for (int i = 0; i < warm; ++i) {
        model.touchLeaf(0, 0, i % leaves);
        const QRect dirty = tree.visualRect(model.index(i % leaves, 0, sub0));
        tree.viewport()->render(&renderImage, dirty.topLeft(), QRegion(dirty));
    }
    std::vector<qint64> changeNs;
    changeNs.reserve(static_cast<size_t>(steps));
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const int leaf = i % leaves;
        const qint64 t0 = timer.nsecsElapsed();
        model.touchLeaf(0, 0, leaf);
        const QRect dirty = tree.visualRect(model.index(leaf, 0, sub0));
        tree.viewport()->render(&renderImage, dirty.topLeft(), QRegion(dirty));
        changeNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.changeUs = percentileUs(changeNs, 0.5);
    return result;
}

#endif // QMLTUI_BENCHMARK_HAS_WIDGETS

bool writeJson(const QString& path, int rows, int steps, const std::vector<BenchmarkRow>& results,
               const std::vector<TreeHierarchyRow>& hierarchyResults, double qmlTuiDelegateBytes,
               double qtQuickDelegateBytes) {
    QJsonArray array;
    for (const BenchmarkRow& r : results) {
        QJsonObject obj{
            {QStringLiteral("framework"), r.framework},
            {QStringLiteral("view"), r.view},
            {QStringLiteral("mode"), r.mode},
            {QStringLiteral("delegatesCreated"), r.delegatesCreated},
            {QStringLiteral("createUs"), r.createUs},
            {QStringLiteral("perDelegateUs"), r.perDelegateUs},
            {QStringLiteral("scrollSyncUs"), r.scrollSyncUs},
            {QStringLiteral("scrollSyncP95Us"), r.scrollSyncP95Us},
            {QStringLiteral("scrollUs"), r.scrollUs},
            {QStringLiteral("scrollP95Us"), r.scrollP95Us},
            {QStringLiteral("changeSyncUs"), r.changeSyncUs},
            {QStringLiteral("changeUs"), r.changeUs},
            {QStringLiteral("changeP95Us"), r.changeP95Us},
            {QStringLiteral("idleLayoutUs"), r.idleLayoutUs},
            {QStringLiteral("idlePaintUs"), r.idlePaintUs},
            {QStringLiteral("readsPerScrollStep"), r.readsPerScrollStep},
        };
        if (r.scrollDiffUs >= 0.0) {
            obj.insert(QStringLiteral("scrollDiffUs"), r.scrollDiffUs);
            obj.insert(QStringLiteral("scrollEndToEndUs"), r.scrollEndToEndUs);
            obj.insert(QStringLiteral("scrollDiffBytes"), r.scrollDiffBytes);
            obj.insert(QStringLiteral("changeDiffUs"), r.changeDiffUs);
            obj.insert(QStringLiteral("changeEndToEndUs"), r.changeEndToEndUs);
            obj.insert(QStringLiteral("changeDiffBytes"), r.changeDiffBytes);
        }
        array.append(obj);
    }

    QJsonArray hierArray;
    for (const TreeHierarchyRow& h : hierarchyResults) {
        QJsonObject obj{
            {QStringLiteral("framework"), h.framework},
            {QStringLiteral("mode"), h.mode},
            {QStringLiteral("totalNodes"), h.totalNodes},
            {QStringLiteral("visibleRowsAfterExpand"), h.visibleRowsAfterExpand},
            {QStringLiteral("delegatesCreated"), h.delegatesCreated},
            {QStringLiteral("createCollapsedUs"), h.createCollapsedUs},
            {QStringLiteral("toggleBranchUs"), h.toggleBranchUs},
            {QStringLiteral("toggleBranchP95Us"), h.toggleBranchP95Us},
            {QStringLiteral("scrollSyncUs"), h.scrollSyncUs},
            {QStringLiteral("scrollUs"), h.scrollUs},
            {QStringLiteral("scrollP95Us"), h.scrollP95Us},
            {QStringLiteral("changeUs"), h.changeUs},
            {QStringLiteral("readsPerScrollStep"), h.readsPerScrollStep},
        };
        if (h.scrollDiffUs >= 0.0) obj.insert(QStringLiteral("scrollDiffUs"), h.scrollDiffUs);
        hierArray.append(obj);
    }

    const QJsonObject root{
        {QStringLiteral("benchmark"), QStringLiteral("view_compare")},
        {QStringLiteral("qtVersion"), QString::fromLatin1(qVersion())},
        {QStringLiteral("cellBytes"), int(sizeof(qmltui::Cell))},
        {QStringLiteral("statistic"), QStringLiteral("median")},
        {QStringLiteral("rows"), rows},
        {QStringLiteral("steps"), steps},
        {QStringLiteral("qmlTuiBytesPerDelegate"), qmlTuiDelegateBytes},
        {QStringLiteral("qtQuickBytesPerDelegate"), qtQuickDelegateBytes},
        {QStringLiteral("results"), array},
        {QStringLiteral("hierarchicalTree"), hierArray},
    };
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qCritical().noquote() << "Cannot write" << path;
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));

#ifdef QMLTUI_BENCHMARK_HAS_QUICK
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
#endif

#if defined(QMLTUI_BENCHMARK_HAS_WIDGETS)
    QApplication application(argc, argv);
#elif defined(QMLTUI_BENCHMARK_HAS_QUICK)
    QGuiApplication application(argc, argv);
#else
    QCoreApplication application(argc, argv);
#endif

    qmltui::ListView linkList;
    qmltui::GridView linkGrid;
    qmltui::TableView linkTable;
    qmltui::TreeView linkTree;
    qmltui::Repeater linkRepeater;

    int rows = 100000;
    int steps = 500;
    QString jsonPath;

    const QStringList args = application.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--rows") && i + 1 < args.size()) {
            rows = std::max(100, args[++i].toInt());
        } else if (args[i] == QLatin1String("--steps") && i + 1 < args.size()) {
            steps = std::max(1, args[++i].toInt());
        } else if (args[i] == QLatin1String("--json") && i + 1 < args.size()) {
            jsonPath = args[++i];
        } else {
            qCritical().noquote() << "Unknown or incomplete argument:" << args[i];
            return 1;
        }
    }

    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../qml"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));

    // Warm up QML type compilation before recording timings.
    (void)measureQmlTui(engine, QStringLiteral("ListView"), QStringLiteral("bound"), 100, 2);
#ifdef QMLTUI_BENCHMARK_HAS_QUICK
    (void)measureQtQuick(engine, QStringLiteral("ListView"), true, 100, 2);
#endif

    std::vector<BenchmarkRow> results;
    for (const QString& view : {QStringLiteral("ListView"), QStringLiteral("GridView"),
                                QStringLiteral("TableView"), QStringLiteral("TreeView")}) {
        results.push_back(measureQmlTui(engine, view, QStringLiteral("bound"), rows, steps));
        if (view == QLatin1String("TableView") || view == QLatin1String("TreeView"))
            results.push_back(measureQmlTui(engine, view, QStringLiteral("builtin"), rows, steps));

#ifdef QMLTUI_BENCHMARK_HAS_QUICK
        if (view == QLatin1String("ListView") || view == QLatin1String("GridView")) {
            results.push_back(measureQtQuick(engine, view, false, rows, steps));
            results.push_back(measureQtQuick(engine, view, true, rows, steps));
        } else {
            results.push_back(measureQtQuick(engine, view, true, rows, steps));
        }
#endif

#ifdef QMLTUI_BENCHMARK_HAS_WIDGETS
        results.push_back(measureQtWidgets(view, rows, steps));
#endif
    }

    // Hierarchical 3-level TreeView: 500 x 20 x 9 = 100,500 nodes at default scale,
    // scaled down cleanly for fast smoke runs.
    const int treeGroups = rows >= 50000 ? 500 : std::max(10, rows / 100);
    const int treeSubgroups = rows >= 50000 ? 20 : 10;
    const int treeLeaves = 9;
    const int openGroups = std::min(treeGroups, rows >= 50000 ? 25 : 4);
    const int openSubgroups = std::min(treeSubgroups, 4);

    std::vector<TreeHierarchyRow> hierarchyResults;
    hierarchyResults.push_back(measureQmlTuiHierarchy(engine, QStringLiteral("bound"), treeGroups,
                                                      treeSubgroups, treeLeaves, openGroups,
                                                      openSubgroups, steps));
    hierarchyResults.push_back(measureQmlTuiHierarchy(engine, QStringLiteral("builtin"), treeGroups,
                                                      treeSubgroups, treeLeaves, openGroups,
                                                      openSubgroups, steps));
#ifdef QMLTUI_BENCHMARK_HAS_QUICK
    hierarchyResults.push_back(measureQtQuickHierarchy(
        engine, treeGroups, treeSubgroups, treeLeaves, openGroups, openSubgroups, steps));
#endif
#ifdef QMLTUI_BENCHMARK_HAS_WIDGETS
    hierarchyResults.push_back(measureQtWidgetsHierarchy(treeGroups, treeSubgroups, treeLeaves,
                                                         openGroups, openSubgroups, steps));
#endif

    const double qmlTuiDelegateBytes = qmlTuiBytesPerDelegate(2000);
#ifdef QMLTUI_BENCHMARK_HAS_QUICK
    const double qtQuickDelegateBytes = qtQuickBytesPerDelegate(2000);
#else
    const double qtQuickDelegateBytes = -1.0;
#endif

    QTextStream out(stdout);
    out << "Flat model rows: " << rows << ", steps: " << steps
        << " (median us), viewport: 24 rows (4x24 grid)\n";
    out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10 %11 %12 %13\n")
               .arg("framework", -10)
               .arg("view", -10)
               .arg("mode", -8)
               .arg("created", 7)
               .arg("create us", 10)
               .arg("scr sync", 9)
               .arg("scroll us", 10)
               .arg("scr+diff", 9)
               .arg("chg sync", 9)
               .arg("change us", 10)
               .arg("idle lay", 9)
               .arg("idle paint", 10)
               .arg("reads/step", 10);
    bool allValid = true;
    for (const BenchmarkRow& r : results) {
        if (r.createUs <= 0.0 || r.scrollUs <= 0.0) allValid = false;
        const QString e2eStr = r.scrollEndToEndUs >= 0.0
                                   ? QString::number(r.scrollEndToEndUs, 'f', 1)
                                   : QStringLiteral("-");
        out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10 %11 %12 %13\n")
                   .arg(r.framework, -10)
                   .arg(r.view, -10)
                   .arg(r.mode, -8)
                   .arg(r.delegatesCreated, 7)
                   .arg(r.createUs, 10, 'f', 1)
                   .arg(r.scrollSyncUs, 9, 'f', 1)
                   .arg(r.scrollUs, 10, 'f', 1)
                   .arg(e2eStr, 9)
                   .arg(r.changeSyncUs, 9, 'f', 1)
                   .arg(r.changeUs, 10, 'f', 1)
                   .arg(r.idleLayoutUs, 9, 'f', 1)
                   .arg(r.idlePaintUs, 10, 'f', 1)
                   .arg(r.readsPerScrollStep, 10, 'f', 1);
    }

    out << "\nHierarchical TreeView (" << hierarchyResults.front().totalNodes << " total nodes, "
        << hierarchyResults.front().visibleRowsAfterExpand
        << " expanded visible rows across 3 depths, median us):\n";
    out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9\n")
               .arg("framework", -10)
               .arg("mode", -8)
               .arg("created", 7)
               .arg("init us", 10)
               .arg("toggle us", 10)
               .arg("scr sync", 9)
               .arg("scroll us", 10)
               .arg("change us", 10)
               .arg("reads/step", 10);
    for (const TreeHierarchyRow& h : hierarchyResults) {
        if (h.createCollapsedUs <= 0.0 || h.scrollUs <= 0.0) allValid = false;
        out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9\n")
                   .arg(h.framework, -10)
                   .arg(h.mode, -8)
                   .arg(h.delegatesCreated, 7)
                   .arg(h.createCollapsedUs, 10, 'f', 1)
                   .arg(h.toggleBranchUs, 10, 'f', 1)
                   .arg(h.scrollSyncUs, 9, 'f', 1)
                   .arg(h.scrollUs, 10, 'f', 1)
                   .arg(h.changeUs, 10, 'f', 1)
                   .arg(h.readsPerScrollStep, 10, 'f', 1);
    }

    out << "\nAllocated heap bytes per Text delegate (Repeater, 2000 rows):\n";
    out << QStringLiteral("  QmlTui    %1\n").arg(qmlTuiDelegateBytes, 8, 'f', 0);
#ifdef QMLTUI_BENCHMARK_HAS_QUICK
    out << QStringLiteral("  QtQuick   %1\n").arg(qtQuickDelegateBytes, 8, 'f', 0);
#endif
#ifdef QMLTUI_BENCHMARK_HAS_WIDGETS
    out << "  QtWidgets        0 (QStyledItemDelegate shared flyweight)\n";
#endif
    out.flush();

    if (!jsonPath.isEmpty() && !writeJson(jsonPath, rows, steps, results, hierarchyResults,
                                          qmlTuiDelegateBytes, qtQuickDelegateBytes)) {
        return 1;
    }
    return allValid ? 0 : 1;
}
