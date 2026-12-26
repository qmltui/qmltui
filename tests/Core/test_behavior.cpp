#include <QTest>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QmlTui/Core/Engine/Animation.h>
#include <QmlTui/Core/Items/Rectangle.h>
#include <QmlTui/Core/Primitives/Color.h>
#include "../TestPaint.h"
#include <memory>

using namespace qmltui;

class TestBehavior : public QObject {
    Q_OBJECT
private slots:
    void boundProperty_data() {
        QTest::addColumn<QString>("declaration");
        QTest::addColumn<QString>("property");
        QTest::newRow("qml-int") << "property int animated: root.requested; x: animated"
                                 << "animated";
        QTest::newRow("qml-real") << "property real animated: root.requested; x: animated"
                                  << "animated";
        QTest::newRow("native-x") << "x: root.requested" << "x";
    }

    void boundProperty() {
        QFETCH(QString, declaration);
        QFETCH(QString, property);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(QString(R"(
            pragma ComponentBehavior: Bound
            import QtQml
            import QmlTui
            Item {
                id: root
                width: 30; height: 1
                property int requested: 0
                Text {
                    text: "X"
                    %1
                    Behavior on %2 { NumberAnimation { duration: 100 } }
                }
            }
        )")
                              .arg(declaration, property)
                              .toUtf8(),
                          QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        auto* root = qobject_cast<Item*>(object.get());
        QVERIFY(root);
        auto* animation = root->findChild<PropertyAnimation*>();
        QVERIFY(animation);
        TextGridBuffer buffer;
        QVERIFY(buffer.resize(30, 1));
        auto markerAt = [&](int x) {
            buffer.clear();
            testing::paintItem(root, buffer, 0, 0);
            return QString::fromUtf8(buffer.cellAt(x, 0).character());
        };
        QCOMPARE(markerAt(0), QString("X"));
        for (int target : {10, 20}) {
            QVERIFY(root->setProperty("requested", target));
            QVERIFY(animation->running());
            animation->tick(0);
            animation->tick(50);
            QCOMPARE(markerAt(target - 5), QString("X"));
            animation->tick(50);
            QVERIFY(!animation->running());
            QCOMPARE(markerAt(target), QString("X"));
        }
        // Retarget while still running: restart from the visible value, and
        // give the new target a complete animation duration.
        QVERIFY(root->setProperty("requested", 0));
        animation->tick(0);
        animation->tick(50);
        QCOMPARE(markerAt(10), QString("X"));
        QVERIFY(root->setProperty("requested", 20));
        animation->tick(0);
        QCOMPARE(markerAt(10), QString("X"));
        animation->tick(50);
        QCOMPARE(markerAt(15), QString("X"));
        animation->tick(50);
        QCOMPARE(markerAt(20), QString("X"));
    }

    void boundColor_data() {
        QTest::addColumn<QString>("declaration");
        QTest::addColumn<QString>("property");
        QTest::newRow("qml-string")
            << "property string animated: root.requested; color: animated" << "animated";
        QTest::newRow("native-color") << "color: root.requested" << "color";
    }

    void boundColor() {
        QFETCH(QString, declaration);
        QFETCH(QString, property);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(QString(R"(
            pragma ComponentBehavior: Bound
            import QtQml
            import QmlTui
            Item {
                id: root
                width: 1; height: 1
                property string requested: "%3"
                Rectangle {
                    width: 1; height: 1
                    %1
                    Behavior on %2 { ColorAnimation { duration: 100 } }
                }
            }
        )")
                              .arg(declaration, property, QStringLiteral("#000000"))
                              .toUtf8(),
                          QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        auto* root = qobject_cast<Item*>(object.get());
        QVERIFY(root);
        auto* animation = root->findChild<PropertyAnimation*>();
        QVERIFY(animation);
        animation->tick(0);
        animation->tick(100);
        TextGridBuffer buffer;
        QVERIFY(buffer.resize(1, 1));
        auto background = [&]() {
            buffer.clear();
            testing::paintItem(root, buffer, 0, 0);
            return buffer.cellAt(0, 0).bgColor;
        };
        QCOMPARE(background(), 0xff000000u);
        for (const QString& target : {"#ffffff", "#000000"}) {
            QVERIFY(root->setProperty("requested", target));
            QVERIFY(animation->running());
            animation->tick(0);
            animation->tick(50);
            QCOMPARE(background(), 0xff7f7f7fu);
            animation->tick(50);
            QCOMPARE(background(), target == "#ffffff" ? 0xffffffffu : 0xff000000u);
        }
    }

    void withoutAnimationPreservesBinding() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            pragma ComponentBehavior: Bound
            import QtQml
            import QmlTui
            Text {
                id: root
                property int requested: 0
                property int animated: root.requested
                text: String(animated)
                Behavior on animated {}
            }
        )",
                          QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        auto* root = qobject_cast<Item*>(object.get());
        QVERIFY(root);
        TextGridBuffer buffer;
        QVERIFY(buffer.resize(1, 1));
        for (int target : {1, 2}) {
            QVERIFY(root->setProperty("requested", target));
            buffer.clear();
            testing::paintItem(root, buffer, 0, 0);
            QCOMPARE(QString::fromUtf8(buffer.cellAt(0, 0).character()), QString::number(target));
        }
    }

