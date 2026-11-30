// Runtime TUI hot-path benchmarks covering Terminal.Inline + Scrollback
// streaming (plain text, styled Span runs, model-backed delegates with and
// without reuseItems, and live prompt diffRelative updates) plus InputDecoder
// throughput across UTF-8 text, Kitty keys, SGR mouse motion, and pastes.
//
// Usage: benchmark_runtime [--steps N] [--json <path>]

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
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Items/Scrollback.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Items/Text.h>
#include <QmlTui/Core/Items/TextInput.h>
#include <QmlTui/Core/Primitives/Color.h>
#include <QmlTui/Core/Primitives/InputDecoder.h>
#include <QmlTui/Core/Primitives/Span.h>
#include <QmlTui/Core/Primitives/TerminalBackend.h>
#include <QmlTui/Core/Primitives/TerminalCapabilities.h>

namespace {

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

// Synchronous null backend that counts written ANSI bytes without touching a TTY.
class CountingTerminalBackend final : public qmltui::TerminalBackend {
public:
    explicit CountingTerminalBackend(QSize size = QSize(80, 24), QObject* parent = nullptr)
        : qmltui::TerminalBackend(parent), m_size(size) {}

    bool enterRawMode() override { return true; }
    bool leaveRawMode() override { return true; }

    WriteStatus writeSome(const char* /*data*/, size_t size, size_t& offset) override {
        if (offset < size) {
            m_bytesWritten += static_cast<qint64>(size - offset);
            offset = size;
        }
        return WriteStatus::Done;
    }

    bool writeAll(std::string& pending, int /*timeoutMs*/) override {
        m_bytesWritten += static_cast<qint64>(pending.size());
        pending.clear();
        return true;
    }

    bool supportsAsyncOutput() const override { return false; }
    bool setNonBlockingOutput(bool enabled) override { return !enabled; }
    void setWritableNotifications(bool) override {}
    QSize size() const override { return m_size; }
    bool isInteractive() const override { return false; }
    void startInput() override {}
    void stopInput() override {}

    qint64 takeBytesWritten() {
        const qint64 value = m_bytesWritten;
        m_bytesWritten = 0;
        return value;
    }

private:
    QSize m_size;
    qint64 m_bytesWritten = 0;
};

// Append-only C++ list model used to drive Scrollback delegate rendering.
class LogAppendModel final : public QAbstractListModel {
public:
    explicit LogAppendModel(QObject* parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : m_entries.size();
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size()) return {};
        if (role == Qt::DisplayRole) return m_entries[index.row()];
        if (role == Qt::UserRole) return QStringLiteral("INFO");
        return {};
    }

    QHash<int, QByteArray> roleNames() const override {
        return {{Qt::DisplayRole, "message"}, {Qt::UserRole, "level"}};
    }

    void appendBatch(int count, int baseId) {
        const int first = m_entries.size();
        beginInsertRows(QModelIndex(), first, first + count - 1);
        for (int i = 0; i < count; ++i) {
            m_entries.append(QStringLiteral("[step %1] worker completed job #%2 in 1.4ms")
                                 .arg(baseId + i)
                                 .arg((baseId + i) * 17));
        }
        endInsertRows();
    }

private:
    QStringList m_entries;
};

struct InlineResult {
    QString scenario;
    int rowsPerStep = 0;
    double medianUs = 0.0;
    double p95Us = 0.0;
    double rowsPerSec = 0.0;
    qint64 bytesMedian = 0;
};

struct InputResult {
    QString scenario;
    int eventsPerBatch = 0;
    qint64 payloadBytes = 0;
    double medianUs = 0.0;
    double p95Us = 0.0;
    double throughputMBs = 0.0;
};

// Pumps the Qt event loop until TerminalEngine commits at least one new frame.
bool flushFrame(qmltui::TerminalEngine* engine) {
    const quint64 before = engine->frameSequence();
    for (int spin = 0; spin < 100 && engine->frameSequence() == before; ++spin)
        QCoreApplication::processEvents(QEventLoop::AllEvents);
    return engine->frameSequence() > before;
}

