#include <QTest>
#include <QObject>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QAbstractListModel>
#include <QmlTui/Core/Items/ListView.h>
#include <QmlTui/Core/Items/GridView.h>
#include <QmlTui/Core/Items/TableView.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Engine/KeyEvent.h>
#include <QmlTui/Core/Engine/MouseEvent.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include "../TestHelpers.h"
#include "../TestPaint.h"
#include <memory>

using namespace qmltui;
using qmltui::testing::cellSlice;
using qmltui::testing::createFromQml;
using qmltui::testing::paintItem;

class TestCountModel final : public QAbstractListModel {
public:
    explicit TestCountModel(int count, QObject* parent = nullptr)
        : QAbstractListModel(parent), m_count(count) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : m_count;
    }

    QVariant data(const QModelIndex& index, int role) const override {
        return index.isValid() && role == Qt::DisplayRole
                   ? QVariant(QString("Item %1").arg(index.row()))
                   : QVariant();
    }

    QHash<int, QByteArray> roleNames() const override { return {{Qt::DisplayRole, "display"}}; }

private:
    int m_count;
};

class TestViewsVirtualization : public QObject {
    Q_OBJECT

private slots:
    void testListViewPooling();
    void testTableView2DVirtualization();
    void testTableViewListModelRoleColumns();
    void testTableViewDelegateChooser();
    void testGridViewVirtualization();
    void testListViewHorizontalVirtualizationAndInput();
    void testListViewMouseClickEdgeItemReentrancy();
    void testGridViewEmptyListModelAppendBindsRoles();
    void testIntegerModelDataOnRecycle();
    void testListViewAndGridViewPadding();
};

void TestViewsVirtualization::testListViewPooling() {
    QQmlEngine engine;
    TestCountModel model(1000);
    engine.rootContext()->setContextProperty("testModel", &model);

    QString err;
    auto listView = createFromQml<ListView>(engine, R"(
        import QmlTui

        ListView {
            id: root
            property int pooledCount: 0
            property int reusedCount: 0
            width: 80
            height: 10
            model: testModel
            reuseItems: true
            delegate: Text {
                required property string display
                text: display
                ListView.onPooled: ++root.pooledCount
                ListView.onReused: ++root.reusedCount
            }
        }
    )",
                                            &err);
    QVERIFY2(listView, qPrintable(err));

    TextGridBuffer buffer;
    buffer.resize(80, 10);
    paintItem(listView.get(), buffer, 0, 0);

    // Initial visible items (10 height / stride 1 + overscan 2 + 2 = max 14 items)
    const int initialChildren = listView->findChildren<Item*>().size();
    QVERIFY(initialChildren > 0 && initialChildren <= 14);

    // Scroll through 500 rows
    for (int y = 0; y < 500; y += 5) {
        listView->setContentY(y);
        paintItem(listView.get(), buffer, 0, 0);
    }

    // Children count should stay bounded (pooled & reused), and attached signals must fire
    const int scrolledChildren = listView->findChildren<Item*>().size();
    QVERIFY(scrolledChildren <= 14);
    QVERIFY(listView->property("pooledCount").toInt() > 0);
    QVERIFY(listView->property("reusedCount").toInt() > 0);
}

void TestViewsVirtualization::testTableView2DVirtualization() {
    QQmlEngine engine;
    TestCountModel model(5000);
    engine.rootContext()->setContextProperty("testModel", &model);

    QString err;
    auto tableView = createFromQml<TableView>(engine, R"(
        import QmlTui

        TableView {
            width: 80
            height: 10
            model: testModel
            delegate: Text {
                required property string display
                text: display
            }
        }
    )",
                                              &err);
    QVERIFY2(tableView, qPrintable(err));

    TextGridBuffer buffer;
    buffer.resize(80, 10);
    paintItem(tableView.get(), buffer, 0, 0);

    // For 5,000 rows, only visible rows + 2 overscan above/below (max 14 rows) are
    // instantiated, each with a clip container and delegate Item (max 28 Items).
    const int childCount = tableView->findChildren<Item*>().size();
    QVERIFY2(childCount > 0 && childCount <= 28, qPrintable(QString::number(childCount)));

    QVERIFY2(cellSlice(buffer, 0).contains(QStringLiteral("Item 0")),
             qPrintable(cellSlice(buffer, 0)));

    tableView->setSelectedRow(2500);
    buffer.clear();
    paintItem(tableView.get(), buffer, 0, 0);
    QVERIFY2(tableView->findChildren<Item*>().size() <= 28,
             qPrintable(QString::number(tableView->findChildren<Item*>().size())));
    bool foundScrolledRow = false;
    for (int y = 0; y < buffer.height(); ++y) {
        if (cellSlice(buffer, y).contains(QStringLiteral("Item 2500"))) {
            foundScrolledRow = true;
            break;
        }
    }
    QVERIFY(foundScrolledRow);
}

