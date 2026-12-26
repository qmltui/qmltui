// Multi-column TableView virtualization benchmark across 1k, 10k, and 1M rows,
// simple vs. composite cell delegates, and direct models vs. descending
// QSortFilterProxyModel sorting. Verifies zero delegate churn during steady-state
// scrolling and live dataChanged bursts.
//
// Usage: benchmark_table_view [--rows 1000,10000,1000000] [--steps N] [--json <path>]

#include <QAbstractTableModel>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QTextStream>
#include <QmlTui/Core/Items/TableView.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>
#include "../TestPaint.h"
#include "BenchmarkModels.h"

namespace {

class BenchmarkTable final : public QAbstractTableModel {
public:
    explicit BenchmarkTable(int count) : rows(count) {}
    int rows;
    int revision = 0;
    mutable qint64 reads = 0;

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : rows;
    }

    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : 4;
    }

    QHash<int, QByteArray> roleNames() const override {
        return {
            {Qt::DisplayRole, "display"}, {Qt::UserRole, "order"}, {Qt::UserRole + 1, "detail"}};
    }

    QVariant data(const QModelIndex& index, int role) const override {
        ++reads;
        if (!index.isValid()) return {};
        if (role == Qt::DisplayRole)
            return QStringLiteral("%1:%2:%3").arg(index.row()).arg(index.column()).arg(revision);
        if (role == Qt::UserRole) return index.row();
        if (role == Qt::UserRole + 1) return QStringLiteral("detail");
        return {};
    }

    void change(int first, int last) {
        ++revision;
        emit dataChanged(index(first, 0), index(last, 3), {Qt::DisplayRole});
    }
};

using qmltui::bench::percentileUs;

struct OperationResult {
    QString operation;
    qint64 modelReads = 0;
    qint64 created = 0;
    qint64 destroyed = 0;
    double signalMedianUs = 0.0;
    double signalP95Us = 0.0;
    double renderMedianUs = 0.0;
    double renderP95Us = 0.0;
};

struct CaseResult {
    int rows = 0;
    bool complex = false;
    bool useProxy = false;
    double initialSortMs = 0.0;
    double initialRenderUs = 0.0;
    int delegates = 0;
    std::vector<OperationResult> operations;
};