    void colorAnimationPreservesSpecialEndpoints() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            pragma ComponentBehavior: Bound
            import QtQml
            import QmlTui
            Rectangle {
                id: root
                property color requested: "#ff0000"
                width: 2; height: 1
                color: requested
                Behavior on color { ColorAnimation { duration: 100 } }
            }
        )",
                          QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        auto* rect = qobject_cast<Rectangle*>(object.get());
        QVERIFY(rect);
        auto* animation = rect->findChild<ColorAnimation*>();
        QVERIFY(animation);
        animation->tick(0);
        animation->tick(100);

        // Transparent endpoint survives completion (not flattened to Color::Default).
        QVERIFY(rect->setProperty("requested", QVariant::fromValue(Color::transparent())));
        QVERIFY(animation->running());
        animation->tick(0);
        animation->tick(100);
        QVERIFY(rect->color().isTransparent());

        TextGridBuffer buffer;
        QVERIFY(buffer.resize(2, 1));
        buffer.fillRect(0, 0, 2, 1, " ", 0u, 0xff223344u);
        testing::paintItem(rect, buffer, 0, 0);
        QCOMPARE(buffer.cellAt(0, 0).bgColor, 0xff223344u);

        // ANSI palette tag survives completion (not flattened to RGB #800000).
        QVERIFY(rect->setProperty(
            "requested", QVariant::fromValue(Color::fromString(QStringLiteral("ansi:red")))));
        QVERIFY(animation->running());
        animation->tick(0);
        animation->tick(100);
        QCOMPARE(rect->color(), Color::fromString(QStringLiteral("ansi:red")));
        buffer.clear();
        testing::paintItem(rect, buffer, 0, 0);
        QCOMPARE(buffer.cellAt(0, 0).bgColor,
                 Color::fromString(QStringLiteral("ansi:red")).argb32());
    }

    void replacingAndDestroyingAnimation() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            pragma ComponentBehavior: Bound
            import QtQml
            import QmlTui
            Item {
                id: root
                property int requested: 0
                width: 30; height: 1
                Text {
                    id: marker
                    objectName: "marker"
                    text: "X"
                    x: root.requested
                    Behavior on x {
                        id: bhv
                        objectName: "bhv"
                        NumberAnimation { objectName: "anim1"; duration: 100 }
                    }
                }
            }
        )",
                          QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        auto* root = qobject_cast<Item*>(object.get());
        QVERIFY(root);
        auto* behavior = root->findChild<QObject*>(QStringLiteral("bhv"));
        auto* anim1 = root->findChild<PropertyAnimation*>(QStringLiteral("anim1"));
        QVERIFY(behavior && anim1);

        // Start running anim1, then replace it mid-flight with anim2.
        QVERIFY(root->setProperty("requested", 20));
        QVERIFY(anim1->running());
        anim1->tick(0);
        anim1->tick(50);

        auto anim2 = std::make_unique<NumberAnimation>();
        anim2->setDuration(100);
        QVERIFY(behavior->setProperty("animation", QVariant::fromValue(anim2.get())));
        QVERIFY(!anim1->running());
        QCOMPARE(behavior->property("animation").value<PropertyAnimation*>(), anim2.get());

        // Destroying the active animation clears Behavior::animation() without crash.
        QVERIFY(root->setProperty("requested", 0));
        QVERIFY(anim2->running());
        anim2.reset();
        QCOMPARE(behavior->property("animation").value<PropertyAnimation*>(), nullptr);

        // Without an animation, writes apply directly and render cleanly.
        QVERIFY(root->setProperty("requested", 12));
        TextGridBuffer buffer;
        QVERIFY(buffer.resize(30, 1));
        testing::paintItem(root, buffer, 0, 0);
        QCOMPARE(buffer.cellAt(12, 0).character(), QByteArrayView("X"));
    }
};

QTEST_GUILESS_MAIN(TestBehavior)
#include "test_behavior.moc"