void TestViewsVirtualization::testTableViewListModelRoleColumns() {
    QQmlEngine engine;
    QString err;
    auto tableView = createFromQml<TableView>(engine, R"(
        import QtQml
        import QtQml.Models
        import QmlTui

        TableView {
            width: 40
            height: 6
            columns: [
                { title: "Service", role: "service", width: 14 },
                { title: "Status", key: "status", width: 10 },
                { title: "CPU", role: "cpu", width: 6 }
            ]
            model: ListModel {
                ListElement { service: "api-gateway"; status: "Running"; cpu: "12%" }
                ListElement { service: "auth-worker"; status: "Idle"; cpu: "0%" }
            }
        }
    )",
                                              &err);
    QVERIFY2(tableView, qPrintable(err));

    TextGridBuffer buffer;
    buffer.resize(40, 6);
    paintItem(tableView.get(), buffer, 0, 0);

    QVERIFY2(cellSlice(buffer, 2).contains(QStringLiteral("api-gateway")),
             qPrintable(cellSlice(buffer, 2)));
    QVERIFY2(cellSlice(buffer, 2).contains(QStringLiteral("Running")),
             qPrintable(cellSlice(buffer, 2)));
    QVERIFY2(cellSlice(buffer, 2).contains(QStringLiteral("12%")),
             qPrintable(cellSlice(buffer, 2)));
    QVERIFY2(cellSlice(buffer, 3).contains(QStringLiteral("auth-worker")),
             qPrintable(cellSlice(buffer, 3)));
    QVERIFY2(cellSlice(buffer, 3).contains(QStringLiteral("Idle")),
             qPrintable(cellSlice(buffer, 3)));
    QVERIFY2(cellSlice(buffer, 3).contains(QStringLiteral("0%")), qPrintable(cellSlice(buffer, 3)));
}

void TestViewsVirtualization::testTableViewDelegateChooser() {
    QQmlEngine engine;
    TestCountModel model(100);
    engine.rootContext()->setContextProperty("testModel", &model);

    QString err;
    auto tableView = createFromQml<TableView>(engine, R"(
        import QmlTui
        import QtQml.Models
        import Qt.labs.qmlmodels

        TableView {
            width: 80
            height: 10
            model: testModel
            columns: [
                { title: "Col0", width: 20 },
                { title: "Col1", width: 20 }
            ]
            delegate: DelegateChooser {
                DelegateChoice {
                    column: 0
                    delegate: Text {
                        required property string display
                        text: "Col0:" + display
                    }
                }
                DelegateChoice {
                    column: 1
                    delegate: Text {
                        required property string display
                        text: "Col1:" + display
                    }
                }
            }
        }
    )",
                                              &err);
    QVERIFY2(tableView, qPrintable(err));

    TextGridBuffer buffer;
    buffer.resize(80, 10);
    paintItem(tableView.get(), buffer, 0, 0);

    QVERIFY(tableView->childItems().size() > 0);

    // Check that column 0 and column 1 rendered using their respective DelegateChoice delegates
    // Header is row 0, divider is row 1, first data row is row 2
    const QString rowText = cellSlice(buffer, 2, 0, 40);
    QVERIFY(rowText.contains("Col0:Item 0"));
    QVERIFY(rowText.contains("Col1:Item 0"));
}

