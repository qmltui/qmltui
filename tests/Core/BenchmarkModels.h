#pragma once

#include <QAbstractListModel>
#include <QList>
#include <algorithm>
#include <cmath>
#include <vector>

#include <QmlTui/Core/Primitives/Color.h>
#include <QmlTui/Core/Primitives/Span.h>

namespace qmltui::bench {

// Nearest-rank percentile of nanosecond samples converted to microseconds.
inline double percentileUs(std::vector<qint64> values, double fraction) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const auto idx = static_cast<size_t>(
        std::clamp<double>(std::ceil(values.size() * fraction) - 1.0, 0.0, values.size() - 1.0));
    return values[idx] / 1000.0;
}

// Nearest-rank percentile of integer samples.
inline qint64 percentileInt(std::vector<qint64> values, double fraction) {
    if (values.empty()) return 0;
    std::sort(values.begin(), values.end());
    const auto idx = static_cast<size_t>(
        std::clamp<double>(std::ceil(values.size() * fraction) - 1.0, 0.0, values.size() - 1.0));
    return values[idx];
}

// Flat 1-column list model exposing integer row indices on Qt::DisplayRole.
class IntCountModel final : public QAbstractListModel {
public:
    explicit IntCountModel(int count, QObject* parent = nullptr)
        : QAbstractListModel(parent), m_count(count) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : m_count;
    }

    QVariant data(const QModelIndex& index, int role) const override {
        return index.isValid() && role == Qt::DisplayRole ? QVariant(index.row()) : QVariant();
    }

    QHash<int, QByteArray> roleNames() const override { return {{Qt::DisplayRole, "display"}}; }

    void touch(int row) { emit dataChanged(index(row, 0), index(row, 0), {Qt::DisplayRole}); }

private:
    int m_count;
};

// Flat 1-column list model exposing formatted "Row N" labels (or styled Span
// lists) while counting data() reads and bumping a generation counter on touch().
class LabelCountModel final : public QAbstractListModel {
public:
    explicit LabelCountModel(int count, bool returnSpans = false, QObject* parent = nullptr)
        : QAbstractListModel(parent), m_count(count), m_returnSpans(returnSpans) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : m_count;
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) return {};
        ++reads;
        if (role != Qt::DisplayRole) return {};
        if (m_returnSpans) {
            return QVariant::fromValue(
                QList<qmltui::Span>{qmltui::Span(QStringLiteral("Row "), qmltui::Color("#00ff88")),
                                    qmltui::Span(QString::number(index.row() + m_generation),
                                                 qmltui::Color("#ff8800"))});
        }
        return QVariant(QStringLiteral("Row %1").arg(index.row() + m_generation));
    }

    QHash<int, QByteArray> roleNames() const override { return {{Qt::DisplayRole, "display"}}; }

    void touch(int row) {
        ++m_generation;
        const QModelIndex idx = index(row, 0);
        emit dataChanged(idx, idx, {Qt::DisplayRole});
    }

    mutable qint64 reads = 0;

private:
    int m_count = 0;
    bool m_returnSpans = false;
    int m_generation = 0;
};

} // namespace qmltui::bench
