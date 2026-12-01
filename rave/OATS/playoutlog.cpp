#include "playoutlog.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <mutex>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QThread>
#include <QTextStream>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace
{
    QMutex g_mutex;
    QString g_dir;
    QString g_station{"station"};
    int g_keep_days = 60;
    bool g_debug = false;
    bool g_ready = false;

    QFile g_log;
    QDate g_log_date;
    int g_log_part = 1;

    QFile g_asrun;
    QDate g_asrun_date;

    QtMessageHandler g_previous_handler = nullptr;

    const char* level_name(OATS::PlayoutLog::Level level)
    {
        switch (level) {
        case OATS::PlayoutLog::Level::Debug: return "DEBUG";
        case OATS::PlayoutLog::Level::Info:  return "INFO ";
        case OATS::PlayoutLog::Level::Warn:  return "WARN ";
        case OATS::PlayoutLog::Level::Error: return "ERROR";
        case OATS::PlayoutLog::Level::Fatal: return "FATAL";
        }
        return "INFO ";
    }

    QString thread_name()
    {
        if (QCoreApplication::instance() != nullptr &&
            QThread::currentThread() == QCoreApplication::instance()->thread())
            return "main";
        return QString("t%1").arg(reinterpret_cast<quintptr>(QThread::currentThreadId()));
    }

    QString log_file_name(const QDate& d, int part)
    {
        QString name = QString("oats_%1_%2").arg(g_station, d.toString("yyyy-MM-dd"));
        if (part > 1)
            name += QString("_%1").arg(part);
        return QDir(g_dir).filePath(name + ".log");
    }

    void delete_old_files()
    {
        const QDateTime cutoff = QDateTime::currentDateTime().addDays(-g_keep_days);
        const QStringList patterns{"oats_*.log", "asrun_*.csv", "oats_*.dmp"};
        const auto files = QDir(g_dir).entryInfoList(patterns, QDir::Files);
        for (const QFileInfo& fi : files) {
            if (fi.lastModified() < cutoff)
                QFile::remove(fi.absoluteFilePath());
        }
    }

    // Caller holds g_mutex
    bool ensure_log_file()
    {
        const QDate today = QDate::currentDate();

        if (g_log.isOpen() && g_log_date == today && g_log.size() < OATS::PlayoutLog::MAX_FILE_BYTES)
            return true;

        if (g_log.isOpen())
            g_log.close();

        if (g_log_date != today) {
            g_log_date = today;
            g_log_part = 1;
            delete_old_files();
        }

        // Next part if this one is full (also after a restart on the same day)
        while (QFileInfo(log_file_name(g_log_date, g_log_part)).size() >= OATS::PlayoutLog::MAX_FILE_BYTES)
            ++g_log_part;

        g_log.setFileName(log_file_name(g_log_date, g_log_part));
        return g_log.open(QIODevice::Append | QIODevice::Text);
    }

    QString csv(const QString& v)
    {
        QString s = v;
        s.replace('"', "\"\"");
        s.replace('\n', ' ');
        s.replace('\r', ' ');
        return "\"" + s + "\"";
    }

    void message_handler(QtMsgType type, const QMessageLogContext&, const QString& msg)
    {
        using L = OATS::PlayoutLog::Level;
        L level = L::Debug;
        switch (type) {
        case QtDebugMsg:    level = L::Debug; break;
        case QtInfoMsg:     level = L::Info;  break;
        case QtWarningMsg:  level = L::Warn;  break;
        case QtCriticalMsg: level = L::Error; break;
        case QtFatalMsg:    level = L::Fatal; break;
        }
        OATS::PlayoutLog::write(level, "qt", msg);

        if (type == QtFatalMsg)
            OATS::PlayoutLog::write_minidump("qFatal");
    }

#ifdef Q_OS_WIN
    LONG WINAPI unhandled_exception_filter(EXCEPTION_POINTERS* info);
#endif
}

namespace OATS
{
    void PlayoutLog::init(const QString& dir, const QString& station, int keep_days, bool debug_enabled)
    {
        {
            QMutexLocker lock(&g_mutex);
            g_dir = dir;
            QString st = station.trimmed();
            st.replace(QRegularExpression("[^A-Za-z0-9_-]"), "_");
            g_station = st.isEmpty() ? QString("station") : st;
            g_keep_days = (std::max)(1, keep_days);
            g_debug = debug_enabled;
            QDir().mkpath(g_dir);
            g_log_date = QDate();
            g_ready = true;
        }

        g_previous_handler = qInstallMessageHandler(message_handler);
    }

    void PlayoutLog::shutdown()
    {
        qInstallMessageHandler(g_previous_handler);

        QMutexLocker lock(&g_mutex);
        if (g_log.isOpen())
            g_log.close();
        if (g_asrun.isOpen())
            g_asrun.close();
        g_ready = false;
    }

