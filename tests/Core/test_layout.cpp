#include <QTest>
#include <QObject>
#include <QSignalSpy>
#include <QmlTui/Core/Items/Row.h>
#include <QmlTui/Core/Items/Column.h>
#include <QmlTui/Core/Items/LinearLayout.h>
#include <QmlTui/Core/Items/GridLayout.h>
#include <QmlTui/Core/Items/StackLayout.h>
#include <QmlTui/Core/Items/Layout.h>
#include <QQmlEngine>
#include <QmlTui/Core/Items/ScrollView.h>
#include <QmlTui/Core/Items/Text.h>
#include <QmlTui/Core/Items/Rectangle.h>
#include <QmlTui/Core/Items/MouseArea.h>
#include <QmlTui/Core/Items/AnchorLine.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include <QmlTui/Core/Engine/State.h>
#include <QmlTui/Core/Engine/Transition.h>
#include "../TestPaint.h"

using namespace qmltui;
using qmltui::testing::paintItem;

class TestLayout : public QObject {
    Q_OBJECT

private slots:
    void testRowLayout();
    void testRowKeepsChildY();
    void testRowPaintsChildAtItsY();
    void testColumnLayout();
    void testColumnKeepsChildX();
    void testColumnPaintsChildAtItsX();
    void testGridLayout();
    void testStackLayout();
    void testDirtyFlagsBubbling();
    void testAnchorInvalidationWithoutRender();
    void testContainerRelayoutOnMutation();
    void testScrollViewDirtyEmissionNotSink();
    void testAnchorImplicitTargetResizing();
    void testFrameworkOwnedPaintTraversal();
    void testRenderPreservesNewInvalidations();
    void testSizeChangeSchedulesLayout();
    void testImplicitSizeSignalsOnlyOnChange();
    void testGuardedDataStateAndTransitionLists();
    void testItemPaddingAndParentAnchors();
    void testRowLayoutCrossAxisSizingAndAlignment();
    void testColumnLayoutCrossAxisSizingAndAlignment();
};

void TestLayout::testRowLayout() {
    Row row;
    row.setSpacing(2);
    row.setPadding(1);

    Item* child1 = new Item();
    child1->setParentItem(&row);
    child1->setWidth(4);
    child1->setHeight(2);

    Item* child2 = new Item();
    child2->setParentItem(&row);
    child2->setWidth(5);
    child2->setHeight(2);

    TextGridBuffer buffer;
    paintItem(row, buffer, 0, 0);

    QCOMPARE(child1->x(), 1);         // left padding
    QCOMPARE(child1->y(), 1);         // top padding
    QCOMPARE(child2->x(), 1 + 4 + 2); // left pad + child1 width + spacing
    QCOMPARE(child2->y(), 1);

    QCOMPARE(row.implicitWidth(), 1 + 1 + 4 + 5 + 2); // left + right + w1 + w2 + spacing
    QCOMPARE(row.implicitHeight(), 1 + 1 + 2);        // top + bottom + max_height
}

void TestLayout::testRowKeepsChildY() {
    // Like Qt Quick's Row, only x belongs to the layout: a child's own y is
    // kept as an offset from the top padding.
    Row row;
    row.setPadding(2);

    Item* plain = new Item(&row);
    plain->setWidth(1);
    plain->setHeight(4);
    Item* shifted = new Item(&row);
    shifted->setWidth(1);
    shifted->setHeight(4);
    shifted->setY(3);

    TextGridBuffer buffer;
    paintItem(row, buffer, 0, 0);
    QCOMPARE(plain->y(), 2);
    QCOMPARE(shifted->y(), 2 + 3);

    // Re-running the layout must not add the padding again.
    plain->setWidth(2);
    paintItem(row, buffer, 0, 0);
    QCOMPARE(shifted->y(), 2 + 3);

    // A later y assignment (a re-evaluated binding) is still offset.
    shifted->setY(6);
    paintItem(row, buffer, 0, 0);
    QCOMPARE(shifted->y(), 2 + 6);

    // Hiding and showing keeps the same offset.
    shifted->setVisible(false);
    paintItem(row, buffer, 0, 0);
    shifted->setVisible(true);
    paintItem(row, buffer, 0, 0);
    QCOMPARE(shifted->y(), 2 + 6);
}