void TestViewsVirtualization::testGridViewVirtualization() {
    QQmlEngine engine;
    TestCountModel model(100000);
    engine.rootContext()->setContextProperty("testModel", &model);

    QString err;
    auto gridView = createFromQml<GridView>(engine, R"(
        import QmlTui

        GridView {
            width: 80
            height: 10
            cellWidth: 20
            cellHeight: 2
            model: testModel
            delegate: Text {
                required property string display
                text: display
            }
        }
    )",
                                            &err);
    QVERIFY2(gridView, qPrintable(err));

    TextGridBuffer buffer;
    buffer.resize(80, 10);
    paintItem(gridView.get(), buffer, 0, 0);

    // 4 columns x 5 visible rows, plus one overscan row above and below:
    // at most 7 rows x 4 columns = 28 delegates for 100,000 model rows.
    const int initialChildren = gridView->findChildren<Item*>().size();
    QVERIFY2(initialChildren > 0 && initialChildren <= 28,
             qPrintable(QString::number(initialChildren)));
    QCOMPARE(gridView->contentHeight(), 100000 / 4 * 2);

    QCOMPARE(cellSlice(buffer, 0, 0, 20).trimmed(), QStringLiteral("Item 0"));
    QCOMPARE(cellSlice(buffer, 0, 20, 20).trimmed(), QStringLiteral("Item 1"));
    QCOMPARE(cellSlice(buffer, 2, 0, 20).trimmed(), QStringLiteral("Item 4"));

    // Scrolling far down materialises that window and releases the old one.
    gridView->setContentY(1000);
    buffer.clear();
    paintItem(gridView.get(), buffer, 0, 0);
    const int scrolledChildren = gridView->findChildren<Item*>().size();
    QVERIFY2(scrolledChildren <= 28, qPrintable(QString::number(scrolledChildren)));
    QCOMPARE(cellSlice(buffer, 0, 0, 20).trimmed(), QStringLiteral("Item 2000"));
    QCOMPARE(cellSlice(buffer, 0, 60, 20).trimmed(), QStringLiteral("Item 2003"));

    // A narrower view has fewer columns per row.
    gridView->setContentY(0);
    gridView->setWidth(40);
    buffer.clear();
    paintItem(gridView.get(), buffer, 0, 0);
    QCOMPARE(cellSlice(buffer, 2, 0, 20).trimmed(), QStringLiteral("Item 2"));
    QCOMPARE(gridView->contentHeight(), 100000 / 2 * 2);
}

void TestViewsVirtualization::testListViewHorizontalVirtualizationAndInput() {
    QQmlEngine engine;
    TestCountModel model(10000);
    engine.rootContext()->setContextProperty("testModel", &model);

    QString err;
    auto terminal = createFromQml<Terminal>(engine, R"(
        import QmlTui

        Terminal {
            ListView {
                id: hList
                objectName: "hList"
                property int lastActivated: -1
                width: 40
                height: 1
                orientation: Qt.Horizontal
                focus: true
                model: testModel
                onItemActivated: index => { hList.lastActivated = index; }
                delegate: Text {
                    required property string display
                    width: 10
                    height: 1
                    text: display
                }
            }
        }
    )",
                                            &err);
    QVERIFY2(terminal, qPrintable(err));
    auto* listView = terminal->findChild<ListView*>("hList");
    QVERIFY(listView != nullptr);

    TextGridBuffer buffer;
    buffer.resize(40, 2);
    paintItem(terminal.get(), buffer, 0, 0);

    // 4 visible items + overscan: bounded pool for 10,000 horizontal items.
    const int instantiated = listView->childItems().size();
    QVERIFY2(instantiated > 0 && instantiated <= 8, qPrintable(QString::number(instantiated)));
    QCOMPARE(listView->contentWidth(), 10000 * 10);

    QCOMPARE(cellSlice(buffer, 0, 0, 10).trimmed(), QStringLiteral("Item 0"));
    QCOMPARE(cellSlice(buffer, 0, 20, 10).trimmed(), QStringLiteral("Item 2"));

    // Horizontal scrolling materializes the target window.
    listView->setContentX(500);
    buffer.clear();
    paintItem(terminal.get(), buffer, 0, 0);
    QCOMPARE(cellSlice(buffer, 0, 0, 10).trimmed(), QStringLiteral("Item 50"));

    // Keyboard navigation (Home -> Right -> End) updates currentIndex and contentX.
    auto* termEngine = terminal->engine();
    termEngine->setTestViewportSize(QSize(40, 2));
    termEngine->handleKeyInput(Qt::Key_Home, QString(), Qt::NoModifier);
    QCOMPARE(listView->currentIndex(), 0);
    QCOMPARE(listView->contentX(), 0);

    termEngine->handleKeyInput(Qt::Key_Right, QString(), Qt::NoModifier);
    QCOMPARE(listView->currentIndex(), 1);

    // Clicking horizontal cell x=25 selects item 2 and fires activated(2).
    termEngine->handleMouseInput(0, 25, 0, false);
    termEngine->handleMouseInput(0, 25, 0, true);
    QCOMPARE(listView->currentIndex(), 2);
    QCOMPARE(listView->property("lastActivated").toInt(), 2);

    termEngine->handleKeyInput(Qt::Key_End, QString(), Qt::NoModifier);
    QCOMPARE(listView->currentIndex(), 9999);
    QVERIFY(listView->contentX() >= 9999 * 10 - 40);
}

