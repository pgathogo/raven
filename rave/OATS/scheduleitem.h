#pragma once

#include <string>

#include <QTime>
#include <QDateTime>

#include "subjectobserver.h"
#include "../../../audio/audio.h"

namespace OATS{

    enum class ScheduleType{SONG, COMM, JINGLE, DROP, COMM_AUDIO, HOUR_HEADER, NEWS_BITE};
    enum class ItemStatus{WAITING, CUED, PLAYING, PLAYED, STOP, PAUSED, ERROR_01};
    enum class TransitionType{NONE=0, STOP, MIX, CUT, BACK, CENTER, EARLY, SYNCHRO, SKIP};
    enum class DBUpdateStatus{None, Ready, Done};
    enum class PlayerMode{Stop, Pause, Playing};

    class ScheduleItem : public Subject
    {
    public:
        ScheduleItem();
        ScheduleItem(const ScheduleItem& other);
        ScheduleItem& operator=(const ScheduleItem& other);
        ~ScheduleItem();

        int schedule_ref();
        int id() const;
        int index();
        void set_index(int);

        ItemStatus item_status();
        std::string play_channel() const;
        ScheduleType schedule_type();
        TransitionType transition_type();
        int hour();
        int booked_spots();

        QDate schedule_date();
        QDate play_date();
        QTime play_time();
        std::string comment();

        QTime schedule_time();
        QTime break_time();
        QTime play_start_time();
        // Planned start with its date (schedule_date + schedule_time from the scheduler).
        // Use this for ordering and late/early checks: a QTime alone wraps at midnight.
        QDateTime planned_start() const;
        void set_planned_start(QDateTime);
        int current_time();
        std::shared_ptr<AUDIO::Audio> audio();

        DBUpdateStatus db_update_status();

        void set_id(int);
        void set_schedule_ref(int);
        void set_item_status(ItemStatus);
        void set_play_channel(std::string);
        void set_schedule_type(std::string);
        void set_transition_type(TransitionType);
        void set_hour(int);
        void set_booked_spots(int);

        void set_schedule_date(QDate);
        void set_play_date(QDate);
        void set_play_time(QTime);
        void set_comment(std::string);

        void set_schedule_time(QTime);
        void set_break_time(QTime);
        void set_play_start_time(QTime);
        void set_current_time(int);
        void set_audio(std::shared_ptr<AUDIO::Audio>);

        void set_db_update_status(DBUpdateStatus);

        std::string item_status_text();
        std::string transition_type_text();
        QString db_update_status_toString();

        ScheduleType str_to_schedule_type(std::string);
        OATS::ItemStatus str_to_status(std::string);
        std::string status_to_str();
        QString schedule_type_to_str(ScheduleType);
        QString schedule_type_to_str();

        // Value stored in rave_schedule.schedule_item_type (Django SCHEDULE_TYPE).
        // Must round-trip with str_to_schedule_type().
        std::string schedule_type_to_db() const;

        // rave_schedule.auto_transition uses the Django TRANSITION codes:
        // 0 None, 1 Mix, 2 Cut, 3 Back, 4 Center, 5 Early, 6 Synchro, 7 Stop.
        // These differ from the TransitionType enum values, so always convert.
        static int transition_to_db(TransitionType);
        static TransitionType transition_from_db(int code, TransitionType fallback);

        void update_player_mode(PlayerMode);
        PlayerMode player_mode();

        void set_prev_item(ScheduleItem*);
        void set_next_item(ScheduleItem*);
        ScheduleItem* prev_item();
        ScheduleItem* next_item();



        friend QDebug operator<<(QDebug qd, ScheduleItem& si);

        bool operator==(const ScheduleItem& other) const {
            return (this->m_id == other.m_id);
        }

    private:
        int m_id{0};
        int m_schedule_ref{-1};
        int m_index{-1};
        ItemStatus m_item_status{ItemStatus::WAITING};
        std::string m_play_channel;
        ScheduleType m_schedule_type{ScheduleType::SONG};
        TransitionType m_transition_type{TransitionType::MIX};
        int m_hour{0};
        int m_booked_spots{0};

        // **
        QDate m_schedule_date;
        QDate m_play_date;
        QTime m_play_time;
        std::string m_comment;

        // **
        QTime m_schedule_time;    // Time from the scheduler - Sedric
        QTime m_break_time;       // Break time from traffik
        QTime m_play_start_time;  // Actual time the item was played
        QDateTime m_planned_start; // Planned start, with date (never recomputed)
        int m_current_time{0};    // Computed time in millisecs
        std::shared_ptr<AUDIO::Audio> m_audio;

        // **
        DBUpdateStatus m_db_update_status{DBUpdateStatus::None};
        PlayerMode m_player_mode{PlayerMode::Stop};

        ScheduleItem* m_prev_item{nullptr};
        ScheduleItem* m_next_item{nullptr};
    };

}
