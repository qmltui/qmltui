#pragma once

// Internal: asciicast v2 writer and recording-session state used by Runner.

#include <QFile>
#include <QJsonObject>
#include <QString>

#include <string>

namespace qmltui {

// Writes an asciicast v2 file: one JSON header line followed by one JSON event
// per line. Owns pause/resume timestamp accounting, recorded viewport
// dimensions, and display path. The header carries no wall-clock timestamp so a
// scenario replayed on the virtual clock produces a byte-identical cast.
class CastRecorder {
public:
    bool open(const QString& path, const QString& displayPath, int columns, int rows,
              const QString& title, qint64 nowMs, QString* error, int maxIdleMs = 0);
    bool isOpen() const { return m_file.isOpen(); }
    bool isPaused() const { return m_paused; }
    const QString& displayPath() const { return m_displayPath; }

    qint64 elapsedMs(qint64 nowMs) const;
    void pause(qint64 nowMs);
    void resume(qint64 nowMs, int columns, int rows);
    void output(qint64 nowMs, const std::string& bytes);
    void marker(qint64 nowMs, const QString& label);
    void resize(qint64 nowMs, int columns, int rows);
    QJsonObject statusJson() const;
    void close();

private:
    void event(qint64 elapsedMs, const char* code, const QString& data);

    QFile m_file;
    QString m_displayPath;
    qint64 m_startMs = 0;
    qint64 m_pausedAtMs = 0;
    qint64 m_pausedAccumMs = 0;
    bool m_paused = false;
    int m_width = 0;
    int m_height = 0;
    qint64 m_maxIdleMs = 0;
    qint64 m_lastRawMs = 0;
    qint64 m_emittedMs = 0;
};

} // namespace qmltui
