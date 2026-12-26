// Per-frame rendering, layout, Unicode, and ANSI diff cost for representative
// terminal scenes.
//
// Each scenario is painted into a TextGridBuffer through the same traversal the
// engine uses, then diffed against the previous frame with a reusable output
// buffer, so update, paint, and diff costs are timed separately. Every scene
// runs twice per viewport size: idle (no mutation between frames; the diff must
// be empty) and mutating. A dedicated color-depth pass also times TrueColor,
// Ansi256, and Ansi16 SGR diff encoding.
//
// Usage: benchmark_render [--json <path>] [--strict] [--frames <count>]
//   --strict  exit non-zero if an idle frame produced diff bytes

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
#include <QSize>
#include <QTextStream>
#include <QVariantList>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <QmlTui/Controls/Sparkline.h>
#include <QmlTui/Core/Items/Canvas.h>
#include <QmlTui/Core/Items/GridLayout.h>
#include <QmlTui/Core/Items/Item.h>
#include <QmlTui/Core/Items/LinearLayout.h>
#include <QmlTui/Core/Items/ListView.h>
#include <QmlTui/Core/Items/TableView.h>
#include <QmlTui/Core/Primitives/Cell.h>
#include <QmlTui/Core/Primitives/Color.h>
#include "../TestPaint.h"
#include "BenchmarkModels.h"

