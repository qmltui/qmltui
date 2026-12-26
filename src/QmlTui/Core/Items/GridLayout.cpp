#include <QmlTui/Core/Items/GridLayout.h>
#include <QmlTui/Core/Items/Layout.h>
#include <algorithm>
#include <vector>
#include <set>

namespace qmltui {

GridLayout::GridLayout(QObject* parent) : Item(parent) {
    setItemFlag(ItemFlag::NonPaintingContainer);
    setClip(true);
    markDirty(DirtyFlag::LayoutDirty | DirtyFlag::SelfDirty);
}

GridLayout::~GridLayout() = default;

void GridLayout::setColumns(int cols) {
    if (m_columns == cols) return;
    m_columns = cols;
    emit columnsChanged();
    markDirty(DirtyFlag::LayoutDirty | DirtyFlag::SelfDirty);
    notifyImplicitSizeIfChanged();
}

void GridLayout::setRows(int r) {
    if (m_rows == r) return;
    m_rows = r;
    emit rowsChanged();
    markDirty(DirtyFlag::LayoutDirty | DirtyFlag::SelfDirty);
    notifyImplicitSizeIfChanged();
}

void GridLayout::setColumnSpacing(int spacing) {
    const int sanitized = (std::max)(0, spacing);
    if (m_columnSpacing == sanitized) return;
    m_columnSpacing = sanitized;
    emit columnSpacingChanged();
    markDirty(DirtyFlag::LayoutDirty | DirtyFlag::SelfDirty);
    notifyImplicitSizeIfChanged();
}

void GridLayout::setRowSpacing(int spacing) {
    const int sanitized = (std::max)(0, spacing);
    if (m_rowSpacing == sanitized) return;
    m_rowSpacing = sanitized;
    emit rowSpacingChanged();
    markDirty(DirtyFlag::LayoutDirty | DirtyFlag::SelfDirty);
    notifyImplicitSizeIfChanged();
}

void GridLayout::setFlow(Flow flow) {
    if (m_flow == flow) return;
    m_flow = flow;
    emit flowChanged();
    markDirty(DirtyFlag::LayoutDirty | DirtyFlag::SelfDirty);
    notifyImplicitSizeIfChanged();
}

namespace {

struct GridItemInfo {
    Item* item = nullptr;
    int row = 0;
    int col = 0;
    int rowSpan = 1;
    int colSpan = 1;
    LayoutAttached* layout = nullptr;
};

struct GridMetrics {
    std::vector<GridItemInfo> items;
    std::vector<int> colWidths;
    std::vector<int> rowHeights;
    std::vector<bool> colFill;
    std::vector<bool> rowFill;
    int maxRow = 0;
    int maxCol = 0;
};

void distributeSpanDeficit(std::vector<int>& tracks, int start, int span, int deficit) {
    if (deficit <= 0 || span <= 0) return;
    const int base = deficit / span;
    const int rem = deficit % span;
    for (int i = 0; i < span; ++i) {
        tracks[start + i] += base + (i < rem ? 1 : 0);
    }
}

GridMetrics computeGridMetrics(const QList<Item*>& children, int configuredCols, int configuredRows,
                               GridLayout::Flow flow) {
    GridMetrics m;
    std::vector<Item*> visibleChildren;
    for (Item* item : children) {
        if (item && item->visible()) visibleChildren.push_back(item);
    }
    if (visibleChildren.empty()) return m;

    int targetCols = configuredCols;
    if (targetCols <= 0) {
        targetCols =
            (configuredRows > 0)
                ? (std::max)(1, static_cast<int>((visibleChildren.size() + configuredRows - 1) /
                                                 configuredRows))
                : 2;
    }
    int targetRows = configuredRows;
    if (flow == GridLayout::TopToBottom && targetRows <= 0) {
        targetRows =
            (configuredCols > 0)
                ? (std::max)(1, static_cast<int>((visibleChildren.size() + configuredCols - 1) /
                                                 configuredCols))
                : 2;
    }

    std::set<std::pair<int, int>> occupiedCells;
    int autoRow = 0;
    int autoCol = 0;

    for (Item* item : visibleChildren) {
        auto* attached =
            qobject_cast<LayoutAttached*>(qmlAttachedPropertiesObject<Layout>(item, false));
        int r = attached ? attached->row : -1;
        int c = attached ? attached->column : -1;
        const int rSpan = (std::max)(1, attached ? attached->rowSpan : 1);
        const int cSpan = (std::max)(1, attached ? attached->columnSpan : 1);

        if (r < 0 || c < 0) {
            while (occupiedCells.count({autoRow, autoCol})) {
                if (flow == GridLayout::LeftToRight) {
                    ++autoCol;
                    if (targetCols > 0 && autoCol >= targetCols) {
                        autoCol = 0;
                        ++autoRow;
                    }
                } else {
                    ++autoRow;
                    if (targetRows > 0 && autoRow >= targetRows) {
                        autoRow = 0;
                        ++autoCol;
                    }
                }
            }
            r = autoRow;
            c = autoCol;
        }

        for (int dr = 0; dr < rSpan; ++dr) {
            for (int dc = 0; dc < cSpan; ++dc) {
                occupiedCells.insert({r + dr, c + dc});
            }
        }

        m.items.push_back({item, r, c, rSpan, cSpan, attached});

        if (flow == GridLayout::LeftToRight) {
            autoCol = c + cSpan;
            autoRow = r;
            if (targetCols > 0 && autoCol >= targetCols) {
                autoCol = 0;
                ++autoRow;
            }
        } else {
            autoRow = r + rSpan;
            autoCol = c;
            if (targetRows > 0 && autoRow >= targetRows) {
                autoRow = 0;
                ++autoCol;
            }
        }
    }

    for (const auto& info : m.items) {
        m.maxRow = (std::max)(m.maxRow, info.row + info.rowSpan);
        m.maxCol = (std::max)(m.maxCol, info.col + info.colSpan);
    }

    m.colWidths.assign(m.maxCol, 0);
    m.rowHeights.assign(m.maxRow, 0);
    m.colFill.assign(m.maxCol, false);
    m.rowFill.assign(m.maxRow, false);

    auto itemPrefW = [](const GridItemInfo& info) {
        int prefW = info.item->implicitWidth();
        if (info.layout) {
            if (info.layout->preferredWidth >= 0) prefW = info.layout->preferredWidth;
            const int minW = info.layout->minimumWidth;
            const int maxW = (std::max)(minW, info.layout->maximumWidth);
            prefW = std::clamp(prefW, minW, maxW);
        }
        return prefW;
    };
    auto itemPrefH = [](const GridItemInfo& info) {
        int prefH = info.item->implicitHeight();
        if (info.layout) {
            if (info.layout->preferredHeight >= 0) prefH = info.layout->preferredHeight;
            const int minH = info.layout->minimumHeight;
            const int maxH = (std::max)(minH, info.layout->maximumHeight);
            prefH = std::clamp(prefH, minH, maxH);
        }
        return prefH;
    };

    for (const auto& info : m.items) {
        const int prefW = itemPrefW(info);
        const int prefH = itemPrefH(info);
        if (info.layout) {
            if (info.layout->fillWidth) {
                for (int c = info.col; c < info.col + info.colSpan; ++c)
                    m.colFill[c] = true;
            }
            if (info.layout->fillHeight) {
                for (int r = info.row; r < info.row + info.rowSpan; ++r)
                    m.rowFill[r] = true;
            }
        }
        if (info.colSpan == 1) m.colWidths[info.col] = (std::max)(m.colWidths[info.col], prefW);
        if (info.rowSpan == 1) m.rowHeights[info.row] = (std::max)(m.rowHeights[info.row], prefH);
    }

    for (const auto& info : m.items) {
        if (info.colSpan > 1) {
            int current = 0;
            for (int c = info.col; c < info.col + info.colSpan; ++c)
                current += m.colWidths[c];
            distributeSpanDeficit(m.colWidths, info.col, info.colSpan, itemPrefW(info) - current);
        }
        if (info.rowSpan > 1) {
            int current = 0;
            for (int r = info.row; r < info.row + info.rowSpan; ++r)
                current += m.rowHeights[r];
            distributeSpanDeficit(m.rowHeights, info.row, info.rowSpan, itemPrefH(info) - current);
        }
    }
    return m;
}

} // namespace

void GridLayout::layoutChildren() {
    GridMetrics metrics = computeGridMetrics(childItems(), m_columns, m_rows, m_flow);
    if (metrics.items.empty()) return;

    const int maxCol = metrics.maxCol;
    const int maxRow = metrics.maxRow;
    auto& colWidths = metrics.colWidths;
    auto& rowHeights = metrics.rowHeights;

    const int totalSpacingW = (std::max)(0, maxCol - 1) * m_columnSpacing;
    int totalColW = totalSpacingW;
    for (int w : colWidths)
        totalColW += w;

    const int totalSpacingH = (std::max)(0, maxRow - 1) * m_rowSpacing;
    int totalRowH = totalSpacingH;
    for (int h : rowHeights)
        totalRowH += h;

    const int availW = hasExplicitWidth() && width() > 0
                           ? (std::max)(0, width() - leftPadding() - rightPadding())
                           : 0;
    if (availW > totalColW) {
        int fillColsCount = 0;
        for (bool fill : metrics.colFill)
            if (fill) ++fillColsCount;
        if (fillColsCount > 0) {
            const int extra = availW - totalColW;
            const int base = extra / fillColsCount;
            int rem = extra % fillColsCount;
            for (int c = 0; c < maxCol; ++c) {
                if (metrics.colFill[c]) {
                    colWidths[c] += base + (rem > 0 ? 1 : 0);
                    if (rem > 0) --rem;
                }
            }
        }
    }

    const int availH = hasExplicitHeight() && height() > 0
                           ? (std::max)(0, height() - topPadding() - bottomPadding())
                           : 0;
    if (availH > totalRowH) {
        int fillRowsCount = 0;
        for (bool fill : metrics.rowFill)
            if (fill) ++fillRowsCount;
        if (fillRowsCount > 0) {
            const int extra = availH - totalRowH;
            const int base = extra / fillRowsCount;
            int rem = extra % fillRowsCount;
            for (int r = 0; r < maxRow; ++r) {
                if (metrics.rowFill[r]) {
                    rowHeights[r] += base + (rem > 0 ? 1 : 0);
                    if (rem > 0) --rem;
                }
            }
        }
    }

    std::vector<int> colX(maxCol, leftPadding());
    for (int c = 1; c < maxCol; ++c) {
        colX[c] = colX[c - 1] + colWidths[c - 1] + m_columnSpacing;
    }

    std::vector<int> rowY(maxRow, topPadding());
    for (int r = 1; r < maxRow; ++r) {
        rowY[r] = rowY[r - 1] + rowHeights[r - 1] + m_rowSpacing;
    }

    for (const auto& info : metrics.items) {
        const int cellX = colX[info.col];
        const int cellY = rowY[info.row];

        int cellW = 0;
        for (int c = info.col; c < info.col + info.colSpan; ++c)
            cellW += colWidths[c];
        cellW += (info.colSpan - 1) * m_columnSpacing;

        int cellH = 0;
        for (int r = info.row; r < info.row + info.rowSpan; ++r)
            cellH += rowHeights[r];
        cellH += (info.rowSpan - 1) * m_rowSpacing;

        int itemW = info.item->implicitWidth();
        int itemH = info.item->implicitHeight();

        bool fillW = false;
        bool fillH = false;
        Qt::Alignment align = Qt::AlignLeft | Qt::AlignTop;

        if (info.layout) {
            if (info.layout->preferredWidth >= 0) itemW = info.layout->preferredWidth;
            if (info.layout->preferredHeight >= 0) itemH = info.layout->preferredHeight;
            fillW = info.layout->fillWidth;
            fillH = info.layout->fillHeight;
            align = info.layout->alignment;
            const int minW = info.layout->minimumWidth;
            const int maxW = (std::max)(minW, info.layout->maximumWidth);
            const int minH = info.layout->minimumHeight;
            const int maxH = (std::max)(minH, info.layout->maximumHeight);
            itemW = fillW ? std::clamp(cellW, minW, maxW)
                          : std::clamp((std::min)(itemW, cellW), minW, maxW);
            itemH = fillH ? std::clamp(cellH, minH, maxH)
                          : std::clamp((std::min)(itemH, cellH), minH, maxH);
        } else {
            itemW = (std::min)(itemW, cellW);
            itemH = (std::min)(itemH, cellH);
        }

        int posX = cellX;
        if (!fillW) {
            if (align & Qt::AlignRight)
                posX = cellX + cellW - itemW;
            else if (align & Qt::AlignHCenter)
                posX = cellX + (cellW - itemW) / 2;
        }

        int posY = cellY;
        if (!fillH) {
            if (align & Qt::AlignBottom)
                posY = cellY + cellH - itemH;
            else if (align & Qt::AlignVCenter)
                posY = cellY + (cellH - itemH) / 2;
        }

        info.item->setX(posX);
        info.item->setY(posY);
        info.item->setWidth(itemW);
        info.item->setHeight(itemH);
    }
    clearDirty(DirtyFlag::LayoutDirty);
}

int GridLayout::implicitWidth() const {
    const GridMetrics metrics = computeGridMetrics(childItems(), m_columns, m_rows, m_flow);
    if (metrics.items.empty()) return leftPadding() + rightPadding();

    int totalW =
        leftPadding() + rightPadding() + (std::max)(0, metrics.maxCol - 1) * m_columnSpacing;
    for (int w : metrics.colWidths)
        totalW += w;
    return totalW;
}

int GridLayout::implicitHeight() const {
    const GridMetrics metrics = computeGridMetrics(childItems(), m_columns, m_rows, m_flow);
    if (metrics.items.empty()) return topPadding() + bottomPadding();

    int totalH = topPadding() + bottomPadding() + (std::max)(0, metrics.maxRow - 1) * m_rowSpacing;
    for (int h : metrics.rowHeights)
        totalH += h;
    return totalH;
}

void GridLayout::updateLayout() {
    layoutChildren();
}

} // namespace qmltui
