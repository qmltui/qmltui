#pragma once

#include <QCoreApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <memory>
#include <type_traits>

#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>

namespace qmltui::testing {

// Registers the build-tree QmlTui QML import paths on a standalone test engine.
inline void addQmlTuiImportPath(QQmlEngine& engine) {
    const QString appDir = QCoreApplication::applicationDirPath();
    engine.addImportPath(appDir + QStringLiteral("/.."));
    engine.addImportPath(appDir + QStringLiteral("/../QmlTui"));
}

// Instantiates an inline QML snippet and casts the root object to T.
// When compilation or creation fails, populates errorOut (if non-null) and returns nullptr.
template <typename T = QObject>
inline std::unique_ptr<T> createFromQml(QQmlEngine& engine, const QByteArray& qml,
                                        QString* errorOut = nullptr, const QUrl& url = QUrl()) {
    QQmlComponent component(&engine);
    component.setData(qml, url);
    if (!component.isReady()) {
        if (errorOut) *errorOut = component.errorString();
        return nullptr;
    }
    std::unique_ptr<QObject> created(component.create());
    if (!created) {
        if (errorOut) *errorOut = component.errorString();
        return nullptr;
    }
    if constexpr (std::is_same_v<T, QObject>) {
        return created;
    } else {
        auto* typed = qobject_cast<T*>(created.get());
        if (!typed) {
            if (errorOut) {
                *errorOut = QStringLiteral("Root QML object has unexpected type %1")
                                .arg(QString::fromLatin1(created->metaObject()->className()));
            }
            return nullptr;
        }
        created.release();
        return std::unique_ptr<T>(typed);
    }
}

// Reads characters from row `row` across columns [startCol, startCol + count),
// skipping wide-character continuation cells. Negative count reads to the right edge.
inline QString cellSlice(const TextGridBuffer& buffer, int row, int startCol = 0, int count = -1) {
    if (row < 0 || row >= buffer.height()) return {};
    const int begin = (std::max)(0, startCol);
    const int end = count < 0 ? buffer.width() : (std::min)(buffer.width(), begin + count);
    QString out;
    out.reserve(end - begin);
    for (int x = begin; x < end; ++x) {
        const Cell& cell = buffer.cellAt(x, row);
        if (cell.continuation) continue;
        out +=
            cell.character().isEmpty() ? QStringLiteral(" ") : QString::fromUtf8(cell.character());
    }
    return out;
}

// Returns the full text of a TextGridBuffer with rows separated by '\n'.
inline QString bufferText(const TextGridBuffer& buffer) {
    QString out;
    out.reserve((buffer.width() + 1) * buffer.height());
    for (int y = 0; y < buffer.height(); ++y) {
        out += cellSlice(buffer, y);
        out += QLatin1Char('\n');
    }
    return out;
}

// Returns the full text of the engine's current committed frame, or empty if none.
inline QString frameText(TerminalEngine* engine) {
    if (!engine) return {};
    const auto frame = engine->currentFrame();
    return frame ? bufferText(*frame) : QString();
}

} // namespace qmltui::testing