bool measureInlineSuite(QQmlEngine& engine, int steps, std::vector<InlineResult>& outResults) {
    CountingTerminalBackend* activeBackend = nullptr;
    qmltui::TerminalBackend::setFactory([&activeBackend](int) {
        auto backend = std::make_unique<CountingTerminalBackend>(QSize(80, 24));
        activeBackend = backend.get();
        return backend;
    });

    const auto cleanupFactory = qScopeGuard([] { qmltui::TerminalBackend::setFactory(nullptr); });

    const auto runInlineSession = [&](const QString& name, const QString& qml, int rowsPerStep,
                                      const std::function<void(qmltui::Terminal*, int)>& stepFn) {
        QQmlComponent component(&engine);
        component.setData(qml.toUtf8(), QUrl());
        if (!component.isReady()) {
            qCritical().noquote() << name << component.errorString();
            return false;
        }
        std::unique_ptr<QObject> obj(component.create());
        auto* terminal = qobject_cast<qmltui::Terminal*>(obj.get());
        if (!terminal) {
            qCritical().noquote() << name << "root is not Terminal";
            return false;
        }
        auto* termEngine = terminal->engine();
        termEngine->setMaxFrameRate(0);
        termEngine->setScrollbackQueueLimit(16 * 1024 * 1024);
        qmltui::TerminalCapabilities caps;
        caps.colorDepth = qmltui::ColorDepth::TrueColor;
        caps.syncOutput = true;
        termEngine->setCapabilities(caps);
        if (!flushFrame(termEngine)) {
            termEngine->requestRender();
            flushFrame(termEngine);
        }
        if (activeBackend) (void)activeBackend->takeBytesWritten();

        const int warm = std::min(15, std::max(1, steps / 5));
        for (int i = 0; i < warm; ++i) {
            stepFn(terminal, i);
            if (!flushFrame(termEngine)) {
                termEngine->requestRender();
                flushFrame(termEngine);
            }
            if (activeBackend) (void)activeBackend->takeBytesWritten();
        }

        std::vector<qint64> durationsNs;
        std::vector<qint64> bytesList;
        durationsNs.reserve(static_cast<size_t>(steps));
        bytesList.reserve(static_cast<size_t>(steps));

        QElapsedTimer timer;
        for (int i = 0; i < steps; ++i) {
            timer.start();
            stepFn(terminal, warm + i);
            if (!flushFrame(termEngine)) {
                termEngine->requestRender();
                flushFrame(termEngine);
            }
            const qint64 elapsedNs = timer.nsecsElapsed();
            const qint64 bytes = activeBackend ? activeBackend->takeBytesWritten() : 0;
            durationsNs.push_back(elapsedNs);
            bytesList.push_back(bytes);
        }

        const double medUs = percentileUs(durationsNs, 0.5);
        const double p95Us = percentileUs(durationsNs, 0.95);
        const double rowsPerSec =
            (rowsPerStep > 0 && medUs > 0.0) ? (double(rowsPerStep) * 1e6 / medUs) : 0.0;
        outResults.push_back(InlineResult{
            name,
            rowsPerStep,
            medUs,
            p95Us,
            rowsPerSec,
            percentileInt(bytesList, 0.5),
        });

        termEngine->stop();
        obj.reset();
        activeBackend = nullptr;
        engine.collectGarbage();
        return true;
    };

    const QString baseInlineQml = QStringLiteral(R"(
        pragma ComponentBehavior: Bound
        import QtQml
        import QmlTui
        Terminal {
            mode: Terminal.Inline
            Scrollback {
                id: history
                objectName: "history"
            }
            Column {
                width: parent.width
                Text {
                    objectName: "statusLine"
                    text: "Streaming session active"
                    color: "cyan"
                }
                TextInput {
                    objectName: "prompt"
                    width: parent.width
                    height: 1
                    text: "> "
                    focus: true
                }
            }
        }
    )");

    bool ok = true;

    // 1. Scrollback::print(QString) — single line per frame.
    ok &= runInlineSession(QStringLiteral("scrollback_print_1"), baseInlineQml, 1,
                           [](qmltui::Terminal* term, int step) {
                               auto* sb =
                                   term->findChild<qmltui::Scrollback*>(QStringLiteral("history"));
                               sb->print(QStringLiteral("[12:00:%1] Completed task #%2 (status=OK)")
                                             .arg(step % 60, 2, 10, QLatin1Char('0'))
                                             .arg(step));
                           });

    // 2. Scrollback::print(QString) — 20-line burst per frame (LLM/log streaming).
    ok &= runInlineSession(
        QStringLiteral("scrollback_print_20"), baseInlineQml, 20,
        [](qmltui::Terminal* term, int step) {
            auto* sb = term->findChild<qmltui::Scrollback*>(QStringLiteral("history"));
            for (int row = 0; row < 20; ++row) {
                sb->print(QStringLiteral("[12:00:%1] stream chunk %2.%3: verified 128 items")
                              .arg(step % 60, 2, 10, QLatin1Char('0'))
                              .arg(step)
                              .arg(row));
            }
        });

    // 3. Scrollback::print(QList<Span>) — 20 styled Span rows per frame.
    const qmltui::Color green("#2cde85");
    const qmltui::Color muted("#8b949e");
    const qmltui::Color cyan("#58a6ff");
    qmltui::TextStyle passStyle(green);
    passStyle.setBold(true);
    ok &= runInlineSession(
        QStringLiteral("scrollback_spans_20"), baseInlineQml, 20,
        [&](qmltui::Terminal* term, int step) {
            auto* sb = term->findChild<qmltui::Scrollback*>(QStringLiteral("history"));
            for (int row = 0; row < 20; ++row) {
                const QList<qmltui::Span> spans{
                    qmltui::Span(QStringLiteral("PASS "), passStyle),
                    qmltui::Span(QStringLiteral("suite::case_%1 ").arg(step * 20 + row), cyan),
                    qmltui::Span(QStringLiteral("(0.4 ms)"), muted),
                };
                sb->print(spans);
            }
        });

    // 4 & 5. Model-backed Scrollback with delegate reuseItems=true vs reuseItems=false.
    for (bool reuse : {true, false}) {
        LogAppendModel logModel;
        engine.rootContext()->setContextProperty(QStringLiteral("logModel"), &logModel);
        const QString delegateQml =
            QStringLiteral(R"(
                pragma ComponentBehavior: Bound
                import QtQml
                import QmlTui
                Terminal {
                    mode: Terminal.Inline
                    Scrollback {
                        objectName: "history"
                        model: logModel
                        reuseItems: %1
                        delegate: Row {
                            id: entry
                            required property string level
                            required property string message
                            width: 80
                            height: 1
                            spacing: 1
                            Text { text: "[" + entry.level + "]"; color: "green"; bold: true }
                            Text { text: entry.message }
                        }
                    }
                    Text { text: "Ready"; dim: true }
                }
            )")
                .arg(reuse ? QStringLiteral("true") : QStringLiteral("false"));
        ok &= runInlineSession(
            reuse ? QStringLiteral("scrollback_dlg_reuse") : QStringLiteral("scrollback_dlg_fresh"),
            delegateQml, 10,
            [&logModel](qmltui::Terminal*, int step) { logModel.appendBatch(10, step * 10); });
    }

    // 6. Live prompt typing (diffRelative update of bottom prompt without scrollback emission).
    ok &= runInlineSession(
        QStringLiteral("inline_prompt_edit"), baseInlineQml, 1,
        [](qmltui::Terminal* term, int step) {
            auto* prompt = term->findChild<qmltui::TextInput*>(QStringLiteral("prompt"));
            prompt->setText(QStringLiteral("> query status --filter=node-%1").arg(step));
        });

    return ok;
}