void TestLayout::testRowPaintsChildAtItsY() {
    TextGridBuffer buffer;
    buffer.resize(20, 8);

    Row row;
    Item* tall = new Item(&row);
    tall->setWidth(2);
    tall->setHeight(5);
    Text* centred = new Text(&row);
    centred->setText("XY");
    centred->setY((tall->height() - centred->height()) / 2);

    paintItem(row, buffer, 0, 0);
    QCOMPARE(buffer.cellAt(2, 2).character().toByteArray(), QByteArray("X"));
    QCOMPARE(buffer.cellAt(3, 2).character().toByteArray(), QByteArray("Y"));
    QVERIFY(buffer.cellAt(2, 0).character().toByteArray() != QByteArray("X"));
}

void TestLayout::testColumnLayout() {
    Column col;
    col.setSpacing(1);
    col.setPadding(2);

    Item* child1 = new Item();
    child1->setParentItem(&col);
    child1->setWidth(4);
    child1->setHeight(3);

    Item* child2 = new Item();
    child2->setParentItem(&col);
    child2->setWidth(5);
    child2->setHeight(4);

    TextGridBuffer buffer;
    paintItem(col, buffer, 0, 0);

    QCOMPARE(child1->x(), 2); // left padding
    QCOMPARE(child1->y(), 2); // top padding
    QCOMPARE(child2->x(), 2);
    QCOMPARE(child2->y(), 2 + 3 + 1); // top pad + child1 height + spacing

    QCOMPARE(col.implicitHeight(), 2 + 2 + 3 + 4 + 1); // top + bottom + h1 + h2 + spacing
    QCOMPARE(col.implicitWidth(), 2 + 2 + 5);          // left + right + max_width
}

void TestLayout::testColumnKeepsChildX() {
    // Like Qt Quick's Column, only y belongs to the layout: a child's own x
    // is kept as an offset from the left padding.
    Column col;
    col.setPadding(2);

    Item* plain = new Item(&col);
    plain->setWidth(4);
    plain->setHeight(1);
    Item* shifted = new Item(&col);
    shifted->setWidth(4);
    shifted->setHeight(1);
    shifted->setX(3);

    TextGridBuffer buffer;
    paintItem(col, buffer, 0, 0);
    QCOMPARE(plain->x(), 2);
    QCOMPARE(shifted->x(), 2 + 3);

    // Re-running the layout must not add the padding again.
    plain->setHeight(2);
    paintItem(col, buffer, 0, 0);
    QCOMPARE(shifted->x(), 2 + 3);

    // A later x assignment (a re-evaluated binding) is still offset.
    shifted->setX(6);
    paintItem(col, buffer, 0, 0);
    QCOMPARE(shifted->x(), 2 + 6);

    // Hiding and showing keeps the same offset.
    shifted->setVisible(false);
    paintItem(col, buffer, 0, 0);
    shifted->setVisible(true);
    paintItem(col, buffer, 0, 0);
    QCOMPARE(shifted->x(), 2 + 6);
}

void TestLayout::testColumnPaintsChildAtItsX() {
    TextGridBuffer buffer;
    buffer.resize(20, 4);

    Column col;
    Text* wide = new Text(&col);
    wide->setText("abcdefgh");
    Text* centred = new Text(&col);
    centred->setText("XY");
    centred->setX((col.implicitWidth() - centred->width()) / 2);

    paintItem(col, buffer, 0, 0);
    QCOMPARE(buffer.cellAt(3, 1).character().toByteArray(), QByteArray("X"));
    QCOMPARE(buffer.cellAt(4, 1).character().toByteArray(), QByteArray("Y"));
    QVERIFY(buffer.cellAt(0, 1).character().toByteArray() != QByteArray("X"));
}