void TestViewsVirtualization::testListViewMouseClickEdgeItemReentrancy() {
    QQmlEngine engine;
    TestCountModel model(500);
    engine.rootContext()->setContextProperty("testModel", &model);

    QString err;
    auto terminal = createFromQml<Terminal>(engine, R"(
        import QmlTui

        Terminal {
            ListView {
                id: list
                objectName: "reentrantList"
                property int activatedRow: -1
                width: 20
                height: 5
                model: testModel
                onCurrentIndexChanged: {
                    if (currentIndex === 3) {
                        contentY = 200;
                    }
                }
                onItemActivated: index => { list.activatedRow = index; }
                delegate: Text {
                    required property string display
                    width: 20
                    height: 1
                    text: display
                }
            }
        }
    )",
                                            &err);
    QVERIFY2(terminal, qPrintable(err));
    auto* listView = terminal->findChild<ListView*>("reentrantList");
    QVERIFY(listView != nullptr);

    auto* termEngine = terminal->engine();
    termEngine->setTestViewportSize(QSize(20, 5));
    TextGridBuffer buffer;
    buffer.resize(20, 5);
    paintItem(terminal.get(), buffer, 0, 0);

    // Clicking row 3 triggers onCurrentIndexChanged -> contentY = 200, pooling row 3's item
    // synchronously before activated(3) is emitted.
    termEngine->handleMouseInput(0, 5, 3, false);
    termEngine->handleMouseInput(0, 5, 3, true);
    QCOMPARE(listView->currentIndex(), 3);
    QCOMPARE(listView->property("activatedRow").toInt(), 3);
}

void TestViewsVirtualization::testGridViewEmptyListModelAppendBindsRoles() {
    QQmlEngine engine;
    QString err;
    auto gridView = createFromQml<GridView>(engine, R"(
        import QtQml.Models
        import QmlTui

        GridView {
            id: grid
            width: 30
            height: 4
            cellWidth: 15
            cellHeight: 1
            model: ListModel { id: lm }
            function addFirst() {
                lm.append({ label: "FirstCell" });
            }
            delegate: Text {
                required property string label
                text: label
            }
        }
    )",
                                            &err);
    QVERIFY2(gridView, qPrintable(err));

    TextGridBuffer buffer;
    buffer.resize(30, 4);
    paintItem(gridView.get(), buffer, 0, 0);

    QVERIFY(QMetaObject::invokeMethod(gridView.get(), "addFirst"));
    buffer.clear();
    paintItem(gridView.get(), buffer, 0, 0);

    QCOMPARE(cellSlice(buffer, 0, 0, 15).trimmed(), QStringLiteral("FirstCell"));
}