void measureInputDecoder(int steps, std::vector<InputResult>& outResults) {
    struct PayloadSpec {
        QString name;
        int events;
        std::string payload;
    };

    std::vector<PayloadSpec> specs;

    // 1. 1,000 mixed ASCII + UTF-8 text characters.
    {
        std::string buf;
        const std::string sample = "Hello, world! 日本語 café ";
        int count = 0;
        while (count < 1000) {
            buf += sample;
            count += 23; // 23 Unicode characters per repetition
        }
        specs.push_back({QStringLiteral("input_utf8_text"), count, std::move(buf)});
    }

    // 2. 1,000 Kitty keyboard protocol key events (press + modifiers).
    {
        std::string buf;
        buf.reserve(12000);
        for (int i = 0; i < 1000; ++i) {
            buf += "\033[";
            buf += std::to_string(97 + (i % 26));
            buf += ";5:1u";
        }
        specs.push_back({QStringLiteral("input_kitty_keys"), 1000, std::move(buf)});
    }

    // 3. 1,000 SGR mouse motion sequences.
    {
        std::string buf;
        buf.reserve(16000);
        for (int i = 0; i < 1000; ++i) {
            buf += "\033[<35;";
            buf += std::to_string(1 + (i % 80));
            buf += ";";
            buf += std::to_string(1 + (i % 24));
            buf += "M";
        }
        specs.push_back({QStringLiteral("input_sgr_mouse"), 1000, std::move(buf)});
    }

    // 4. 64 KiB bracketed paste block.
    {
        std::string buf = "\033[200~";
        const std::string line =
            "const value = computeMetric(frame, delta); // sample pasted source line\n";
        while (buf.size() < 65536)
            buf += line;
        buf += "\033[201~";
        specs.push_back({QStringLiteral("input_paste_64k"), 1, std::move(buf)});
    }

    const int warm = std::min(15, std::max(1, steps / 5));
    for (const PayloadSpec& spec : specs) {
        qmltui::InputDecoder decoder;
        qint64 sink = 0;
        decoder.setKeyEventCallback(
            [&sink](int key, const QString& text, int mod, qmltui::InputDecoder::KeyAction) {
                sink += key + text.size() + mod;
            });
        decoder.setDetailedMouseCallback(
            [&sink](const qmltui::InputDecoder::MouseInput& m) { sink += m.x + m.y + m.button; });
        decoder.setPasteCallback([&sink](const QString& text) { sink += text.size(); });

        for (int i = 0; i < warm; ++i)
            decoder.decode(spec.payload.data(), spec.payload.size());

        std::vector<qint64> durationsNs;
        durationsNs.reserve(static_cast<size_t>(steps));
        QElapsedTimer timer;
        for (int i = 0; i < steps; ++i) {
            timer.start();
            decoder.decode(spec.payload.data(), spec.payload.size());
            durationsNs.push_back(timer.nsecsElapsed());
        }
        if (sink == -1) qWarning() << sink;

        const double medUs = percentileUs(durationsNs, 0.5);
        const double p95Us = percentileUs(durationsNs, 0.95);
        const double mbPerSec =
            medUs > 0.0 ? (double(spec.payload.size()) / (1024.0 * 1024.0)) / (medUs * 1e-6) : 0.0;
        outResults.push_back(InputResult{
            spec.name,
            spec.events,
            static_cast<qint64>(spec.payload.size()),
            medUs,
            p95Us,
            mbPerSec,
        });
    }
}