void TestLayout::testGridLayout() {
    GridLayout grid;
    grid.setColumns(2);
    grid.setColumnSpacing(2);
    grid.setRowSpacing(1);

    Item* label1 = new Item(&grid);
    label1->setImplicitWidth(10);
    label1->setImplicitHeight(1);

    Item* field1 = new Item(&grid);
    field1->setImplicitWidth(20);
    field1->setImplicitHeight(3);

    Item* label2 = new Item(&grid);
    label2->setImplicitWidth(10);
    label2->setImplicitHeight(1);

    Item* field2 = new Item(&grid);
    field2->setImplicitWidth(20);
    field2->setImplicitHeight(3);

    TextGridBuffer buffer;
    paintItem(grid, buffer, 0, 0);

    QCOMPARE(label1->x(), 0);
    QCOMPARE(field1->x(), 12);
    QCOMPARE(label2->x(), 0);
    QCOMPARE(field2->x(), 12);

    QCOMPARE(label1->y(), 0);
    QCOMPARE(field1->y(), 0);
    QCOMPARE(label2->y(), 4);
    QCOMPARE(field2->y(), 4);

    // Column/row spans contribute their spanned width/height to GridLayout implicit size.
    GridLayout spanned;
    spanned.setColumns(2);
    spanned.setColumnSpacing(2);
    spanned.setRowSpacing(1);

    Item* wideHeader = new Item(&spanned);
    wideHeader->setImplicitWidth(30);
    wideHeader->setImplicitHeight(2);
    auto* wideInfo =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(wideHeader, true));
    QVERIFY(wideInfo);
    wideInfo->columnSpan = 2;

    Item* tallSide = new Item(&spanned);
    tallSide->setImplicitWidth(5);
    tallSide->setImplicitHeight(9);
    auto* tallInfo =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(tallSide, true));
    QVERIFY(tallInfo);
    tallInfo->rowSpan = 2;

    Item* rightTop = new Item(&spanned);
    rightTop->setImplicitWidth(5);
    rightTop->setImplicitHeight(2);
    Item* rightBottom = new Item(&spanned);
    rightBottom->setImplicitWidth(5);
    rightBottom->setImplicitHeight(2);

    paintItem(spanned, buffer, 0, 0);
    QVERIFY2(spanned.implicitWidth() >= 30, qPrintable(QString::number(spanned.implicitWidth())));
    QVERIFY2(spanned.implicitHeight() >= 2 + 1 + 9,
             qPrintable(QString::number(spanned.implicitHeight())));
}

void TestLayout::testDirtyFlagsBubbling() {
    Item root;
    Column col;
    col.setParentItem(&root);

    Item child;
    child.setParentItem(&col);

    root.clearDirty();
    col.clearDirty();
    child.clearDirty();

    QCOMPARE(root.dirtyFlags().testFlag(Item::DirtyFlag::DescendantDirty), false);
    QCOMPARE(col.dirtyFlags().testFlag(Item::DirtyFlag::DescendantDirty), false);
    QCOMPARE(child.dirtyFlags().testFlag(Item::DirtyFlag::SelfDirty), false);

    // Mutate child
    child.setWidth(30);

    QCOMPARE(child.dirtyFlags().testFlag(Item::DirtyFlag::SelfDirty), true);
    QCOMPARE(col.dirtyFlags().testFlag(Item::DirtyFlag::DescendantDirty), true);
    QCOMPARE(root.dirtyFlags().testFlag(Item::DirtyFlag::DescendantDirty), true);

    // After rendering root, flags should be cleared
    TextGridBuffer buffer;
    paintItem(root, buffer, 0, 0);

    QCOMPARE(root.dirtyFlags(), Item::DirtyFlags(Item::DirtyFlag::None));
}

void TestLayout::testAnchorInvalidationWithoutRender() {
    Item parent;
    parent.setWidth(100);
    parent.setHeight(50);

    Item child;
    child.setParentItem(&parent);
    child.anchors()->setFill(&parent);

    // Anchors resolve immediately on target geometry changes
    QCOMPARE(child.width(), 100);
    QCOMPARE(child.height(), 50);

    parent.setWidth(120);
    QCOMPARE(child.width(), 120);

    parent.setHeight(80);
    QCOMPARE(child.height(), 80);
}