namespace {

using CountModel = qmltui::bench::IntCountModel;
using qmltui::bench::percentileInt;
using qmltui::bench::percentileUs;

struct Sample {
    qint64 paintNs = 0;
    qint64 diffNs = 0;
    qint64 bytes = 0;
    qint64 updateNs = 0;
};

struct Result {
    QString scenario;
    int width = 0;
    int height = 0;
    bool idle = false;
    double paintMedianUs = 0.0;
    double paintP95Us = 0.0;
    double diffMedianUs = 0.0;
    double diffP95Us = 0.0;
    double updateMedianUs = 0.0;
    double updatePaintMedianUs = 0.0;
    double totalMedianUs = 0.0;
    double totalP95Us = 0.0;
    qint64 bytesMedian = 0;
    qint64 idleBytesMax = 0;
};

struct ColorDepthResult {
    QString depthName;
    int width = 0;
    int height = 0;
    double diffMedianUs = 0.0;
    double diffP95Us = 0.0;
    qint64 bytesMedian = 0;
};

using Mutation = std::function<void(qmltui::Item*, int frame)>;

int warmUpFrames = 10;
int measuredFrames = 200;

Result summarize(const QString& scenario, int width, int height, bool idle,
                 const std::vector<Sample>& samples) {
    std::vector<qint64> paint, diff, bytes, update, updatePaint, total;
    paint.reserve(samples.size());
    diff.reserve(samples.size());
    bytes.reserve(samples.size());
    update.reserve(samples.size());
    updatePaint.reserve(samples.size());
    total.reserve(samples.size());

    qint64 maxBytes = 0;
    for (const Sample& sample : samples) {
        paint.push_back(sample.paintNs);
        diff.push_back(sample.diffNs);
        bytes.push_back(sample.bytes);
        update.push_back(sample.updateNs);
        updatePaint.push_back(sample.updateNs + sample.paintNs);
        total.push_back(sample.updateNs + sample.paintNs + sample.diffNs);
        maxBytes = std::max(maxBytes, sample.bytes);
    }
    Result result;
    result.scenario = scenario;
    result.width = width;
    result.height = height;
    result.idle = idle;
    result.paintMedianUs = percentileUs(paint, 0.5);
    result.paintP95Us = percentileUs(paint, 0.95);
    result.diffMedianUs = percentileUs(diff, 0.5);
    result.diffP95Us = percentileUs(diff, 0.95);
    result.updateMedianUs = percentileUs(update, 0.5);
    result.updatePaintMedianUs = percentileUs(updatePaint, 0.5);
    result.totalMedianUs = percentileUs(total, 0.5);
    result.totalP95Us = percentileUs(total, 0.95);
    result.bytesMedian = percentileInt(bytes, 0.5);
    result.idleBytesMax = idle ? maxBytes : 0;
    return result;
}

// Measure setters separately as well: cached text parsing can run from setText,
// so paint alone does not describe the cost of changing text.
std::vector<Sample> measureItem(qmltui::Item* item, int width, int height, const Mutation& mutate) {
    qmltui::TextGridBuffer previous;
    qmltui::TextGridBuffer next;
    previous.resize(width, height);
    next.resize(width, height);

    std::string ansi;
    ansi.reserve(static_cast<size_t>(width * height) * 4);
    const qmltui::AnsiEncodeOptions encodeOptions{};

    std::vector<Sample> samples;
    samples.reserve(static_cast<size_t>(measuredFrames));
    QElapsedTimer timer;
    for (int frame = 0; frame < warmUpFrames + measuredFrames; ++frame) {
        timer.start();
        if (mutate) mutate(item, frame);
        const qint64 updateNs = mutate ? timer.nsecsElapsed() : 0;
        next.clear();
        timer.start();
        qmltui::testing::paintItem(item, next, 0, 0);
        const qint64 paintedNs = timer.nsecsElapsed();
        ansi.clear();
        previous.diff(next, ansi, encodeOptions);
        const qint64 diffedNs = timer.nsecsElapsed();
        if (frame >= warmUpFrames)
            samples.push_back(
                {paintedNs, diffedNs - paintedNs, static_cast<qint64>(ansi.size()), updateNs});
        previous.swap(next);
    }
    return samples;
}

bool runQmlScenario(QQmlEngine& engine, const QString& name, const QString& qml, int width,
                    int height, const Mutation& mutate, std::vector<Result>& results,
                    const QString& expectedText = {}) {
    QQmlComponent component(&engine);
    component.setData(qml.toUtf8(), QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << name << component.errorString();
        return false;
    }
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{QStringLiteral("width"), width}, {QStringLiteral("height"), height}}));
    auto* item = qobject_cast<qmltui::Item*>(object.get());
    if (!item) {
        qCritical().noquote() << name << "root is not a qmltui::Item";
        return false;
    }
    if (mutate) mutate(item, 0); // Give the idle run a populated scene.

    if (!expectedText.isEmpty()) {
        qmltui::TextGridBuffer frame;
        frame.resize(width, height);
        qmltui::testing::paintItem(item, frame, 0, 0);
        QString text;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x)
                text += QString::fromUtf8(frame.cellAt(x, y).character());
            text += QLatin1Char('\n');
        }
        if (!text.contains(expectedText)) {
            qCritical().noquote() << name << "missing rendered content:" << expectedText;
            return false;
        }
    }

    results.push_back(
        summarize(name, width, height, true, measureItem(item, width, height, nullptr)));
    results.push_back(
        summarize(name, width, height, false, measureItem(item, width, height, mutate)));
    return true;
}

// Raw buffer cost without any items: clear + full fillRect + diff.
void runBufferFill(int width, int height, std::vector<Result>& results) {
    for (bool idle : {true, false}) {
        qmltui::TextGridBuffer previous;
        qmltui::TextGridBuffer next;
        previous.resize(width, height);
        next.resize(width, height);
        std::string ansi;
        ansi.reserve(static_cast<size_t>(width * height) * 4);
        const qmltui::AnsiEncodeOptions encodeOptions{};

        std::vector<Sample> samples;
        samples.reserve(static_cast<size_t>(measuredFrames));
        QElapsedTimer timer;
        for (int frame = 0; frame < warmUpFrames + measuredFrames; ++frame) {
            const uint32_t background = (!idle && (frame % 2)) ? 0xFF203040u : 0xFF102030u;
            timer.start();
            next.clear();
            next.fillRect(0, 0, width, height, " ", 0xFFFFFFFFu, background);
            const qint64 paintedNs = timer.nsecsElapsed();
            ansi.clear();
            previous.diff(next, ansi, encodeOptions);
            const qint64 diffedNs = timer.nsecsElapsed();
            if (frame >= warmUpFrames)
                samples.push_back(
                    {paintedNs, diffedNs - paintedNs, static_cast<qint64>(ansi.size()), 0});
            previous.swap(next);
        }
        results.push_back(summarize(QStringLiteral("buffer_fill"), width, height, idle, samples));
    }
}