bool benchmarkCase(QQmlEngine& engine, int rows, bool complex, bool useProxy, int steps,
                   std::vector<CaseResult>& outResults) {
    BenchmarkTable source(rows);
    QSortFilterProxyModel proxy;
    proxy.setSortRole(Qt::UserRole);
    QElapsedTimer timer;
    timer.start();
    if (useProxy) {
        proxy.setSourceModel(&source);
        proxy.sort(0, Qt::DescendingOrder);
        (void)proxy.rowCount(); // Include lazy mapping construction in setup cost.
    }
    const double sortMs = timer.nsecsElapsed() / 1e6;
    auto* model = useProxy ? static_cast<QAbstractItemModel*>(&proxy) : &source;

    QQmlComponent component(&engine);
    const QByteArray leaf =
        complex ? R"(
        delegate: Rectangle {
            id: cell
            required property string display
            required property string detail
            required property bool current
            color: current ? "blue" : "black"
            Text { text: cell.display; width: 18; color: "white" }
            Rectangle { x: 18; width: 1; height: 1; color: "cyan" }
        }
    )"
                : R"(delegate: Text { required property string display; text: display })";
    component.setData(QByteArray(R"(
        pragma ComponentBehavior: Bound
        import QtQml
        import QmlTui
        TableView {
            required property var inputModel
            width: 80; height: 24
            columns: [{title:"A",width:20},{title:"B",width:20},{title:"C",width:20},{title:"D",width:20}]
            model: inputModel
    )") + leaf + "}",
                      QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << component.errorString();
        return false;
    }

    qmltui::TextGridBuffer buffer;
    if (!buffer.resize(80, 24)) return false;

    timer.restart();
    std::unique_ptr<QObject> object(
        component.createWithInitialProperties({{"inputModel", QVariant::fromValue(model)}}));
    auto* table = qobject_cast<qmltui::TableView*>(object.get());
    if (!table) return false;
    auto paint = [&] {
        buffer.clear();
        qmltui::testing::paintItem(table, buffer, 0, 0);
    };
    paint();
    const double initialRenderUs = timer.nsecsElapsed() / 1000.0;
    if (table->childItems().isEmpty()) return false;

    qint64 created = 0;
    qint64 destroyed = 0;
    QSet<qmltui::Item*> watched;
    const auto watch = [&] {
        for (auto* item : table->childItems()) {
            if (watched.contains(item)) continue;
            watched.insert(item);
            ++created;
            QObject::connect(item, &QObject::destroyed, table, [&, item] {
                ++destroyed;
                watched.remove(item);
            });
        }
    };
    watch();

    CaseResult caseRes;
    caseRes.rows = rows;
    caseRes.complex = complex;
    caseRes.useProxy = useProxy;
    caseRes.initialSortMs = sortMs;
    caseRes.initialRenderUs = initialRenderUs;
    caseRes.delegates = int(table->childItems().size());

    const int warmUp = std::min(20, std::max(1, steps / 5));
    const int totalSteps = warmUp + steps;
    for (const QString& operation :
         {QStringLiteral("single"), QStringLiteral("broad"), QStringLiteral("scroll")}) {
        std::vector<qint64> updateSamples;
        std::vector<qint64> renderSamples;
        updateSamples.reserve(static_cast<size_t>(steps));
        renderSamples.reserve(static_cast<size_t>(steps));
        source.reads = 0;
        created = 0;
        destroyed = 0;
        for (int step = 0; step < totalSteps; ++step) {
            if (step == warmUp) {
                source.reads = 0;
                created = 0;
                destroyed = 0;
            }
            timer.start();
            if (operation == QLatin1String("scroll"))
                table->setSelectedRow(std::min(rows - 1, 30 + step));
            else if (operation == QLatin1String("broad"))
                source.change(0, rows - 1);
            else
                source.change(useProxy ? rows - 1 : 0, useProxy ? rows - 1 : 0);
            const qint64 updateNs = timer.nsecsElapsed();
            timer.restart();
            paint();
            const qint64 renderNs = timer.nsecsElapsed();
            watch();
            if (step >= warmUp) {
                updateSamples.push_back(updateNs);
                renderSamples.push_back(renderNs);
            }
        }
        caseRes.operations.push_back(OperationResult{
            operation,
            source.reads,
            created,
            destroyed,
            percentileUs(updateSamples, 0.5),
            percentileUs(updateSamples, 0.95),
            percentileUs(renderSamples, 0.5),
            percentileUs(renderSamples, 0.95),
        });
    }

    bool zeroChurn = true;
    for (const OperationResult& op : caseRes.operations) {
        if (op.created != 0 || op.destroyed != 0) {
            qCritical().noquote() << "Delegate churn detected:" << rows
                                  << (complex ? "complex" : "text")
                                  << (useProxy ? "proxy" : "direct") << op.operation
                                  << "created=" << op.created << "destroyed=" << op.destroyed;
            zeroChurn = false;
        }
    }

    // Disconnect counters before their stack storage is destroyed.
    for (auto* item : table->childItems())
        QObject::disconnect(item, nullptr, table, nullptr);
    outResults.push_back(std::move(caseRes));
    return zeroChurn;
}