void TestLayout::testContainerRelayoutOnMutation() {
    TextGridBuffer buffer;
    buffer.resize(40, 20);

    Column col;
    col.setWidth(20);
    col.setHeight(20);

    Item* a = new Item(&col);
    a->setWidth(5);
    a->setHeight(2);
    Item* b = new Item(&col);
    b->setWidth(5);
    b->setHeight(2);

    paintItem(col, buffer, 0, 0);
    QCOMPARE(a->y(), 0);
    QCOMPARE(b->y(), 2);

    // 1. Grow child a: b should re-layout and move down to y=4
    a->setHeight(4);
    paintItem(col, buffer, 0, 0);
    QCOMPARE(a->y(), 0);
    QCOMPARE(b->y(), 4);

    // 2. Add child c: c should be laid out at y=6
    Item* c = new Item(&col);
    c->setWidth(5);
    c->setHeight(2);
    paintItem(col, buffer, 0, 0);
    QCOMPARE(c->y(), 6);

    // 3. Hide child a: b should move up to y=0, c to y=2
    a->setVisible(false);
    paintItem(col, buffer, 0, 0);
    QCOMPARE(b->y(), 0);
    QCOMPARE(c->y(), 2);
}

void TestLayout::testScrollViewDirtyEmissionNotSink() {
    TextGridBuffer buffer;
    buffer.resize(60, 20);

    Item root;
    root.setWidth(60);
    root.setHeight(20);

    ScrollView* view = new ScrollView(&root);
    view->setWidth(20);
    view->setHeight(5);
    view->setContentHeight(40);

    Text* row = new Text(view);
    row->setText("row 0");

    QSignalSpy rootDirty(&root, &Item::dirty);

    paintItem(root, buffer, 0, 0);

    // Mutate text multiple times across frames: each mutation MUST emit dirty on root!
    for (int i = 1; i <= 3; ++i) {
        paintItem(root, buffer, 0, 0);
        rootDirty.clear();
        row->setText(QString("row %1").arg(i));
        QVERIFY(rootDirty.count() > 0);
    }
}

void TestLayout::testAnchorImplicitTargetResizing() {
    TextGridBuffer buffer;
    buffer.resize(60, 20);

    Item root;
    root.setWidth(40);
    root.setHeight(10);

    Row* row = new Row(&root);
    Item* a = new Item(row);
    a->setWidth(5);
    a->setHeight(2);

    Item* overlay = new Item(&root);
    overlay->anchors()->setFill(row);

    paintItem(root, buffer, 0, 0);
    QCOMPARE(overlay->width(), row->implicitWidth());

    // Add another item to row: row's implicit width grows to 10
    Item* b = new Item(row);
    b->setWidth(5);
    b->setHeight(2);

    paintItem(root, buffer, 0, 0);
    QCOMPARE(overlay->width(), row->implicitWidth());
}

class PaintProbe : public Item {
public:
    PaintProbe(char glyph, QStringList* order, QObject* parent = nullptr)
        : Item(parent), m_glyph(glyph), m_order(order) {
        setWidth(1);
        setHeight(1);
    }

    int layoutCount = 0;
    bool invalidateDuringLayout = false;
    Item* invalidateDuringPaint =
        nullptr; // paint() is const: mutate through a pointer, as a bug would
    QPointer<Item> deleteDuringPaint;

protected:
    void updateLayout() override {
        ++layoutCount;
        if (invalidateDuringLayout) markDirty(DirtyFlag::SelfDirty);
    }

    void paint(TextGridBuffer& buffer, int absX, int absY, const ClipRect&) const override {
        if (m_order) m_order->append(QChar::fromLatin1(m_glyph));
        if (Cell* cell = buffer.tryCellAt(absX, absY)) cell->setCharacter(QByteArray(1, m_glyph));
        if (invalidateDuringPaint) invalidateDuringPaint->markDirty(DirtyFlag::SelfDirty);
        if (deleteDuringPaint) delete deleteDuringPaint.data();
    }

private:
    char m_glyph;
    QStringList* m_order;
};