// Measures ANSI/SGR diff encoding across TrueColor, Ansi256, and Ansi16 on a
// colorful multi-row frame where 25% of rows mutate each frame.
void runColorDepthDiff(int width, int height, std::vector<ColorDepthResult>& outResults) {
    struct DepthSpec {
        const char* name;
        qmltui::ColorDepth depth;
    };
    constexpr DepthSpec specs[] = {
        {"TrueColor", qmltui::ColorDepth::TrueColor},
        {"Indexed256", qmltui::ColorDepth::Indexed256},
        {"Basic16", qmltui::ColorDepth::Basic16},
        {"Mono", qmltui::ColorDepth::Mono},
    };

    const auto fillColorful = [width, height](qmltui::TextGridBuffer& buf, int phase) {
        buf.clear();
        for (int y = 0; y < height; ++y) {
            const int band = (y % 4 == 0) ? phase : 0;
            for (int x = 0; x < width; ++x) {
                const uint8_t r = static_cast<uint8_t>((x * 7 + y * 13 + band * 29) & 0xFF);
                const uint8_t g = static_cast<uint8_t>((x * 3 + y * 19 + band * 17) & 0xFF);
                const uint8_t b = static_cast<uint8_t>((x * 11 + y * 5 + band * 23) & 0xFF);
                const uint32_t fg = 0xFF000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) | b;
                const uint32_t bg =
                    0xFF000000u | (uint32_t(r / 4) << 16) | (uint32_t(g / 4) << 8) | (b / 4);
                const char glyph[2] = {static_cast<char>('!' + ((x + y + band) % 90)), '\0'};
                const auto attr =
                    (x % 8 == 0) ? qmltui::TextAttribute::Bold : qmltui::TextAttribute::None;
                buf.setGrapheme(x, y, QByteArrayView(glyph, 1), 1, fg, bg, attr);
            }
        }
    };

    for (const DepthSpec& spec : specs) {
        qmltui::TextGridBuffer previous;
        qmltui::TextGridBuffer next;
        previous.resize(width, height);
        next.resize(width, height);
        fillColorful(previous, 0);

        std::string ansi;
        ansi.reserve(static_cast<size_t>(width * height) * 24);
        qmltui::AnsiEncodeOptions opts{};
        opts.colorDepth = spec.depth;

        std::vector<qint64> diffNs;
        std::vector<qint64> bytes;
        diffNs.reserve(static_cast<size_t>(measuredFrames));
        bytes.reserve(static_cast<size_t>(measuredFrames));

        QElapsedTimer timer;
        for (int frame = 0; frame < warmUpFrames + measuredFrames; ++frame) {
            fillColorful(next, frame + 1);
            ansi.clear();
            timer.start();
            previous.diff(next, ansi, opts);
            const qint64 elapsedNs = timer.nsecsElapsed();
            if (frame >= warmUpFrames) {
                diffNs.push_back(elapsedNs);
                bytes.push_back(static_cast<qint64>(ansi.size()));
            }
            previous.swap(next);
        }

        outResults.push_back(ColorDepthResult{
            QString::fromLatin1(spec.name),
            width,
            height,
            percentileUs(diffNs, 0.5),
            percentileUs(diffNs, 0.95),
            percentileInt(bytes, 0.5),
        });
    }
}

QString textRowsQml() {
    QString qml = QStringLiteral("import QmlTui\nColumn {\n");
    for (int row = 0; row < 50; ++row) {
        qml +=
            QStringLiteral(
                "    Text { objectName: \"row%1\"; text: \"<b>Row %1</b> \\u001b[32mOK\\u001b[0m "
                "lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor "
                "incididunt ut labore et dolore magna aliqua\" }\n")
                .arg(row);
    }
    qml += QStringLiteral("}\n");
    return qml;
}

