#include "CastRecorder_p.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace qmltui {

bool CastRecorder::open(const QString& path, const QString& displayPath, int columns, int rows,
                        const QString& title, qint64 nowMs, QString* error, int maxIdleMs) {
    close();
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("Cannot write cast %1: %2").arg(path, m_file.errorString());
        return false;
    }
    QJsonObject header{
        {QStringLiteral("version"), 2},
        {QStringLiteral("width"), columns},
        {QStringLiteral("height"), rows},
        {QStringLiteral("title"), title},
        {QStringLiteral("env"),
         QJsonObject{{QStringLiteral("TERM"), QStringLiteral("xterm-256color")},
                     {QStringLiteral("SHELL"), QStringLiteral("/bin/sh")}}},
        {QStringLiteral("theme"),
         QJsonObject{
             {QStringLiteral("fg"), QStringLiteral("#c9d1d9")},
             {QStringLiteral("bg"), QStringLiteral("#0d1117")},
             {QStringLiteral("palette"),
              QStringLiteral("#000000:#cd0000:#00cd00:#cdcd00:#0000ee:#cd00cd:#00cdcd:#e5e5e5:#"
                             "7f7f7f:#ff0000:#00ff00:#ffff00:#5c5cff:#ff00ff:#00ffff:#ffffff")}}}};
    const QByteArray headerBytes = QJsonDocument(header).toJson(QJsonDocument::Compact);
    if (m_file.write(headerBytes) != headerBytes.size() || m_file.write("\n") != 1) {
        if (error)
            *error =
                QStringLiteral("Cannot write cast header %1: %2").arg(path, m_file.errorString());
        m_file.close();
        return false;
    }
    m_displayPath = displayPath;
    m_startMs = nowMs;
    m_pausedAtMs = 0;
    m_pausedAccumMs = 0;
    m_paused = false;
    m_width = columns;
    m_height = rows;
    m_maxIdleMs = (std::max)(0, maxIdleMs);
    m_lastRawMs = 0;
    m_emittedMs = 0;
    return true;
}

qint64 CastRecorder::elapsedMs(qint64 nowMs) const {
    const qint64 effectiveNow = m_paused ? m_pausedAtMs : nowMs;
    return (std::max<qint64>)(0, effectiveNow - m_startMs - m_pausedAccumMs);
}

void CastRecorder::pause(qint64 nowMs) {
    if (!m_file.isOpen() || m_paused) return;
    m_pausedAtMs = nowMs;
    m_paused = true;
}

void CastRecorder::resume(qint64 nowMs, int columns, int rows) {
    if (!m_file.isOpen() || !m_paused) return;
    m_pausedAccumMs += (std::max<qint64>)(0, nowMs - m_pausedAtMs);
    m_pausedAtMs = 0;
    m_paused = false;
    if (columns > 0 && rows > 0 && (columns != m_width || rows != m_height)) {
        resize(nowMs, columns, rows);
    }
}

void CastRecorder::output(qint64 nowMs, const std::string& bytes) {
    event(elapsedMs(nowMs), "o",
          QString::fromUtf8(bytes.data(), static_cast<qsizetype>(bytes.size())));
}

void CastRecorder::marker(qint64 nowMs, const QString& label) {
    event(elapsedMs(nowMs), "m", label);
}

void CastRecorder::resize(qint64 nowMs, int columns, int rows) {
    m_width = columns;
    m_height = rows;
    event(elapsedMs(nowMs), "r", QStringLiteral("%1x%2").arg(columns).arg(rows));
}

QJsonObject CastRecorder::statusJson() const {
    if (!m_file.isOpen()) return {};
    QJsonObject state{{QStringLiteral("active"), true},
                      {QStringLiteral("paused"), m_paused},
                      {QStringLiteral("path"), m_displayPath}};
    if (m_maxIdleMs > 0) state.insert(QStringLiteral("maxIdleMs"), static_cast<int>(m_maxIdleMs));
    return state;
}

void CastRecorder::event(qint64 elapsedMs, const char* code, const QString& data) {
    if (!m_file.isOpen()) return;
    const qint64 rawMs = (std::max<qint64>)(0, elapsedMs);
    qint64 outMs = rawMs;
    if (m_maxIdleMs > 0) {
        const qint64 rawDelta = (std::max<qint64>)(0, rawMs - m_lastRawMs);
        m_lastRawMs = (std::max)(m_lastRawMs, rawMs);
        m_emittedMs += (std::min)(rawDelta, m_maxIdleMs);
        outMs = m_emittedMs;
    }
    const double seconds = static_cast<double>(outMs) / 1000.0;
    const QJsonArray line{seconds, QString::fromLatin1(code), data};
    const QByteArray lineBytes = QJsonDocument(line).toJson(QJsonDocument::Compact);
    if (m_file.write(lineBytes) != lineBytes.size() || m_file.write("\n") != 1) {
        m_file.close();
    }
}

void CastRecorder::close() {
    if (m_file.isOpen()) m_file.close();
    m_displayPath.clear();
    m_startMs = 0;
    m_pausedAtMs = 0;
    m_pausedAccumMs = 0;
    m_paused = false;
    m_width = 0;
    m_height = 0;
    m_maxIdleMs = 0;
    m_lastRawMs = 0;
    m_emittedMs = 0;
}

} // namespace qmltui