void TestLayout::testFrameworkOwnedPaintTraversal() {
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(3, 1));
    QStringList order;

    PaintProbe parent('P', &order);
    auto* child = new PaintProbe('C', &order, &parent);
    child->setX(1);
    paintItem(parent, buffer, 0, 0);

    QCOMPARE(order, QStringList({QStringLiteral("P"), QStringLiteral("C")}));
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("P"));
    QCOMPARE(buffer.cellAt(1, 0).character().toByteArray(), QByteArray("C"));

    auto* killer = new PaintProbe('K', nullptr, &parent);
    auto* victim = new PaintProbe('V', nullptr, &parent);
    killer->setZ(1);
    victim->setZ(2);
    killer->deleteDuringPaint = victim;
    paintItem(parent, buffer, 0, 0);
    QVERIFY(killer->deleteDuringPaint.isNull());
}

void TestLayout::testRenderPreservesNewInvalidations() {
    // Invalidations raised from updateLayout() belong to the frame being
    // rendered: the layout pass precedes the paint pass, which consumes them.
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(1, 1));
    PaintProbe item('X', nullptr);
    item.clearDirty(Item::DirtyFlags(Item::DirtyFlag::SelfDirty) |
                    Item::DirtyFlag::DescendantDirty | Item::DirtyFlag::LayoutDirty);
    item.invalidateDuringLayout = true;
    item.markDirty(Item::DirtyFlag::LayoutDirty);
    QSignalSpy dirtySpy(&item, &Item::dirty);

    paintItem(item, buffer, 0, 0);

    QCOMPARE(item.layoutCount, 1);
    QVERIFY(!item.dirtyFlags().testFlag(Item::DirtyFlag::SelfDirty));
    QVERIFY(!item.dirtyFlags().testFlag(Item::DirtyFlag::LayoutDirty));
    QCOMPARE(dirtySpy.count(), 0);
    QCOMPARE(buffer.cellAt(0, 0).character().toByteArray(), QByteArray("X"));

    // Invalidations raised from paint() are retained for a later frame but
    // never schedule one: the engine is not notified.
    PaintProbe painter('Y', nullptr);
    painter.invalidateDuringPaint = &painter;
    QSignalSpy paintSpy(&painter, &Item::dirty);
    paintItem(painter, buffer, 0, 0);
    QVERIFY(painter.dirtyFlags().testFlag(Item::DirtyFlag::SelfDirty));
    QCOMPARE(paintSpy.count(), 0);
    QCOMPARE(RenderPhase::dirtyDuringPaintCount(), 1);

    // Outside a frame, invalidations notify as before.
    painter.markDirty();
    QCOMPARE(paintSpy.count(), 1);
    QCOMPARE(RenderPhase::current(), RenderPhase::Idle);
}

void TestLayout::testSizeChangeSchedulesLayout() {
    // A container whose own size changes must lay out its children again even
    // when no child geometry changed.
    TextGridBuffer buffer;
    QVERIFY(buffer.resize(1, 1));
    PaintProbe item('X', nullptr);
    paintItem(item, buffer, 0, 0);
    const int before = item.layoutCount;

    item.setWidth(5);
    QVERIFY(item.dirtyFlags().testFlag(Item::DirtyFlag::LayoutDirty));
    paintItem(item, buffer, 0, 0);
    QCOMPARE(item.layoutCount, before + 1);

    item.setHeight(3);
    QVERIFY(item.dirtyFlags().testFlag(Item::DirtyFlag::LayoutDirty));
    paintItem(item, buffer, 0, 0);
    QCOMPARE(item.layoutCount, before + 2);

    // Implicit size only drives layout while it is the effective size.
    item.setImplicitWidth(9);
    QVERIFY(!item.dirtyFlags().testFlag(Item::DirtyFlag::LayoutDirty));
    item.setWidth(-1);
    paintItem(item, buffer, 0, 0);
    item.setImplicitWidth(11);
    QVERIFY(item.dirtyFlags().testFlag(Item::DirtyFlag::LayoutDirty));
}