void TestViewsVirtualization::testIntegerModelDataOnRecycle() {
    // 1. Bound GridView with integer count model updates required modelData on recycle.
    {
        QQmlEngine engine;
        QString err;
        auto grid = createFromQml<GridView>(engine, R"(
            pragma ComponentBehavior: Bound
            import QmlTui

            GridView {
                width: 20
                height: 3
                cellWidth: 10
                cellHeight: 1
                model: 40
                reuseItems: true
                delegate: Text {
                    required property int modelData
                    width: 10
                    height: 1
                    text: "BG" + modelData
                }
            }
        )",
                                            &err);
        QVERIFY2(grid, qPrintable(err));

        TextGridBuffer buf;
        buf.resize(20, 3);
        paintItem(grid.get(), buf, 0, 0);
        QCOMPARE(cellSlice(buf, 0, 0, 10).trimmed(), QStringLiteral("BG0"));
        QCOMPARE(cellSlice(buf, 0, 10, 10).trimmed(), QStringLiteral("BG1"));

        grid->setContentY(10);
        buf.clear();
        paintItem(grid.get(), buf, 0, 0);
        QCOMPARE(cellSlice(buf, 0, 0, 10).trimmed(), QStringLiteral("BG20"));
        QCOMPARE(cellSlice(buf, 0, 10, 10).trimmed(), QStringLiteral("BG21"));
    }

    // 2. Unbound GridView with integer count model updates modelData on recycle.
    {
        QQmlEngine engine;
        QString err;
        auto grid = createFromQml<GridView>(engine, R"(
            import QmlTui

            GridView {
                width: 20
                height: 3
                cellWidth: 10
                cellHeight: 1
                model: 40
                reuseItems: true
                delegate: Text {
                    width: 10
                    height: 1
                    text: "UG" + modelData
                }
            }
        )",
                                            &err);
        QVERIFY2(grid, qPrintable(err));

        TextGridBuffer buf;
        buf.resize(20, 3);
        paintItem(grid.get(), buf, 0, 0);
        QCOMPARE(cellSlice(buf, 0, 0, 10).trimmed(), QStringLiteral("UG0"));

        grid->setContentY(10);
        buf.clear();
        paintItem(grid.get(), buf, 0, 0);
        QCOMPARE(cellSlice(buf, 0, 0, 10).trimmed(), QStringLiteral("UG20"));
        QCOMPARE(cellSlice(buf, 0, 10, 10).trimmed(), QStringLiteral("UG21"));
    }

    // 3. Unbound ListView with integer count model updates modelData on recycle.
    {
        QQmlEngine engine;
        QString err;
        auto list = createFromQml<ListView>(engine, R"(
            import QmlTui

            ListView {
                width: 20
                height: 3
                model: 40
                reuseItems: true
                delegate: Text {
                    width: 20
                    height: 1
                    text: "UL" + modelData
                }
            }
        )",
                                            &err);
        QVERIFY2(list, qPrintable(err));

        TextGridBuffer buf;
        buf.resize(20, 3);
        paintItem(list.get(), buf, 0, 0);
        QCOMPARE(cellSlice(buf, 0, 0, 20).trimmed(), QStringLiteral("UL0"));

        list->setContentY(15);
        buf.clear();
        paintItem(list.get(), buf, 0, 0);
        QCOMPARE(cellSlice(buf, 0, 0, 20).trimmed(), QStringLiteral("UL15"));
        QCOMPARE(cellSlice(buf, 1, 0, 20).trimmed(), QStringLiteral("UL16"));
    }
}