// 50 rows exercising CJK double-width glyphs, combining accents, regional
// indicator flags (inline 8 B), and ZWJ emoji clusters (interned > 11 B).
QString unicodeRowsQml() {
    QString qml = QStringLiteral("import QmlTui\nColumn {\n");
    for (int row = 0; row < 50; ++row) {
        qml += QStringLiteral("    Text { objectName: \"urow%1\"; "
                              "text: \"Row %1 日本語ログ・データ処理 cafe\\u0301 "
                              "🇯🇵 👨‍👩‍👧‍👦 status=OK\" }\n")
                   .arg(row);
    }
    qml += QStringLiteral("}\n");
    return qml;
}

const char* gridLayoutQml = R"(
pragma ComponentBehavior: Bound
import QtQml
import QmlTui

ColumnLayout {
    id: root
    property int frame: 0
    spacing: 0

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 3
        border {
            style: Border.Single
            color: "cyan"
        }
        RowLayout {
            anchors.fill: parent
            Text {
                text: "Cluster Telemetry"
                bold: true
                Layout.fillWidth: true
            }
            Text {
                text: "Frame #" + root.frame
                color: "green"
            }
        }
    }

    GridLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        columns: 2
        rowSpacing: 0
        columnSpacing: 1

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            border { style: Border.Rounded; color: "gray" }
            ColumnLayout {
                anchors.fill: parent
                Text { text: "CPU"; bold: true; color: "cyan" }
                Text { text: ((root.frame * 7) % 100) + "% active" }
                Text { text: "16 cores online"; dim: true }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            border { style: Border.Rounded; color: "gray" }
            ColumnLayout {
                anchors.fill: parent
                Text { text: "Memory"; bold: true; color: "green" }
                Text { text: (4120 + (root.frame % 64)) + " MiB / 16384 MiB" }
                Text { text: "Zero swap pressure"; dim: true }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            border { style: Border.Rounded; color: "gray" }
            ColumnLayout {
                anchors.fill: parent
                Text { text: "Network"; bold: true; color: "yellow" }
                Text { text: "RX " + (120 + (root.frame % 80)) + " MB/s" }
                Text { text: "TX " + (45 + (root.frame % 30)) + " MB/s"; dim: true }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            border { style: Border.Rounded; color: "gray" }
            ColumnLayout {
                anchors.fill: parent
                Text { text: "Queues"; bold: true; color: "magenta" }
                Text { text: "Pending: " + (root.frame % 12) }
                Text { text: "Dropped: 0"; dim: true }
            }
        }
    }

    Text {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        text: "Ready · 0 warnings · [Q] Quit"
        dim: true
    }
}
)";

QVariantList compositeHistory(int frame) {
    QVariantList history;
    for (int i = 0; i < 40; ++i)
        history.append(50.0 + 40.0 * std::sin((frame + i) * 0.35));
    return history;
}

QVariantList compositeRows(int frame) {
    QVariantList rows;
    for (int row = 0; row < 40; ++row) {
        rows.append(
            QVariant::fromValue(QVariantList{1000 + row, QStringLiteral("process-%1").arg(row),
                                             QStringLiteral("%1%").arg((row * 7 + frame) % 100)}));
    }
    return rows;
}

const char* compositeQml = R"(
pragma ComponentBehavior: Bound
import QmlTui
import QmlTui.Controls

Item {
    id: root
    property int frame: 0
    property var history: []
    property var rows: []

    Sparkline {
        x: 0; y: 0
        width: Math.floor(root.width / 2)
        height: 6
        values: root.history
        from: 0
        to: 100
        color: "green"
    }
    Canvas {
        x: 0; y: 6
        width: Math.floor(root.width / 2)
        height: root.height - 6
        renderMode: Canvas.Braille
        color: "cyan"
        Line { x1: 0; y1: 0; x2: 60; y2: 40 }
        Line { x1: root.frame % 50; y1: 0; x2: 80; y2: 60 }
        Line { x1: 0; y1: 30; x2: 90; y2: (root.frame * 3) % 60 }
        Circle { cx: 40; cy: 30; radius: 12 + (root.frame % 5) }
    }
    TableView {
        x: Math.floor(root.width / 2); y: 0
        width: root.width - Math.floor(root.width / 2)
        height: root.height
        alternatingRows: true
        showColumnGrid: true
        columns: [
            { title: "PID", width: 8 },
            { title: "NAME", width: 18 },
            { title: "CPU", width: 8, align: "right" }
        ]
        model: root.rows
        cellFormat: (row, column, value) => ({
            text: String(value),
            color: column === 2 ? "green" : "white"
        })
    }
}
)";