void TestLayout::testImplicitSizeSignalsOnlyOnChange() {
    // A container reports an implicit size change only when the value moved,
    // so a child's height change does not fan out as a width change.
    Row row;
    Item* child = new Item(&row);
    child->setWidth(4);
    child->setHeight(2);

    QSignalSpy widthSpy(&row, &Item::implicitWidthChanged);
    QSignalSpy heightSpy(&row, &Item::implicitHeightChanged);

    child->setHeight(3);
    QCOMPARE(widthSpy.count(), 0);
    QCOMPARE(heightSpy.count(), 1);

    child->setWidth(9);
    QCOMPARE(widthSpy.count(), 1);
    QCOMPARE(heightSpy.count(), 1);

    child->setX(5); // position does not affect the row's implicit size
    QCOMPARE(widthSpy.count(), 1);

    row.setSpacing(2); // one child: spacing does not change the width
    QCOMPARE(widthSpy.count(), 1);

    Item* second = new Item(&row);
    second->setWidth(1);
    QVERIFY(widthSpy.count() >= 2);
    QCOMPARE(row.implicitWidth(), 9 + 2 + 1);

    // Items that never anchor still resolve anchors set later.
    Item parent;
    parent.setWidth(20);
    parent.setHeight(5);
    Item* late = new Item(&parent);
    late->anchors()->setFill(&parent);
    QCOMPARE(late->width(), 20);
    parent.setWidth(25);
    QCOMPARE(late->width(), 25);
}

void TestLayout::testGuardedDataStateAndTransitionLists() {
    Item item;

    auto* object = new QObject;
    auto data = item.data();
    data.append(&data, object);
    QCOMPARE(object->parent(), static_cast<QObject*>(&item));
    QCOMPARE(data.count(&data), qsizetype(1));
    delete object;
    QCOMPARE(data.count(&data), qsizetype(0));

    QObject retained;
    data.append(&data, &retained);
    data.clear(&data);
    QCOMPARE(retained.parent(), nullptr);
    QCOMPARE(data.count(&data), qsizetype(0));

    State state;
    state.setName(QStringLiteral("active"));
    state.setWhen(true);
    auto states = item.states();
    states.append(&states, &state);
    QCOMPARE(item.state(), QStringLiteral("active"));
    states.clear(&states);
    QCOMPARE(state.parent(), nullptr);
    QCOMPARE(item.state(), QString());

    Transition transition;
    auto transitions = item.transitions();
    transitions.append(&transitions, &transition);
    QCOMPARE(transitions.count(&transitions), qsizetype(1));
    transitions.clear(&transitions);
    QCOMPARE(transition.parent(), nullptr);
    QCOMPARE(transitions.count(&transitions), qsizetype(0));
}

void TestLayout::testStackLayout() {
    StackLayout stack;
    stack.setWidth(20);
    stack.setHeight(5);

    auto* first = new Item(&stack);
    first->setImplicitWidth(10);
    first->setImplicitHeight(2);

    auto* second = new Item(&stack);
    second->setImplicitWidth(14);
    second->setImplicitHeight(4);

    QCOMPARE(stack.count(), 2);
    QVERIFY(first->visible());
    QVERIFY(!second->visible());
    QCOMPARE(first->width(), 20);
    QCOMPARE(first->height(), 5);
    QCOMPARE(stack.implicitWidth(), 10);
    QCOMPARE(stack.implicitHeight(), 2);

    auto* late = new Item(&stack);
    late->setImplicitWidth(18);
    late->setImplicitHeight(3);
    QCOMPARE(stack.count(), 3);
    QVERIFY(!late->visible());

    stack.setCurrentIndex(2);
    QVERIFY(!first->visible());
    QVERIFY(!second->visible());
    QVERIFY(late->visible());
    QCOMPARE(late->width(), 20);
    QCOMPARE(late->height(), 5);
    QCOMPARE(stack.implicitWidth(), 18);
    QCOMPARE(stack.implicitHeight(), 3);

    stack.setPadding(1);
    QCOMPARE(late->x(), 1);
    QCOMPARE(late->y(), 1);
    QCOMPARE(late->width(), 18);
    QCOMPARE(late->height(), 3);
    QCOMPARE(stack.implicitWidth(), 20);
    QCOMPARE(stack.implicitHeight(), 5);
}