void TestViewsVirtualization::testListViewAndGridViewPadding() {
    // 1. Padded ListView paints row 0 inside (leftPadding, topPadding) and aligns click
    // hit-testing.
    {
        QQmlEngine engine;
        QString err;
        auto terminal = createFromQml<Terminal>(engine, R"(
            pragma ComponentBehavior: Bound
            import QmlTui

            Terminal {
                ListView {
                    id: list
                    objectName: "paddedList"
                    property int activatedRow: -1
                    width: 20
                    height: 6
                    padding: 1
                    scrollBarVisible: false
                    model: 10
                    onItemActivated: index => { activatedRow = index; }
                    delegate: Text {
                        required property int modelData
                        width: 18
                        height: 1
                        text: "Row" + modelData
                    }
                }
            }
        )",
                                                &err);
        QVERIFY2(terminal, qPrintable(err));
        auto* list = terminal->findChild<ListView*>(QStringLiteral("paddedList"));
        QVERIFY(list != nullptr);

        terminal->engine()->setTestViewportSize(QSize(20, 6));
        TextGridBuffer buf;
        buf.resize(20, 6);
        paintItem(terminal.get(), buf, 0, 0);

        // Top and bottom padding rows and left padding column remain blank.
        QCOMPARE(cellSlice(buf, 0).trimmed(), QString());
        QCOMPARE(cellSlice(buf, 5).trimmed(), QString());
        QCOMPARE(QString::fromUtf8(buf.cellAt(0, 1).character()), QStringLiteral(" "));
        // Content starts at (1, 1) with Row0 through Row3.
        QCOMPARE(cellSlice(buf, 1, 1, 4), QStringLiteral("Row0"));
        QCOMPARE(cellSlice(buf, 4, 1, 4), QStringLiteral("Row3"));

        // Clicking top padding margin (1, 0) must not activate row 0.
        terminal->engine()->handleMouseInput(0, 1, 0, false);
        terminal->engine()->handleMouseInput(0, 1, 0, true);
        QCOMPARE(list->property("activatedRow").toInt(), -1);

        // Clicking (1, 1) hits Row0.
        terminal->engine()->handleMouseInput(0, 1, 1, false);
        terminal->engine()->handleMouseInput(0, 1, 1, true);
        QCOMPARE(list->currentIndex(), 0);
        QCOMPARE(list->property("activatedRow").toInt(), 0);

        // Scroll down 1 row: (1, 1) now displays and activates Row1.
        list->setContentY(1);
        buf.clear();
        paintItem(terminal.get(), buf, 0, 0);
        QCOMPARE(cellSlice(buf, 0).trimmed(), QString());
        QCOMPARE(cellSlice(buf, 1, 1, 4), QStringLiteral("Row1"));

        terminal->engine()->handleMouseInput(0, 1, 1, false);
        terminal->engine()->handleMouseInput(0, 1, 1, true);
        QCOMPARE(list->currentIndex(), 1);
        QCOMPARE(list->property("activatedRow").toInt(), 1);
    }

    // 2. Padded GridView paints cell 0 at (leftPadding, topPadding) without clipping row 0/col 0.
    {
        QQmlEngine engine;
        QString err;
        auto grid = createFromQml<GridView>(engine, R"(
            pragma ComponentBehavior: Bound
            import QmlTui

            GridView {
                width: 22
                height: 5
                padding: 1
                scrollBarVisible: false
                cellWidth: 10
                cellHeight: 1
                model: 12
                delegate: Text {
                    required property int modelData
                    width: 10
                    height: 1
                    text: "C" + modelData
                }
            }
        )",
                                            &err);
        QVERIFY2(grid, qPrintable(err));

        TextGridBuffer buf;
        buf.resize(22, 5);
        paintItem(grid.get(), buf, 0, 0);

        QCOMPARE(cellSlice(buf, 0).trimmed(), QString());
        QCOMPARE(cellSlice(buf, 4).trimmed(), QString());
        QCOMPARE(QString::fromUtf8(buf.cellAt(0, 1).character()), QStringLiteral(" "));
        QCOMPARE(cellSlice(buf, 1, 1, 10).trimmed(), QStringLiteral("C0"));
        QCOMPARE(cellSlice(buf, 1, 11, 10).trimmed(), QStringLiteral("C1"));
        QCOMPARE(cellSlice(buf, 2, 1, 10).trimmed(), QStringLiteral("C2"));
        QCOMPARE(cellSlice(buf, 3, 11, 10).trimmed(), QStringLiteral("C5"));
    }
}

QTEST_MAIN(TestViewsVirtualization)
#include "test_views_virtualization.moc"