const char* rectangleQml = R"(
import QmlTui
Rectangle {
    color: "#102030"
    border {
        style: Border.Double
        color: "#56604a"
    }
}
)";

const char* listViewQml = R"(
pragma ComponentBehavior: Bound
import QmlTui
ListView {
    model: benchmarkModel
    delegate: Rectangle {
        id: rowDelegate
        required property int index
        required property string display
        height: 1
        color: ListView.isCurrentItem ? "blue" : "black"
        Text {
            text: "Row " + rowDelegate.display
            color: "white"
        }
    }
}
)";

void printResults(const std::vector<Result>& results,
                  const std::vector<ColorDepthResult>& depthResults) {
    QTextStream out(stdout);
    out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10\n")
               .arg("scenario", -14)
               .arg("size", 9)
               .arg("mode", -8)
               .arg("upd_med", 9)
               .arg("paint_med", 10)
               .arg("diff_med", 9)
               .arg("tot_med", 10)
               .arg("tot_p95", 10)
               .arg("bytes_med", 10)
               .arg("idle_max", 9);
    for (const Result& r : results) {
        const QString sizeStr = QStringLiteral("%1x%2").arg(r.width).arg(r.height);
        out << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10\n")
                   .arg(r.scenario, -14)
                   .arg(sizeStr, 9)
                   .arg(r.idle ? "idle" : "mutating", -8)
                   .arg(r.updateMedianUs, 9, 'f', 1)
                   .arg(r.paintMedianUs, 10, 'f', 1)
                   .arg(r.diffMedianUs, 9, 'f', 1)
                   .arg(r.totalMedianUs, 10, 'f', 1)
                   .arg(r.totalP95Us, 10, 'f', 1)
                   .arg(r.bytesMedian, 10)
                   .arg(r.idleBytesMax, 9);
    }

    out << "\nColor-depth ANSI diff encoding (25% colorful rows mutated per frame):\n";
    out << QStringLiteral("%1 %2 %3 %4 %5\n")
               .arg("depth", -12)
               .arg("size", 9)
               .arg("diff_med", 10)
               .arg("diff_p95", 10)
               .arg("bytes_med", 10);
    for (const ColorDepthResult& d : depthResults) {
        const QString sizeStr = QStringLiteral("%1x%2").arg(d.width).arg(d.height);
        out << QStringLiteral("%1 %2 %3 %4 %5\n")
                   .arg(d.depthName, -12)
                   .arg(sizeStr, 9)
                   .arg(d.diffMedianUs, 10, 'f', 1)
                   .arg(d.diffP95Us, 10, 'f', 1)
                   .arg(d.bytesMedian, 10);
    }
    out.flush();
}

