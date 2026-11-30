// Phase profile of QmlTui model views across delegate shapes (bound vs.
// unbound, plain Text vs. Rectangle vs. model-map standard vs. Span formats
// vs. built-in painters) plus allocated heap bytes per delegate.
//
//   benchmark_view_phases [--rows N] [--steps N] [--json <path>]
//   benchmark_view_phases --loop V D SEC   scroll view V with delegate D for
//                                          SEC seconds (for stack sampling)

#include <QAbstractListModel>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#ifdef __linux__
#include <sys/prctl.h>
#endif

#include <QmlTui/Core/Items/GridView.h>
#include <QmlTui/Core/Items/ListView.h>
#include <QmlTui/Core/Items/Repeater.h>
#include <QmlTui/Core/Items/TableView.h>
#include <QmlTui/Core/Items/TreeView.h>
#include "../TestPaint.h"

namespace {

double percentileUs(std::vector<qint64> values, double fraction) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const auto idx = static_cast<size_t>(
        std::clamp<double>(std::ceil(values.size() * fraction) - 1.0, 0.0, values.size() - 1.0));
    return values[idx] / 1000.0;
}

class CountModel final : public QAbstractListModel {
public:
    explicit CountModel(int count, bool returnSpans = false)
        : m_count(count), m_returnSpans(returnSpans) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : m_count;
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) return {};
        ++reads;
        if (role != Qt::DisplayRole) return {};
        if (m_returnSpans) {
            return QVariant::fromValue(
                QList<qmltui::Span>{qmltui::Span(QStringLiteral("Row "), qmltui::Color("#00ff88")),
                                    qmltui::Span(QString::number(index.row() + m_generation),
                                                 qmltui::Color("#ff8800"))});
        }
        return QVariant(QStringLiteral("Row %1").arg(index.row() + m_generation));
    }

    QHash<int, QByteArray> roleNames() const override { return {{Qt::DisplayRole, "display"}}; }

    void touch(int row) {
        ++m_generation;
        emit dataChanged(index(row), index(row), {Qt::DisplayRole});
    }

    mutable qint64 reads = 0;

private:
    int m_count;
    bool m_returnSpans = false;
    int m_generation = 0;
};

const QHash<QString, QString> delegates = {
    {"text", "Text { required property string display; text: display }"},
    {"rect", "Rectangle { id: d; required property string display; height: 1; width: 80; Text { "
             "text: d.display } }"},
    {"standard",
     "Item { id: d; required property var model; height: 1; width: 80; Rectangle { anchors.fill: "
     "parent } Text { anchors.fill: parent; text: d.model ? String(d.model.display) : \"\" } }"},
    {"dlg-span", "Text { required property string display; spans: [QmlTui.span(\"Row \", {color: "
                 "\"#00ff88\"}), QmlTui.span(display, {color: \"#ff8800\"})] }"},
};

QString viewQml(const QString& view, const QString& delegateName, bool bound) {
    if (delegateName == QLatin1String("builtin") || delegateName == QLatin1String("cpp-span")) {
        if (view == QLatin1String("TableView"))
            return QStringLiteral(
                "import QmlTui\nTableView { width: 80; height: 24; model: benchmarkModel; columns: "
                "[{title: \"Row\", width: 80}] }");
        if (view == QLatin1String("TreeView"))
            return QStringLiteral(
                "import QmlTui\nTreeView { width: 80; height: 24; model: benchmarkModel }");
    }
    if (delegateName == QLatin1String("js-span")) {
        if (view == QLatin1String("TableView"))
            return QStringLiteral(
                "import QmlTui\nTableView { width: 80; height: 24; model: benchmarkModel; columns: "
                "[{title: \"Row\", width: 80}]; cellFormat: (r, c, v) => [QmlTui.span(\"Row \", "
                "{color: \"#00ff88\"}), QmlTui.span(v, {color: \"#ff8800\"})] }");
        if (view == QLatin1String("TreeView"))
            return QStringLiteral(
                "import QmlTui\nTreeView { width: 80; height: 24; model: benchmarkModel; "
                "nodeFormat: (r, v) => [QmlTui.span(\"Row \", {color: \"#00ff88\"}), "
                "QmlTui.span(v, {color: \"#ff8800\"})] }");
    }
    const QString delegate = delegates.value(delegateName);
    QString body;
    if (view == QLatin1String("ListView"))
        body = QStringLiteral(
            "ListView { width: 80; height: 24; model: benchmarkModel; delegate: %1 }");
    else if (view == QLatin1String("GridView"))
        body = QStringLiteral("GridView { width: 80; height: 24; cellWidth: 20; cellHeight: 1; "
                              "model: benchmarkModel; delegate: %1 }");
    else if (view == QLatin1String("TableView"))
        body = QStringLiteral("TableView { width: 80; height: 24; model: benchmarkModel; columns: "
                              "[{title: \"Row\", width: 80}]; delegate: %1 }");
    else
        body = QStringLiteral(
            "TreeView { width: 80; height: 24; model: benchmarkModel; delegate: %1 }");
    return (bound ? QStringLiteral("pragma ComponentBehavior: Bound\n") : QString()) +
           QStringLiteral("import QmlTui\nimport QmlTui.Controls\n") + body.arg(delegate);
}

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