void TestLayout::testItemPaddingAndParentAnchors() {
    Rectangle parent;
    parent.setWidth(20);
    parent.setHeight(10);
    parent.border()->setStyle(Border::Single);
    parent.setPadding(1);

    // Effective padding: 1 (border) + 1 (padding) = 2 on all sides
    QCOMPARE(parent.leftPadding(), 2);
    QCOMPARE(parent.rightPadding(), 2);
    QCOMPARE(parent.topPadding(), 2);
    QCOMPARE(parent.bottomPadding(), 2);

    // 1. Un-anchored child defaults to (leftPadding, topPadding)
    auto* unanchored = new Item(&parent);
    unanchored->setWidth(4);
    unanchored->setHeight(2);

    // 2. Child with explicit x/y keeps its explicit coordinate
    auto* explicitZero = new Item(&parent);
    explicitZero->setX(0);
    explicitZero->setY(0);
    explicitZero->setWidth(4);
    explicitZero->setHeight(1);

    // 3. Child with anchors.fill: parent fills the padded content area
    auto* filled = new Item(&parent);
    filled->anchors()->setFill(&parent);
    QCOMPARE(filled->x(), 2);
    QCOMPARE(filled->y(), 2);
    QCOMPARE(filled->width(), 16);
    QCOMPARE(filled->height(), 6);

    // 4. Child with anchors.centerIn: parent centers within the padded content area
    auto* centered = new Item(&parent);
    centered->setWidth(4);
    centered->setHeight(2);
    centered->anchors()->setCenterIn(&parent);
    QCOMPARE(centered->x(), 2 + (16 - 4) / 2);
    QCOMPARE(centered->y(), 2 + (6 - 2) / 2);

    // 5. Child with edge anchors to parent respects directional padding
    auto* edged = new Item(&parent);
    edged->anchors()->setLeft(parent.left());
    edged->anchors()->setRight(parent.right());
    edged->anchors()->setTop(parent.top());
    edged->anchors()->setBottom(parent.bottom());
    QCOMPARE(edged->x(), 2);
    QCOMPARE(edged->y(), 2);
    QCOMPARE(edged->width(), 16);
    QCOMPARE(edged->height(), 6);

    // 6. MouseArea with anchors.fill: parent ignores parent padding and covers full outer bounds
    auto* mouseArea = new MouseArea(&parent);
    mouseArea->anchors()->setFill(&parent);
    QCOMPARE(mouseArea->x(), 0);
    QCOMPARE(mouseArea->y(), 0);
    QCOMPARE(mouseArea->width(), 20);
    QCOMPARE(mouseArea->height(), 10);

    TextGridBuffer buffer;
    buffer.resize(20, 10);
    paintItem(parent, buffer, 0, 0);
    QCOMPARE(unanchored->x(), 2);
    QCOMPARE(unanchored->y(), 2);
    QCOMPARE(explicitZero->x(), 0);
    QCOMPARE(explicitZero->y(), 0);

    // 7. Directional padding overrides update both anchored and un-anchored children
    parent.setLeftPadding(3);
    parent.setRightPadding(4);
    parent.setTopPadding(1);
    parent.setBottomPadding(2);
    // Border adds +1 to each side -> lp=4, rp=5, tp=2, bp=3
    QCOMPARE(filled->x(), 4);
    QCOMPARE(filled->y(), 2);
    QCOMPARE(filled->width(), 20 - 4 - 5);
    QCOMPARE(filled->height(), 10 - 2 - 3);
    QCOMPARE(edged->x(), 4);
    QCOMPARE(edged->y(), 2);
    QCOMPARE(edged->width(), 11);
    QCOMPARE(edged->height(), 5);

    paintItem(parent, buffer, 0, 0);
    QCOMPARE(unanchored->x(), 4);
    QCOMPARE(unanchored->y(), 2);
    QCOMPARE(explicitZero->x(), 0);
    QCOMPARE(explicitZero->y(), 0);
}

