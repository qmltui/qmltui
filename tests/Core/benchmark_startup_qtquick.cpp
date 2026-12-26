// Standalone Qt Quick offscreen startup and RSS memory probe paired with
// benchmark_startup_qmltui.cpp.
//
// Boots QGuiApplication (QT_QPA_PLATFORM=offscreen, Software scene graph),
// loads an equivalent bordered Rectangle + Text scene, renders the first frame
// via QQuickRenderControl, and prints a single JSON object to stdout.

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTextStream>
#include <memory>

#include "BenchmarkProcessMemory.h"

int main(int argc, char** argv) {
    QElapsedTimer totalTimer;
    totalTimer.start();

    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);

    QGuiApplication app(argc, argv);
    const double appInitUs = totalTimer.nsecsElapsed() / 1000.0;

    QImage renderImage(640, 480, QImage::Format_ARGB32_Premultiplied);
    QQuickRenderControl renderControl;
    QQuickWindow window(&renderControl);
    window.setGeometry(0, 0, 640, 480);
    window.setRenderTarget(QQuickRenderTarget::fromPaintDevice(&renderImage));

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        pragma ComponentBehavior: Bound
        import QtQuick
        Item {
            width: 640
            height: 480
            Rectangle {
                anchors.centerIn: parent
                width: 320
                height: 140
                color: "transparent"
                border.width: 1
                border.color: "#2cde85"
                Text {
                    anchors.centerIn: parent
                    text: "Hello, QtQuick!"
                    font.bold: true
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
    auto* root = qobject_cast<QQuickItem*>(rootObj.get());
    if (!root) return 1;
    root->setParentItem(window.contentItem());
    const double afterLoadUs = totalTimer.nsecsElapsed() / 1000.0;

    renderControl.polishItems();
    renderControl.sync();
    renderControl.render();
    const double totalUs = totalTimer.nsecsElapsed() / 1000.0;

    const qmltui::bench::ProcessMemory mem = qmltui::bench::sampleProcessMemory();
    rootObj.reset();

    const QJsonObject out{
        {QStringLiteral("framework"), QStringLiteral("QtQuick")},
        {QStringLiteral("qtVersion"), QString::fromLatin1(qVersion())},
        {QStringLiteral("appInitUs"), appInitUs},
        {QStringLiteral("qmlLoadUs"), afterLoadUs - appInitUs},
        {QStringLiteral("firstFrameUs"), totalUs - afterLoadUs},
        {QStringLiteral("totalUs"), totalUs},
        {QStringLiteral("vmRssKiB"), mem.vmRssKiB},
        {QStringLiteral("vmHwmKiB"), mem.vmHwmKiB},
        {QStringLiteral("sharedLibs"), mem.sharedLibCount},
    };
    QTextStream(stdout) << QJsonDocument(out).toJson(QJsonDocument::Compact) << "\n";
    return 0;
}