struct Phase {
    QString view;
    QString delegate;
    bool bound = false;
    int delegatesCreated = 0;
    double createUs = 0.0;
    double perDelegateUs = 0.0;
    double scrollMedianUs = 0.0;
    double scrollP95Us = 0.0;
    double changeMedianUs = 0.0;
    double changeP95Us = 0.0;
    double idleLayoutMedianUs = 0.0;
    double idlePaintMedianUs = 0.0;
    double readsPerScrollStep = 0.0;
};

int g_rows = 100000;

Phase measure(QQmlEngine& engine, const QString& view, const QString& delegateName, bool bound,
              int steps) {
    Phase result{view, delegateName, bound};
    CountModel model(g_rows, delegateName == QLatin1String("cpp-span"));
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);
    QQmlComponent component(&engine);
    component.setData(viewQml(view, delegateName, bound).toUtf8(), QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << component.errorString();
        return result;
    }
    qmltui::TextGridBuffer buffer;
    buffer.resize(80, 24);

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

    const auto step = [&](int i) {
        if (auto* list = qobject_cast<qmltui::ListView*>(root))
            list->setContentY(i);
        else if (auto* grid = qobject_cast<qmltui::GridView*>(root))
            grid->setContentY(i);
        else if (auto* table = qobject_cast<qmltui::TableView*>(root))
            table->setSelectedRow(24 + i);
        else if (auto* tree = qobject_cast<qmltui::TreeView*>(root))
            tree->setCurrentIndex(24 + i);
    };

    const int warm = std::min(20, std::max(1, steps / 5));
    const int scrollSteps = (std::min)(steps, (std::max)(1, g_rows - (26 + warm)));
    for (int i = 1; i <= warm; ++i) {
        step(i);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
    }

    std::vector<qint64> scrollNs;
    scrollNs.reserve(static_cast<size_t>(scrollSteps));
    model.reads = 0;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        step(warm + i);
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
        scrollNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.scrollMedianUs = percentileUs(scrollNs, 0.5);
    result.scrollP95Us = percentileUs(scrollNs, 0.95);
    result.readsPerScrollStep = double(model.reads) / scrollSteps;

    const int colsPerRow = (view == QLatin1String("GridView")) ? 4 : 1;
    const int visibleBase = std::min(g_rows - 11, (warm + scrollSteps) * colsPerRow + 5);
    for (int i = 0; i < warm; ++i) {
        model.touch(visibleBase + (i % 10));
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
    }
    std::vector<qint64> changeNs;
    changeNs.reserve(static_cast<size_t>(steps));
    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        model.touch(visibleBase + (i % 10));
        buffer.clear();
        qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
        changeNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.changeMedianUs = percentileUs(changeNs, 0.5);
    result.changeP95Us = percentileUs(changeNs, 0.95);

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
    result.idleLayoutMedianUs = percentileUs(idleLayNs, 0.5);

    timer.restart();
    for (int i = 0; i < steps; ++i) {
        const qint64 t0 = timer.nsecsElapsed();
        qmltui::ItemPaintTraversal::paintSubtree(root, buffer, 0, 0);
        idlePaintNs.push_back(timer.nsecsElapsed() - t0);
    }
    result.idlePaintMedianUs = percentileUs(idlePaintNs, 0.5);

    object.reset();
    engine.collectGarbage();
    return result;
}

