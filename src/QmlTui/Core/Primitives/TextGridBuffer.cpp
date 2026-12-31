#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include <QmlTui/Core/Primitives/UnicodeText.h>
#include <algorithm>
#include <utility>

namespace qmltui {

TextGridBuffer::TextGridBuffer() = default;

bool TextGridBuffer::resize(int width, int height) {
    constexpr size_t MaxCellCount = 10'000'000;
    if (width < 0 || height < 0) return false;
    const size_t cellWidth = static_cast<size_t>(width);
    const size_t cellHeight = static_cast<size_t>(height);
    if (cellHeight != 0 && cellWidth > MaxCellCount / cellHeight) return false;
    const size_t cellCount = cellWidth * cellHeight;
    if (cellCount > MaxCellCount) return false;

    m_width = width;
    m_height = height;
    m_cells.resize(cellCount);
    clear();
    return true;
}

void TextGridBuffer::swap(TextGridBuffer& other) noexcept {
    using std::swap;
    swap(m_width, other.m_width);
    swap(m_height, other.m_height);
    swap(m_cells, other.m_cells);
    swap(m_links, other.m_links);
    swap(m_activeLinkId, other.m_activeLinkId);
}

void TextGridBuffer::clear() {
    std::fill(m_cells.begin(), m_cells.end(), Cell{});
    m_links.clear();
    m_activeLinkId = 0;
}

void TextGridBuffer::clearRect(int x, int y, int width, int height) {
    if (width <= 0 || height <= 0) return;
    const int startX = (std::max)(x, 0);
    const int endX = (std::min)(x + width, m_width);
    const int startY = (std::max)(y, 0);
    const int endY = (std::min)(y + height, m_height);
    if (startX >= endX || startY >= endY) return;

    for (int cy = startY; cy < endY; ++cy) {
        splitWideGlyphSpan(startX, cy, endX - startX);
        Cell* row = &m_cells[static_cast<size_t>(cy * m_width)];
        std::fill(row + startX, row + endX, Cell{});
    }
}

uint32_t TextGridBuffer::dimArgb32(uint32_t argb) {
    if ((argb >> 24) == 0 || Color::isTransparent(argb) || Color::isAnsiIndex(argb)) {
        return argb;
    }
    const uint32_t r = (((argb >> 16) & 0xFFu) * 3u + 2u) / 5u;
    const uint32_t g = (((argb >> 8) & 0xFFu) * 3u + 2u) / 5u;
    const uint32_t b = ((argb & 0xFFu) * 3u + 2u) / 5u;
    return (argb & 0xFF000000u) | (r << 16) | (g << 8) | b;
}

void TextGridBuffer::dimRect(int x, int y, int width, int height) {
    if (width <= 0 || height <= 0) return;
    const int left = (std::max)(x, 0);
    const int right = (std::min)(x + width, m_width);
    const int top = (std::max)(y, 0);
    const int bottom = (std::min)(y + height, m_height);
    if (left >= right || top >= bottom) return;

    for (int cy = top; cy < bottom; ++cy) {
        int xStart = left;
        int xEnd = right;
        while (xStart < xEnd && cellAt(xStart, cy).continuation)
            ++xStart;
        while (xEnd > xStart && cellAt(xEnd - 1, cy).displayWidth > 1)
            --xEnd;
        for (int cx = xStart; cx < xEnd; ++cx) {
            Cell& cell = cellAt(cx, cy);
            const auto cleared =
                static_cast<uint8_t>(cell.attributes) & ~static_cast<uint8_t>(TextAttribute::Bold);
            cell.attributes = static_cast<TextAttribute>(cleared) | TextAttribute::Dim;
            cell.bgColor = dimArgb32(cell.bgColor);
        }
    }
}

void TextGridBuffer::copyFrom(const TextGridBuffer& other) {
    if (this == &other) return;
    m_width = other.m_width;
    m_height = other.m_height;
    m_cells.assign(other.m_cells.begin(), other.m_cells.end());
    m_links = other.m_links;
    m_activeLinkId = 0;
}

uint8_t TextGridBuffer::registerLink(const QString& url) {
    if (url.isEmpty()) return 0;
    const qsizetype existing = m_links.indexOf(url);
    if (existing >= 0) return static_cast<uint8_t>(existing + 1);
    if (m_links.size() >= 255) return 0;
    m_links.append(url);
    return static_cast<uint8_t>(m_links.size());
}

QString TextGridBuffer::linkUrl(uint8_t linkId) const {
    return (linkId > 0 && linkId <= m_links.size()) ? m_links.at(linkId - 1) : QString();
}

bool TextGridBuffer::contains(int x, int y) const {
    return x >= 0 && x < m_width && y >= 0 && y < m_height;
}

Cell* TextGridBuffer::tryCellAt(int x, int y) {
    return contains(x, y) ? &m_cells[static_cast<size_t>(y * m_width + x)] : nullptr;
}

const Cell* TextGridBuffer::tryCellAt(int x, int y) const {
    return contains(x, y) ? &m_cells[static_cast<size_t>(y * m_width + x)] : nullptr;
}

Cell& TextGridBuffer::cellAt(int x, int y) {
    Q_ASSERT(contains(x, y));
    return m_cells[static_cast<size_t>(y * m_width + x)];
}

const Cell& TextGridBuffer::cellAt(int x, int y) const {
    Q_ASSERT(contains(x, y));
    return m_cells[static_cast<size_t>(y * m_width + x)];
}

// diff(), diffRelative() and toAnsiString() live in TextGridBufferAnsi.cpp.

void TextGridBuffer::writeText(int x, int y, const QString& text, uint32_t fgColor,
                               uint32_t bgColor, TextAttribute attributes) {
    if (y < 0 || y >= m_height || x >= m_width) return;

    int curX = x;
    GraphemeIterator iterator(text, /*sanitizeControls=*/true);
    GraphemeRef cluster;
    while (iterator.next(cluster)) {
        const int advance =
            setGrapheme(curX, y, cluster.utf16, cluster.width, fgColor, bgColor, attributes);
        if (advance < 0) break;
        curX += advance;
    }
}

void TextGridBuffer::splitWideGlyphSpan(int startX, int y, int spanWidth) {
    if (spanWidth <= 0 || m_width <= 0 || y < 0 || y >= m_height) return;
    const int left = (std::max)(0, startX);
    const int right = (std::min)(m_width, startX + spanWidth);
    if (left >= right) return;

    if (cellAt(left, y).continuation && left > 0) {
        Cell& prev = cellAt(left - 1, y);
        prev.setCharacter(" ");
        prev.displayWidth = 1;
        prev.continuation = false;
    }
    const int last = right - 1;
    if (cellAt(last, y).displayWidth == 2 && right < m_width) {
        Cell& next = cellAt(right, y);
        next.setCharacter(" ");
        next.displayWidth = 1;
        next.continuation = false;
    }
}

int TextGridBuffer::setGrapheme(int x, int y, QStringView cluster, int width, uint32_t fgColor,
                                uint32_t bgColor, TextAttribute attributes, int minClipX) {
    char encoded[Cell::MaxGraphemeBytes];
    const int length = UnicodeText::encodeUtf8(cluster, encoded, sizeof encoded,
                                               /*sanitizeControls=*/true);
    if (length >= 0)
        return setGrapheme(x, y, QByteArrayView(encoded, length), width, fgColor, bgColor,
                           attributes, minClipX);
    // Avoid unbounded heap allocations on pathological combining-mark clusters:
    // at most Cell::MaxGraphemeBytes UTF-16 code units can fit in MaxGraphemeBytes UTF-8 bytes.
    qsizetype prefixUnits = (std::min)(cluster.size(), qsizetype(Cell::MaxGraphemeBytes));
    if (prefixUnits > 0 && cluster.at(prefixUnits - 1).isHighSurrogate()) --prefixUnits;
    const QByteArray fallback =
        UnicodeText::toUtf8(cluster.first(prefixUnits), /*sanitizeControls=*/true);
    return setGrapheme(x, y, QByteArrayView(fallback), width, fgColor, bgColor, attributes,
                       minClipX);
}

int TextGridBuffer::setGrapheme(int x, int y, QByteArrayView utf8, int width, uint32_t fgColor,
                                uint32_t bgColor, TextAttribute attributes, int minClipX) {
    fgColor = Color::fromArgb32(fgColor).paintedArgb32();
    bgColor = Color::fromArgb32(bgColor).paintedArgb32();
    width = (std::max)(0, width);
    if (m_width <= 0 || m_height <= 0 || y < 0 || y >= m_height) return width;

    const int leftBound = (std::max)(0, minClipX);
    if (width == 0) {
        if (x > leftBound && m_width > leftBound) {
            int targetX = (std::min)(x, m_width) - 1;
            while (targetX > leftBound && cellAt(targetX, y).continuation)
                --targetX;
            if (!cellAt(targetX, y).continuation) cellAt(targetX, y).appendCharacter(utf8);
        }
        return 0;
    }
    if (x + width > m_width) return -1;
    if (x < leftBound || x >= m_width) return width;

    splitWideGlyphSpan(x, y, width);
    Cell& cell = cellAt(x, y);

    cell.fgColor = fgColor;
    if ((bgColor >> 24) != 0) cell.bgColor = bgColor;
    cell.attributes = attributes;
    cell.linkId = m_activeLinkId;
    cell.setCharacter(utf8);
    cell.displayWidth = static_cast<uint8_t>(width);
    cell.continuation = false;
    for (int offset = 1; offset < width; ++offset) {
        Cell& continuation = cellAt(x + offset, y);
        if ((bgColor >> 24) != 0) continuation.bgColor = bgColor;
        continuation.fgColor = fgColor;
        continuation.attributes = attributes;
        continuation.linkId = m_activeLinkId;
        continuation.clearCharacter();
        continuation.displayWidth = 0;
        continuation.continuation = true;
    }
    return width;
}

void TextGridBuffer::writeSingleCell(int x, int y, QByteArrayView glyph, uint32_t fgColor,
                                     uint32_t bgColor) {
    if (!contains(x, y)) return;
    splitWideGlyphSpan(x, y, 1);
    Cell& cell = cellAt(x, y);
    cell.fgColor = fgColor;
    if ((bgColor >> 24) != 0) cell.bgColor = bgColor;
    cell.attributes = TextAttribute::None;
    cell.linkId = m_activeLinkId;
    cell.setCharacter(glyph);
    cell.displayWidth = 1;
    cell.continuation = false;
}

void TextGridBuffer::drawLine(int x1, int y1, int x2, int y2, const char* character,
                              uint32_t fgColor, uint32_t bgColor) {
    fgColor = Color::fromArgb32(fgColor).paintedArgb32();
    bgColor = Color::fromArgb32(bgColor).paintedArgb32();
    int dx = std::abs(x2 - x1);
    int dy = std::abs(y2 - y1);
    int sx = (x1 < x2) ? 1 : -1;
    int sy = (y1 < y2) ? 1 : -1;
    int err = dx - dy;

    const QByteArrayView glyph(character); // measured once, not per cell
    while (true) {
        writeSingleCell(x1, y1, glyph, fgColor, bgColor);
        if (x1 == x2 && y1 == y2) break;
        int e2 = 2 * err;
        if (e2 > -dy) {
            err -= dy;
            x1 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y1 += sy;
        }
    }
}

void TextGridBuffer::fillRect(int x, int y, int width, int height, const char* character,
                              uint32_t fgColor, uint32_t bgColor) {
    if (width <= 0 || height <= 0) return;
    fgColor = Color::fromArgb32(fgColor).paintedArgb32();
    bgColor = Color::fromArgb32(bgColor).paintedArgb32();
    const int startX = (std::max)(x, 0);
    const int endX = (std::min)(x + width, m_width);
    const int startY = (std::max)(y, 0);
    const int endY = (std::min)(y + height, m_height);
    if (startX >= endX || startY >= endY) return;

    const QByteArrayView glyph(character);
    const bool hasBg = (bgColor >> 24) != 0;
    for (int cy = startY; cy < endY; ++cy) {
        splitWideGlyphSpan(startX, cy, endX - startX);
        for (int cx = startX; cx < endX; ++cx) {
            Cell& cell = cellAt(cx, cy);
            cell.fgColor = fgColor;
            if (hasBg) cell.bgColor = bgColor;
            cell.attributes = TextAttribute::None;
            cell.linkId = m_activeLinkId;
            cell.setCharacter(glyph);
            cell.displayWidth = 1;
            cell.continuation = false;
        }
    }
}

void TextGridBuffer::drawBox(int x, int y, int width, int height, uint32_t fgColor,
                             uint32_t bgColor) {
    if (width <= 0 || height <= 0) return;
    fgColor = Color::fromArgb32(fgColor).paintedArgb32();
    bgColor = Color::fromArgb32(bgColor).paintedArgb32();

    const QByteArrayView topLeft("\xE2\x94\x8C");     // ┌
    const QByteArrayView topRight("\xE2\x94\x90");    // ┐
    const QByteArrayView bottomLeft("\xE2\x94\x94");  // └
    const QByteArrayView bottomRight("\xE2\x94\x98"); // ┘
    const QByteArrayView horizontal("\xE2\x94\x80");  // ─
    const QByteArrayView vertical("\xE2\x94\x82");    // │

    auto setCellChar = [&](int cx, int cy, QByteArrayView glyph) {
        writeSingleCell(cx, cy, glyph, fgColor, bgColor);
    };

    if (width == 1 && height == 1) {
        setCellChar(x, y, topLeft);
        return;
    }

    for (int cx = x + 1; cx < x + width - 1; ++cx) {
        setCellChar(cx, y, horizontal);
        if (height > 1) {
            setCellChar(cx, y + height - 1, horizontal);
        }
    }

    for (int cy = y + 1; cy < y + height - 1; ++cy) {
        setCellChar(x, cy, vertical);
        if (width > 1) {
            setCellChar(x + width - 1, cy, vertical);
        }
    }

    setCellChar(x, y, topLeft);
    if (width > 1) setCellChar(x + width - 1, y, topRight);
    if (height > 1) setCellChar(x, y + height - 1, bottomLeft);
    if (width > 1 && height > 1) setCellChar(x + width - 1, y + height - 1, bottomRight);
}

} // namespace qmltui
