// Standalone headless QmlTui startup and RSS memory probe.
//
// Links strictly Qt6::Core, Qt6::Qml, and QmlTui::Core (no Qt6::Gui or
// Qt6::Quick) so process RSS and mapped shared-library counts reflect an actual
// headless QmlTui application. Prints a single JSON object to stdout.

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSet>
#include <QSize>
#include <QTextStream>
#include <memory>
#include <string>

#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Primitives/TerminalBackend.h>
#include <QmlTui/Core/Primitives/TerminalCapabilities.h>

namespace {

class StartupNullBackend final : public qmltui::TerminalBackend {
public:
    bool enterRawMode() override { return true; }
    bool leaveRawMode() override { return true; }
    WriteStatus writeSome(const char*, size_t size, size_t& offset) override {
        m_bytes += static_cast<qint64>(size - offset);
        offset = size;
        return WriteStatus::Done;
    }
    bool writeAll(std::string& pending, int) override {
        m_bytes += static_cast<qint64>(pending.size());
        pending.clear();
        return true;
    }
    bool supportsAsyncOutput() const override { return false; }
    bool setNonBlockingOutput(bool enabled) override { return !enabled; }
    void setWritableNotifications(bool) override {}
    QSize size() const override { return QSize(80, 24); }
    bool isInteractive() const override { return false; }
    void startInput() override {}
    void stopInput() override {}

    qint64 bytesWritten() const { return m_bytes; }

private:
    qint64 m_bytes = 0;
};

struct ProcessMemory {
    qint64 vmRssKiB = -1;
    qint64 vmHwmKiB = -1;
    int sharedLibCount = -1;
};

ProcessMemory sampleProcessMemory() {
    ProcessMemory mem;
    QFile status(QStringLiteral("/proc/self/status"));
    if (status.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> lines = status.readAll().split('\n');
        for (const QByteArray& line : lines) {
            if (line.startsWith("VmRSS:")) {
                const QList<QByteArray> parts = line.simplified().split(' ');
                if (parts.size() >= 2) mem.vmRssKiB = parts[1].toLongLong();
            } else if (line.startsWith("VmHWM:")) {
                const QList<QByteArray> parts = line.simplified().split(' ');
                if (parts.size() >= 2) mem.vmHwmKiB = parts[1].toLongLong();
            }
        }
    }
    QFile maps(QStringLiteral("/proc/self/maps"));
    if (maps.open(QIODevice::ReadOnly)) {
        QSet<QByteArray> libs;
        const QList<QByteArray> lines = maps.readAll().split('\n');
        for (const QByteArray& line : lines) {
            const qsizetype slash = line.indexOf('/');
            if (slash < 0) continue;
            const QByteArray path = line.mid(slash).trimmed();
            if (path.contains(".so")) libs.insert(path);
        }
        mem.sharedLibCount = int(libs.size());
    }
    return mem;
}

} // namespace

int main(int argc, char** argv) {
    QElapsedTimer totalTimer;
    totalTimer.start();

    StartupNullBackend* activeBackend = nullptr;
    qmltui::TerminalBackend::setFactory([&activeBackend](int) {
        auto backend = std::make_unique<StartupNullBackend>();
        activeBackend = backend.get();
        return backend;
    });

    QCoreApplication app(argc, argv);
    const double appInitUs = totalTimer.nsecsElapsed() / 1000.0;

    Q_UNUSED(&qmltui::Terminal::staticMetaObject);
    QQmlEngine engine;
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../qml"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));

    QQmlComponent component(&engine);
    component.setData(R"(
        pragma ComponentBehavior: Bound
        import QtQml
        import QmlTui
        Terminal {
            title: "Startup Probe"
            Rectangle {
                anchors.centerIn: parent
                width: 40
                height: 7
                border {
                    style: Border.Single
                    color: "#2cde85"
                }
                Text {
                    anchors.centerIn: parent
                    text: "Hello, QmlTui!"
                    bold: true
                }
            }
        }
    )",
                      QUrl());
    if (!component.isReady()) {
        qCritical().noquote() << component.errorString();
        return 1;
    }

    std::unique_ptr<QObject> rootObj(component.create());
    auto* terminal = qobject_cast<qmltui::Terminal*>(rootObj.get());
    if (!terminal) return 1;
    const double afterLoadUs = totalTimer.nsecsElapsed() / 1000.0;

    auto* termEngine = terminal->engine();
    termEngine->setMaxFrameRate(0);
    qmltui::TerminalCapabilities caps;
    caps.colorDepth = qmltui::ColorDepth::TrueColor;
    caps.syncOutput = true;
    termEngine->setCapabilities(caps);
    termEngine->requestRender();
    for (int spin = 0; spin < 100 && termEngine->frameSequence() == 0; ++spin)
        QCoreApplication::processEvents(QEventLoop::AllEvents);
    const double totalUs = totalTimer.nsecsElapsed() / 1000.0;

    const ProcessMemory mem = sampleProcessMemory();
    const qint64 firstFrameBytes = activeBackend ? activeBackend->bytesWritten() : 0;
    const quint64 framesRendered = termEngine->frameSequence();

    termEngine->stop();
    rootObj.reset();
    qmltui::TerminalBackend::setFactory(nullptr);
    if (framesRendered == 0 || firstFrameBytes <= 0) return 1;

    const QJsonObject out{
        {QStringLiteral("framework"), QStringLiteral("QmlTui")},
        {QStringLiteral("qtVersion"), QString::fromLatin1(qVersion())},
        {QStringLiteral("appInitUs"), appInitUs},
        {QStringLiteral("qmlLoadUs"), afterLoadUs - appInitUs},
        {QStringLiteral("firstFrameUs"), totalUs - afterLoadUs},
        {QStringLiteral("totalUs"), totalUs},
        {QStringLiteral("firstFrameBytes"), firstFrameBytes},
        {QStringLiteral("vmRssKiB"), mem.vmRssKiB},
        {QStringLiteral("vmHwmKiB"), mem.vmHwmKiB},
        {QStringLiteral("sharedLibs"), mem.sharedLibCount},
    };
    QTextStream(stdout) << QJsonDocument(out).toJson(QJsonDocument::Compact) << "\n";
    return 0;
}