// Allocated heap bytes per delegate on an eager Repeater (after type warmup).
double bytesPerDelegate(const QString& delegateName, int count) {
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../qml"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    QQmlComponent component(&engine);
    component.setData(
        (QStringLiteral("pragma ComponentBehavior: Bound\n"
                        "import QmlTui\nimport QmlTui.Controls\n"
                        "Column { width: 80; Repeater { model: benchmarkModel; delegate: %1 } }")
             .arg(delegates.value(delegateName)))
            .toUtf8(),
        QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << component.errorString();
        return -1.0;
    }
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

bool writeJson(const QString& path, int rows, int steps, const std::vector<Phase>& phases,
               const QList<QPair<QString, double>>& delegateBytes) {
    QJsonArray array;
    for (const Phase& p : phases) {
        array.append(QJsonObject{
            {QStringLiteral("view"), p.view},
            {QStringLiteral("delegate"), p.delegate},
            {QStringLiteral("bound"), p.bound},
            {QStringLiteral("delegatesCreated"), p.delegatesCreated},
            {QStringLiteral("createUs"), p.createUs},
            {QStringLiteral("perDelegateUs"), p.perDelegateUs},
            {QStringLiteral("scrollMedianUs"), p.scrollMedianUs},
            {QStringLiteral("scrollP95Us"), p.scrollP95Us},
            {QStringLiteral("changeMedianUs"), p.changeMedianUs},
            {QStringLiteral("changeP95Us"), p.changeP95Us},
            {QStringLiteral("idleLayoutMedianUs"), p.idleLayoutMedianUs},
            {QStringLiteral("idlePaintMedianUs"), p.idlePaintMedianUs},
            {QStringLiteral("readsPerScrollStep"), p.readsPerScrollStep},
        });
    }
    QJsonObject memObj;
    for (const auto& entry : delegateBytes)
        memObj.insert(entry.first, entry.second);

    const QJsonObject root{
        {QStringLiteral("benchmark"), QStringLiteral("view_phases")},
        {QStringLiteral("qtVersion"), QString::fromLatin1(qVersion())},
        {QStringLiteral("rows"), rows},
        {QStringLiteral("steps"), steps},
        {QStringLiteral("phases"), array},
        {QStringLiteral("delegateHeapBytes"), memObj},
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
    QCoreApplication application(argc, argv);
    qmltui::ListView linkList;
    qmltui::GridView linkGrid;
    qmltui::TableView linkTable;
    qmltui::TreeView linkTree;
    qmltui::Repeater linkRepeater;
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../qml"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    const QStringList args = application.arguments();

    if (args.size() >= 5 && args[1] == QLatin1String("--loop")) {
        // Scroll forever (for stack sampling with an external debugger).
#ifdef __linux__
        prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY, 0, 0, 0);
#endif
        CountModel model(100000);
        engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &model);
        QQmlComponent component(&engine);
        component.setData(viewQml(args[2], args[3], false).toUtf8(), QUrl());
        if (!component.isReady()) {
            qCritical().noquote() << component.errorString();
            return 1;
        }
        std::unique_ptr<QObject> object(component.create());
        auto* root = qobject_cast<qmltui::Item*>(object.get());
        qmltui::TextGridBuffer buffer;
        buffer.resize(80, 24);
        QElapsedTimer clock;
        clock.start();
        const qint64 seconds = args[4].toLongLong();
        for (int i = 1; clock.elapsed() < seconds * 1000; ++i) {
            if (auto* list = qobject_cast<qmltui::ListView*>(root))
                list->setContentY(i % 90000);
            else if (auto* grid = qobject_cast<qmltui::GridView*>(root))
                grid->setContentY(i % 20000);
            else if (auto* table = qobject_cast<qmltui::TableView*>(root))
                table->setSelectedRow(24 + i % 90000);
            else if (auto* tree = qobject_cast<qmltui::TreeView*>(root))
                tree->setCurrentIndex(24 + i % 90000);
            qmltui::ItemPaintTraversal::renderSubtree(root, buffer, 0, 0);
        }
        return 0;
    }

    int steps = 500;
    QString jsonPath;
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--rows") && i + 1 < args.size()) {
            g_rows = std::max(100, args[++i].toInt());
        } else if (args[i] == QLatin1String("--steps") && i + 1 < args.size()) {
            steps = std::max(1, args[++i].toInt());
        } else if (args[i] == QLatin1String("--json") && i + 1 < args.size()) {
            jsonPath = args[++i];
        } else {
            qCritical().noquote() << "Unknown or incomplete argument:" << args[i];
            return 1;
        }
    }

    QTextStream out(stdout);
    out << "model rows: " << g_rows << ", steps: " << steps << " (median us)\n";
    out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10\n")
               .arg("view", -9)
               .arg("delegate", -9)
               .arg("bound", -5)
               .arg("created", 7)
               .arg("us/deleg", 9)
               .arg("scroll us", 9)
               .arg("change us", 9)
               .arg("idle lay", 8)
               .arg("idle paint", 10)
               .arg("reads/step", 10);

    // Warm the engine once so the first row does not pay for type compilation.
    (void)measure(engine, QStringLiteral("ListView"), QStringLiteral("text"), false, 10);

    std::vector<Phase> phases;
    for (const QString& view : {QStringLiteral("ListView"), QStringLiteral("GridView"),
                                QStringLiteral("TableView"), QStringLiteral("TreeView")}) {
        for (const QString& delegate :
             {QStringLiteral("text"), QStringLiteral("rect"), QStringLiteral("standard"),
              QStringLiteral("dlg-span"), QStringLiteral("builtin"), QStringLiteral("cpp-span"),
              QStringLiteral("js-span")}) {
            if ((delegate == QLatin1String("builtin") || delegate == QLatin1String("cpp-span") ||
                 delegate == QLatin1String("js-span")) &&
                view != QLatin1String("TableView") && view != QLatin1String("TreeView"))
                continue;
            for (bool bound : {false, true}) {
                if (bound && delegate != QLatin1String("text") &&
                    delegate != QLatin1String("dlg-span"))
                    continue;
                if (!bound && delegate == QLatin1String("dlg-span")) continue;
                const Phase p = measure(engine, view, delegate, bound, steps);
                phases.push_back(p);
                out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10\n")
                           .arg(p.view, -9)
                           .arg(p.delegate, -9)
                           .arg(bound ? "yes" : "no", -5)
                           .arg(p.delegatesCreated, 7)
                           .arg(p.perDelegateUs, 9, 'f', 1)
                           .arg(p.scrollMedianUs, 9, 'f', 1)
                           .arg(p.changeMedianUs, 9, 'f', 1)
                           .arg(p.idleLayoutMedianUs, 8, 'f', 1)
                           .arg(p.idlePaintMedianUs, 10, 'f', 1)
                           .arg(p.readsPerScrollStep, 10, 'f', 1);
            }
        }
    }

    const int memCount = std::min(2000, g_rows);
    QList<QPair<QString, double>> memResults;
    out << "\nAllocated heap bytes per delegate (Repeater, " << memCount << " rows):\n";
    for (const QString& delegate : {QStringLiteral("text"), QStringLiteral("rect"),
                                    QStringLiteral("standard"), QStringLiteral("dlg-span")}) {
        const double bytes = bytesPerDelegate(delegate, memCount);
        memResults.append({delegate, bytes});
        out << QStringLiteral("  %1 %2\n").arg(delegate, -9).arg(bytes, 8, 'f', 0);
    }
    out.flush();

    if (!jsonPath.isEmpty() && !writeJson(jsonPath, g_rows, steps, phases, memResults)) return 1;
    return 0;
}