void printResults(const std::vector<InlineResult>& inlineResults,
                  const std::vector<InputResult>& inputResults) {
    QTextStream out(stdout);
    out << "Terminal.Inline & Scrollback (80x24 TrueColor, median / p95 us):\n";
    out << QStringLiteral("%1 %2 %3 %4 %5 %6\n")
               .arg("scenario", -22)
               .arg("rows/step", 9)
               .arg("med us", 10)
               .arg("p95 us", 10)
               .arg("rows/sec", 12)
               .arg("bytes_med", 10);
    for (const InlineResult& r : inlineResults) {
        out << QStringLiteral("%1 %2 %3 %4 %5 %6\n")
                   .arg(r.scenario, -22)
                   .arg(r.rowsPerStep, 9)
                   .arg(r.medianUs, 10, 'f', 1)
                   .arg(r.p95Us, 10, 'f', 1)
                   .arg(r.rowsPerSec, 12, 'f', 0)
                   .arg(r.bytesMedian, 10);
    }

    out << "\nInputDecoder throughput (median / p95 us):\n";
    out << QStringLiteral("%1 %2 %3 %4 %5 %6\n")
               .arg("scenario", -22)
               .arg("events", 8)
               .arg("bytes", 9)
               .arg("med us", 10)
               .arg("p95 us", 10)
               .arg("MB/s", 10);
    for (const InputResult& r : inputResults) {
        out << QStringLiteral("%1 %2 %3 %4 %5 %6\n")
                   .arg(r.scenario, -22)
                   .arg(r.eventsPerBatch, 8)
                   .arg(r.payloadBytes, 9)
                   .arg(r.medianUs, 10, 'f', 1)
                   .arg(r.p95Us, 10, 'f', 1)
                   .arg(r.throughputMBs, 10, 'f', 1);
    }
    out.flush();
}