    void PlayoutLog::write(Level level, const QString& category, const QString& text)
    {
        if (level == Level::Debug && !g_debug)
            return;

        const QDateTime now = QDateTime::currentDateTime();
        const QString line = QString("%1 %2 %3 [%4] %5\n")
                                 .arg(now.toOffsetFromUtc(now.offsetFromUtc()).toString(Qt::ISODateWithMs))
                                 .arg(level_name(level))
                                 .arg(category.leftJustified(13))
                                 .arg(thread_name())
                                 .arg(QString(text).replace('\n', ' '));

        // Crash paths must not wait forever on a lock the crashed thread may hold
        if (level == Level::Fatal) {
            if (!g_mutex.tryLock(500)) {
                fputs(line.toLocal8Bit().constData(), stderr);
                return;
            }
        } else {
            g_mutex.lock();
        }
        std::unique_lock<QMutex> lock(g_mutex, std::adopt_lock);

        if (!g_ready || !ensure_log_file()) {
            fputs(line.toLocal8Bit().constData(), stderr);
            return;
        }

        g_log.write(line.toUtf8());
        // Volume is low (about one line a second), so flushing every line costs little
        // and nothing is lost if the process dies.
        g_log.flush();
    }

    void PlayoutLog::asrun(const QStringList& fields)
    {
        QMutexLocker lock(&g_mutex);
        if (!g_ready)
            return;

        const QDate today = QDate::currentDate();
        if (!g_asrun.isOpen() || g_asrun_date != today) {
            if (g_asrun.isOpen())
                g_asrun.close();
            g_asrun_date = today;
            g_asrun.setFileName(QDir(g_dir).filePath(
                QString("asrun_%1_%2.csv").arg(g_station, today.toString("yyyy-MM-dd"))));
            const bool is_new = !g_asrun.exists();
            if (!g_asrun.open(QIODevice::Append | QIODevice::Text))
                return;
            if (is_new)
                g_asrun.write("logged_at,kind,output,sched_id,booking_id,audio_id,planned,start,end,"
                              "played_ms,expected_ms,result,title,file\n");
        }

        QStringList row;
        row << csv(QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
        for (const QString& f : fields)
            row << csv(f);
        g_asrun.write((row.join(',') + "\n").toUtf8());
        g_asrun.flush();
    }

    QString PlayoutLog::log_dir()
    {
        QMutexLocker lock(&g_mutex);
        return g_dir;
    }

    QString PlayoutLog::write_minidump(const QString& reason)
    {
#ifdef Q_OS_WIN
        // No lock here: this runs on crash paths (g_dir/g_station are only set at init)
        const QString path = QDir(g_dir).filePath(
            QString("oats_%1_%2.dmp").arg(g_station, QDateTime::currentDateTime().toString("yyyy-MM-dd_HHmmss")));

        HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return "";

        const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                                          MiniDumpWithThreadInfo, nullptr, nullptr, nullptr);
        CloseHandle(file);

        if (ok) {
            write(Level::Fatal, "oats.health", QString("MINIDUMP_WRITTEN reason=%1 path=\"%2\"").arg(reason, path));
            return path;
        }
        return "";
#else
        Q_UNUSED(reason);
        return "";
#endif
    }

    void PlayoutLog::install_crash_handlers()
    {
        std::set_terminate([]() {
            write(Level::Fatal, "oats.health", "TERMINATE std::terminate called (unhandled C++ exception)");
            write_minidump("terminate");
            std::abort();
        });

#ifdef Q_OS_WIN
        SetUnhandledExceptionFilter(unhandled_exception_filter);
#endif
    }
}

#ifdef Q_OS_WIN
namespace
{
    LONG WINAPI unhandled_exception_filter(EXCEPTION_POINTERS* info)
    {
        const QString path = QDir(g_dir).filePath(
            QString("oats_%1_%2.dmp").arg(g_station, QDateTime::currentDateTime().toString("yyyy-MM-dd_HHmmss")));

        OATS::PlayoutLog::write(OATS::PlayoutLog::Level::Fatal, "oats.health",
                                QString("UNHANDLED_EXCEPTION code=0x%1 address=0x%2 dump=\"%3\"")
                                    .arg(info->ExceptionRecord->ExceptionCode, 8, 16, QChar('0'))
                                    .arg(reinterpret_cast<quintptr>(info->ExceptionRecord->ExceptionAddress), 0, 16)
                                    .arg(path));

        HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION mei;
            mei.ThreadId = GetCurrentThreadId();
            mei.ExceptionPointers = info;
            mei.ClientPointers = FALSE;
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                              MiniDumpWithThreadInfo, &mei, nullptr, nullptr);
            CloseHandle(file);
        }

        return EXCEPTION_EXECUTE_HANDLER;   // let the process end (a watchdog restarts it)
    }
}
#endif