bool writeJson(const QString& path, const std::vector<Result>& results,
               const std::vector<ColorDepthResult>& depthResults) {
    QJsonArray scenarios;
    for (const Result& result : results) {
        scenarios.append(QJsonObject{
            {QStringLiteral("scenario"), result.scenario},
            {QStringLiteral("width"), result.width},
            {QStringLiteral("height"), result.height},
            {QStringLiteral("mode"),
             result.idle ? QStringLiteral("idle") : QStringLiteral("mutating")},
            {QStringLiteral("paintMedianUs"), result.paintMedianUs},
            {QStringLiteral("paintP95Us"), result.paintP95Us},
            {QStringLiteral("diffMedianUs"), result.diffMedianUs},
            {QStringLiteral("diffP95Us"), result.diffP95Us},
            {QStringLiteral("updateMedianUs"), result.updateMedianUs},
            {QStringLiteral("updatePaintMedianUs"), result.updatePaintMedianUs},
            {QStringLiteral("totalMedianUs"), result.totalMedianUs},
            {QStringLiteral("totalP95Us"), result.totalP95Us},
            {QStringLiteral("bytesMedian"), result.bytesMedian},
            {QStringLiteral("idleBytesMax"), result.idleBytesMax},
        });
    }

    QJsonArray colorDepths;
    for (const ColorDepthResult& d : depthResults) {
        colorDepths.append(QJsonObject{
            {QStringLiteral("colorDepth"), d.depthName},
            {QStringLiteral("width"), d.width},
            {QStringLiteral("height"), d.height},
            {QStringLiteral("diffMedianUs"), d.diffMedianUs},
            {QStringLiteral("diffP95Us"), d.diffP95Us},
            {QStringLiteral("bytesMedian"), d.bytesMedian},
        });
    }

    const QJsonObject root{
        {QStringLiteral("benchmark"), QStringLiteral("render")},
        {QStringLiteral("qtVersion"), QString::fromLatin1(qVersion())},
        {QStringLiteral("cellBytes"), int(sizeof(qmltui::Cell))},
        {QStringLiteral("measuredFrames"), measuredFrames},
        {QStringLiteral("warmUpFrames"), warmUpFrames},
        {QStringLiteral("scenarios"), scenarios},
        {QStringLiteral("colorDepthDiff"), colorDepths},
    };

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qCritical().noquote() << "cannot write" << path;
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    qmltui::ListView ensureListViewLinked;
    qmltui::TableView ensureTableViewLinked;
    qmltui::Sparkline ensureExtrasLinked;
    qmltui::Canvas ensureCanvasLinked;
    qmltui::GridLayout ensureGridLayoutLinked;
    qmltui::ColumnLayout ensureColumnLayoutLinked;

    QString jsonPath;
    bool strict = false;
    const QStringList arguments = application.arguments();
    for (int i = 1; i < arguments.size(); ++i) {
        if (arguments[i] == QLatin1String("--json") && i + 1 < arguments.size())
            jsonPath = arguments[++i];
        else if (arguments[i] == QLatin1String("--strict"))
            strict = true;
        else if (arguments[i] == QLatin1String("--frames") && i + 1 < arguments.size()) {
            bool valid = false;
            measuredFrames = arguments[++i].toInt(&valid);
            if (!valid || measuredFrames < 1 || measuredFrames > 100000) {
                qCritical("--frames must be between 1 and 100000");
                return 1;
            }
            warmUpFrames = std::min(10, std::max(1, measuredFrames / 2));
        } else {
            qCritical().noquote() << "Unknown or incomplete argument:" << arguments[i];
            return 1;
        }
    }

    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../qml"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));

    CountModel listModel(10000);
    engine.rootContext()->setContextProperty(QStringLiteral("benchmarkModel"), &listModel);

    const Mutation toggleColor = [](qmltui::Item* item, int frame) {
        item->setProperty("color",
                          QVariant::fromValue(qmltui::Color((frame % 2) ? "#302010" : "#102030")));
    };
    const Mutation advanceComposite = [](qmltui::Item* item, int frame) {
        item->setProperty("frame", frame);
        item->setProperty("history", compositeHistory(frame));
        item->setProperty("rows", compositeRows(frame));
    };
    const Mutation scrollList = [](qmltui::Item* item, int frame) {
        item->setProperty("contentY", (frame * 3) % 9000);
    };

    std::vector<Result> results;
    std::vector<ColorDepthResult> depthResults;
    bool ok = true;
    for (const QSize size : {QSize(80, 24), QSize(240, 70)}) {
        const int visibleTextRows = std::min(50, size.height());
        // Cache child row pointers on the untimed initial call (frame 0) so
        // QObject::findChild lookup cost is excluded from per-frame update timing.
        const Mutation editOneRow = [visibleTextRows,
                                     cachedRoot = static_cast<qmltui::Item*>(nullptr),
                                     cachedRows = std::vector<QObject*>{}](qmltui::Item* item,
                                                                           int frame) mutable {
            if (cachedRoot != item) {
                cachedRoot = item;
                cachedRows.clear();
                cachedRows.reserve(static_cast<size_t>(visibleTextRows));
                for (int i = 0; i < visibleTextRows; ++i)
                    cachedRows.push_back(item->findChild<QObject*>(QStringLiteral("row%1").arg(i)));
            }
            const int rowIdx = frame % visibleTextRows;
            if (QObject* row = cachedRows[static_cast<size_t>(rowIdx)])
                row->setProperty("text", QStringLiteral("<b>Row %1</b> \u001b[33mBUSY\u001b[0m "
                                                        "frame %2 lorem ipsum dolor sit amet, "
                                                        "consectetur")
                                             .arg(rowIdx)
                                             .arg(frame));
        };
        const Mutation editUnicodeRow =
            [visibleTextRows, cachedRoot = static_cast<qmltui::Item*>(nullptr),
             cachedRows = std::vector<QObject*>{}](qmltui::Item* item, int frame) mutable {
                if (cachedRoot != item) {
                    cachedRoot = item;
                    cachedRows.clear();
                    cachedRows.reserve(static_cast<size_t>(visibleTextRows));
                    for (int i = 0; i < visibleTextRows; ++i)
                        cachedRows.push_back(
                            item->findChild<QObject*>(QStringLiteral("urow%1").arg(i)));
                }
                const int rowIdx = frame % visibleTextRows;
                if (QObject* row = cachedRows[static_cast<size_t>(rowIdx)])
                    row->setProperty(
                        "text", QStringLiteral("Row %1 日本語フレーム#%2 cafe\u0301 "
                                               "🇯🇵 👨‍👩‍👧‍👦 status=SYNC")
                                    .arg(rowIdx)
                                    .arg(frame));
            };
        const Mutation reflowGrid = [size](qmltui::Item* item, int frame) {
            item->setProperty("frame", frame);
            item->setWidth(size.width() - (frame % 2) * 4);
            item->setHeight(size.height() - (frame % 2) * 2);
        };

        runBufferFill(size.width(), size.height(), results);
        ok &= runQmlScenario(engine, QStringLiteral("rectangle"), QString::fromUtf8(rectangleQml),
                             size.width(), size.height(), toggleColor, results);
        ok &= runQmlScenario(engine, QStringLiteral("text_rows"), textRowsQml(), size.width(),
                             size.height(), editOneRow, results);
        ok &= runQmlScenario(engine, QStringLiteral("unicode_text"), unicodeRowsQml(), size.width(),
                             size.height(), editUnicodeRow, results, QStringLiteral("日本語"));
        ok &= runQmlScenario(engine, QStringLiteral("grid_layout"),
                             QString::fromUtf8(gridLayoutQml), size.width(), size.height(),
                             reflowGrid, results, QStringLiteral("Cluster Telemetry"));
        ok &= runQmlScenario(engine, QStringLiteral("composite"), QString::fromUtf8(compositeQml),
                             size.width(), size.height(), advanceComposite, results,
                             QStringLiteral("process-0"));
        ok &= runQmlScenario(engine, QStringLiteral("list_view"), QString::fromUtf8(listViewQml),
                             size.width(), size.height(), scrollList, results);
        runColorDepthDiff(size.width(), size.height(), depthResults);
    }

    printResults(results, depthResults);
    bool idleClean = true;
    for (const Result& result : results) {
        if (result.idle && result.idleBytesMax > 0) {
            idleClean = false;
            qWarning().noquote() << "idle frame produced output:" << result.scenario << result.width
                                 << "x" << result.height << result.idleBytesMax << "bytes";
        }
    }
    if (!jsonPath.isEmpty()) ok &= writeJson(jsonPath, results, depthResults);

    if (!ok) return 1;
    return (strict && !idleClean) ? 2 : 0;
}