bool writeJson(const QString& path, int steps, const std::vector<InlineResult>& inlineResults,
               const std::vector<InputResult>& inputResults) {
    QJsonArray inlineArr;
    for (const InlineResult& r : inlineResults) {
        inlineArr.append(QJsonObject{
            {QStringLiteral("scenario"), r.scenario},
            {QStringLiteral("rowsPerStep"), r.rowsPerStep},
            {QStringLiteral("medianUs"), r.medianUs},
            {QStringLiteral("p95Us"), r.p95Us},
            {QStringLiteral("rowsPerSec"), r.rowsPerSec},
            {QStringLiteral("bytesMedian"), r.bytesMedian},
        });
    }

    QJsonArray inputArr;
    for (const InputResult& r : inputResults) {
        inputArr.append(QJsonObject{
            {QStringLiteral("scenario"), r.scenario},
            {QStringLiteral("eventsPerBatch"), r.eventsPerBatch},
            {QStringLiteral("payloadBytes"), r.payloadBytes},
            {QStringLiteral("medianUs"), r.medianUs},
            {QStringLiteral("p95Us"), r.p95Us},
            {QStringLiteral("throughputMBs"), r.throughputMBs},
        });
    }

    const QJsonObject root{
        {QStringLiteral("benchmark"), QStringLiteral("runtime")},
        {QStringLiteral("qtVersion"), QString::fromLatin1(qVersion())},
        {QStringLiteral("steps"), steps},
        {QStringLiteral("inlineScrollback"), inlineArr},
        {QStringLiteral("inputDecoder"), inputArr},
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
    Q_UNUSED(&qmltui::Terminal::staticMetaObject);
    Q_UNUSED(&qmltui::Scrollback::staticMetaObject);
    Q_UNUSED(&qmltui::TextInput::staticMetaObject);

    int steps = 200;
    QString jsonPath;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--steps") && i + 1 < args.size()) {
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

    std::vector<InlineResult> inlineResults;
    std::vector<InputResult> inputResults;

    bool ok = measureInlineSuite(engine, steps, inlineResults);
    measureInputDecoder(steps, inputResults);

    printResults(inlineResults, inputResults);
    if (!jsonPath.isEmpty()) ok &= writeJson(jsonPath, steps, inlineResults, inputResults);
    return ok ? 0 : 1;
}