void printResults(const std::vector<CaseResult>& results) {
    QTextStream out(stdout);
    out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10 %11\n")
               .arg("rows", 9)
               .arg("delegate", -8)
               .arg("proxy", -5)
               .arg("op", -7)
               .arg("deleg", 5)
               .arg("sig_med", 9)
               .arg("sig_p95", 9)
               .arg("ren_med", 9)
               .arg("ren_p95", 9)
               .arg("reads", 8)
               .arg("churn", 7);
    for (const CaseResult& c : results) {
        for (const OperationResult& op : c.operations) {
            const QString churn = QStringLiteral("%1/%2").arg(op.created).arg(op.destroyed);
            out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10 %11\n")
                       .arg(c.rows, 9)
                       .arg(c.complex ? "complex" : "text", -8)
                       .arg(c.useProxy ? "yes" : "no", -5)
                       .arg(op.operation, -7)
                       .arg(c.delegates, 5)
                       .arg(op.signalMedianUs, 9, 'f', 1)
                       .arg(op.signalP95Us, 9, 'f', 1)
                       .arg(op.renderMedianUs, 9, 'f', 1)
                       .arg(op.renderP95Us, 9, 'f', 1)
                       .arg(op.modelReads, 8)
                       .arg(churn, 7);
        }
    }
    out.flush();
}

bool writeJson(const QString& path, int steps, const std::vector<CaseResult>& results) {
    QJsonArray cases;
    for (const CaseResult& c : results) {
        QJsonArray ops;
        for (const OperationResult& op : c.operations) {
            ops.append(QJsonObject{
                {QStringLiteral("operation"), op.operation},
                {QStringLiteral("modelReads"), op.modelReads},
                {QStringLiteral("created"), op.created},
                {QStringLiteral("destroyed"), op.destroyed},
                {QStringLiteral("signalMedianUs"), op.signalMedianUs},
                {QStringLiteral("signalP95Us"), op.signalP95Us},
                {QStringLiteral("renderMedianUs"), op.renderMedianUs},
                {QStringLiteral("renderP95Us"), op.renderP95Us},
            });
        }
        cases.append(QJsonObject{
            {QStringLiteral("rows"), c.rows},
            {QStringLiteral("delegate"),
             c.complex ? QStringLiteral("complex") : QStringLiteral("text")},
            {QStringLiteral("proxy"), c.useProxy},
            {QStringLiteral("initialSortMs"), c.initialSortMs},
            {QStringLiteral("initialRenderUs"), c.initialRenderUs},
            {QStringLiteral("delegates"), c.delegates},
            {QStringLiteral("operations"), ops},
        });
    }

    const QJsonObject root{
        {QStringLiteral("benchmark"), QStringLiteral("table_view")},
        {QStringLiteral("qtVersion"), QString::fromLatin1(qVersion())},
        {QStringLiteral("steps"), steps},
        {QStringLiteral("cases"), cases},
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
    QCoreApplication app(argc, argv);
    qmltui::TableView linked;

    QList<int> rowCounts = {1'000, 10'000, 1'000'000};
    int steps = 100;
    QString jsonPath;

    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--rows") && i + 1 < args.size()) {
            rowCounts.clear();
            const QStringList parts = args[++i].split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (const QString& part : parts) {
                bool valid = false;
                const int val = part.toInt(&valid);
                if (!valid || val < 50) {
                    qCritical("--rows values must be integers >= 50");
                    return 1;
                }
                rowCounts.append(val);
            }
            if (rowCounts.isEmpty()) return 1;
        } else if (args[i] == QLatin1String("--steps") && i + 1 < args.size()) {
            bool valid = false;
            steps = args[++i].toInt(&valid);
            if (!valid || steps < 1) {
                qCritical("--steps must be >= 1");
                return 1;
            }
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

    std::vector<CaseResult> results;
    bool ok = true;
    for (int rows : rowCounts)
        for (bool complex : {false, true})
            for (bool proxy : {false, true})
                ok &= benchmarkCase(engine, rows, complex, proxy, steps, results);

    printResults(results);
    if (!jsonPath.isEmpty()) ok &= writeJson(jsonPath, steps, results);
    return ok ? 0 : 1;
}
