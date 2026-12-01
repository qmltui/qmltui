#pragma once

// Internal: asciicast v2 writer used by Runner::startRecording().

#include <QFile>
#include <QString>

#include <string>

namespace qmltui {

// Writes an asciicast v2 file: one JSON header line followed by one JSON event
// per line. Times are seconds since the recording started; the header carries
// no wall-clock timestamp so a scenario replayed on the virtual clock produces
// a byte-identical cast.
class CastRecorder {
public:
    bool open(const QString& path, int columns, int rows, const QString& title, QString* error,
              int maxIdleMs = 0);
    bool isOpen() const { return m_file.isOpen(); }
    QString path() const { return m_file.fileName(); }
    int maxIdleMs() const { return static_cast<int>(m_maxIdleMs); }

    void output(qint64 elapsedMs, const std::string& bytes);
    void marker(qint64 elapsedMs, const QString& label);
    void resize(qint64 elapsedMs, int columns, int rows);
    void close();

private:
    void event(qint64 elapsedMs, const char* code, const QString& data);

    QFile m_file;
    qint64 m_maxIdleMs = 0;
    qint64 m_lastRawMs = 0;
    qint64 m_emittedMs = 0;
};

} // namespace qmltui