void TestLayout::testRowLayoutCrossAxisSizingAndAlignment() {
    RowLayout row;
    row.setWidth(40);
    row.setHeight(5);
    row.setSpacing(1);

    // Zero-implicit-height item sized via Layout.preferredHeight and vertically centered.
    auto* centered = new Rectangle(&row);
    auto* centeredLayout =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(centered, true));
    QVERIFY(centeredLayout);
    centeredLayout->fillWidth = true;
    centeredLayout->preferredHeight = 3;
    centeredLayout->alignment = Qt::AlignVCenter;

    // Preferred height exceeding crossAvailable shrinks to crossAvailable down to minimumHeight.
    auto* clamped = new Rectangle(&row);
    auto* clampedLayout =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(clamped, true));
    QVERIFY(clampedLayout);
    clampedLayout->preferredWidth = 8;
    clampedLayout->preferredHeight = 9;
    clampedLayout->minimumHeight = 2;

    // Explicit height without cross-axis Layout constraints is preserved and can bottom-align.
    auto* bottomAligned = new Item(&row);
    bottomAligned->setWidth(6);
    bottomAligned->setHeight(2);
    auto* bottomLayout =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(bottomAligned, true));
    QVERIFY(bottomLayout);
    bottomLayout->preferredWidth = 6;
    bottomLayout->alignment = Qt::AlignBottom;

    QCOMPARE(row.implicitHeight(), 9);

    TextGridBuffer buffer;
    buffer.resize(40, 5);
    paintItem(row, buffer, 0, 0);

    QCOMPARE(centered->height(), 3);
    QCOMPARE(centered->y(), 1);
    QCOMPARE(clamped->height(), 5);
    QCOMPARE(clamped->y(), 0);
    QCOMPARE(bottomAligned->height(), 2);
    QCOMPARE(bottomAligned->y(), 3);

    // When constrained below minimumHeight, minimumHeight wins over crossAvailable.
    row.setHeight(1);
    paintItem(row, buffer, 0, 0);
    QCOMPARE(clamped->height(), 2);
}

void TestLayout::testColumnLayoutCrossAxisSizingAndAlignment() {
    ColumnLayout col;
    col.setWidth(20);
    col.setHeight(10);
    col.setSpacing(1);

    // Zero-implicit-width item sized via Layout.preferredWidth and horizontally centered.
    auto* centered = new Rectangle(&col);
    auto* centeredLayout =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(centered, true));
    QVERIFY(centeredLayout);
    centeredLayout->preferredWidth = 10;
    centeredLayout->preferredHeight = 2;
    centeredLayout->alignment = Qt::AlignHCenter;

    // Preferred width exceeding crossAvailable shrinks to crossAvailable down to minimumWidth.
    auto* clamped = new Rectangle(&col);
    auto* clampedLayout =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(clamped, true));
    QVERIFY(clampedLayout);
    clampedLayout->preferredWidth = 30;
    clampedLayout->minimumWidth = 6;
    clampedLayout->preferredHeight = 2;

    // Explicit width without cross-axis Layout constraints is preserved and right-aligned.
    auto* rightAligned = new Item(&col);
    rightAligned->setWidth(4);
    rightAligned->setHeight(2);
    auto* rightLayout =
        qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(rightAligned, true));
    QVERIFY(rightLayout);
    rightLayout->preferredHeight = 2;
    rightLayout->alignment = Qt::AlignRight;

    QCOMPARE(col.implicitWidth(), 30);

    TextGridBuffer buffer;
    buffer.resize(20, 10);
    paintItem(col, buffer, 0, 0);

    QCOMPARE(centered->width(), 10);
    QCOMPARE(centered->x(), 5);
    QCOMPARE(clamped->width(), 20);
    QCOMPARE(clamped->x(), 0);
    QCOMPARE(rightAligned->width(), 4);
    QCOMPARE(rightAligned->x(), 16);

    col.setWidth(4);
    paintItem(col, buffer, 0, 0);
    QCOMPARE(clamped->width(), 6);
}

QTEST_MAIN(TestLayout)
#include "test_layout.moc"
