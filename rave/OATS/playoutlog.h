#pragma once

// Playout log for unattended operation (review section 4).
//
// - One line per event:  <ISO-8601 local time with ms and offset> <LEVEL> <category> [<thread>] <text>
// - Daily files:  <dir>/oats_<station>_YYYY-MM-DD.log, rolled at local midnight and at
//   MAX_FILE_BYTES (..._2.log, ..._3.log). Files older than keep_days are deleted.
// - As-run CSV:   <dir>/asrun_<station>_YYYY-MM-DD.csv, one row per item and per spot.
//   This is the proof-of-play evidence and does not depend on the log level.
// - Every qDebug/qInfo/qWarning in the process is routed here (DEBUG is off by default).
// - Crash handlers (Windows): unhandled exceptions and std::terminate write a minidump
//   next to the log and a FATAL line.
// Thread-safe: may be called from any thread.

#include <QString>
#include <QStringList>

namespace OATS
{
    class PlayoutLog
    {
    public:
        enum class Level { Debug, Info, Warn, Error, Fatal };

        static constexpr qint64 MAX_FILE_BYTES = 50LL * 1024 * 1024;

        static void init(const QString& dir, const QString& station, int keep_days, bool debug_enabled);
        static void shutdown();

        static void write(Level level, const QString& category, const QString& text);
        static void debug(const QString& category, const QString& text) { write(Level::Debug, category, text); }
        static void info(const QString& category, const QString& text)  { write(Level::Info, category, text); }
        static void warn(const QString& category, const QString& text)  { write(Level::Warn, category, text); }
        static void error(const QString& category, const QString& text) { write(Level::Error, category, text); }

        // As-run row: kind (ITEM/SPOT), output, sched_id, booking_id, audio_id, planned,
        // start, end, played_ms, expected_ms, result, title, file. Values are CSV-quoted here.
        static void asrun(const QStringList& fields);

        static QString log_dir();

        static void install_crash_handlers();
        static QString write_minidump(const QString& reason);   // returns the dump path or ""
    };
}
