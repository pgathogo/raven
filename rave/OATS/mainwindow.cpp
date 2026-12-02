#include <map>
#include <chrono>
#include <thread>
#include <cassert>

#include <math.h>
#include <algorithm>
#include <concepts>
#include <iostream>
#include <sstream>
#include <format>
#include <set>

#include <QVBoxLayout>
#include <QPushButton>
#include <QTime>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QDebug>
#include <QStandardItemModel>
#include <QSplitter>
#include <QStandardItem>
#include <QList>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QVariant>
#include <QButtonGroup>
#include <QString>
#include <QFileInfo>
#include <QGraphicsDropShadowEffect>

#include "mainwindow.h"
#include "./ui_mainwindow.h"

#include "../framework/entitydatamodel.h"
#include "../framework/baseentity.h"
#include "../framework/ravenexception.h"
#include "../framework/tree.h"
#include "../framework/treeviewmodel.h"
#include "../framework/databasemanager.h"
#include "../framework/Logger.h"

#include "../audio/audiolibrary.h"
#include "../audio/audiotrackviewer.h"
#include "../audio/audio.h"
#include "../audio/artist.h"
#include "../audio/audiotrackitem.h"
#include "../audio/audiolibitem.h"
#include "../audio/trackpickerdialog.h"
#include "../audio/trackbrowser.h"
#include "../audio/audiocachemanager.h"
#include "../audio/audiocachequeuethread.h"
#include "../audio/cacheupdaterthread.h"
#include "../audio/audiocache.h"
#include "../audio/editor/audioplayer.h"
#include "../audio/audiofile.h"
#include "../audio/audiometer.h"

#include "../data/commercialviewer.h"


//#include "timeanalyzerwidget.h"
#include "schedule.h"
#include "timeanalyzertextwidget.h"
#include "datetimewidget.h"
#include "playlistcontrolwidget.h"
#include "scheduleitem.h"
#include "schedulegriditem.h"
#include "outputpanel.h"
#include "playmodepanel.h"
#include "trackinfo.h"
#include "jinglegrid.h"
#include "cartpanel.h"

#include "PanelTheme.h"
#include "ClockPanel.h"
#include "MusicStatsPanel.h"
#include "NowPlayingPanel.h"
#include "playoutlog.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#endif


int MainWindow::s_sched_ref{0};
std::string MainWindow::s_channel{"A"};

const QString class_name = "MainWindow";

namespace {
    // Value of one column of the current row of a raw query result ("" if absent/NULL).
    std::string row_value(BaseDataProvider* provider, const std::string& column)
    {
        auto it_begin = provider->cache()->currentElement()->begin();
        auto it_end = provider->cache()->currentElement()->end();
        for (; it_begin != it_end; ++it_begin) {
            if ((*it_begin).first == column)
                return (*it_begin).second;
        }
        return "";
    }
}

using namespace std::chrono_literals;

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_dtw{nullptr}
    , m_outputA{nullptr}
    , m_outputB{nullptr}
    , m_stats{nullptr}
{
    ui->setupUi(this);

    m_current_cued_item = CurrentCuedItem();
    m_current_playing_item = CurrentPlayItem();

    // First load any cached audio data
    m_audio_cache_manager = std::make_shared<AUDIO::AudioCacheManager<SQLiteDatabaseManager>>(CACHE_DB_SQLITE, AUDIO_CACHE_LOCATION);
    auto rec_count = m_audio_cache_manager->load_cached_audio();

    m_queue_mutex = std::make_shared<QMutex>();

    auto thread1 =  std::make_unique<AUDIO::AudioCacheQueueThread<SQLiteDatabaseManager>>(m_audio_cache_manager, m_queue_mutex, this);
    auto thread2 =  std::make_unique<AUDIO::AudioCacheQueueThread<SQLiteDatabaseManager>>(m_audio_cache_manager, m_queue_mutex, this);
    auto thread3 =  std::make_unique<AUDIO::AudioCacheQueueThread<SQLiteDatabaseManager>>(m_audio_cache_manager, m_queue_mutex, this);
    auto thread4 =  std::make_unique<AUDIO::AudioCacheQueueThread<SQLiteDatabaseManager>>(m_audio_cache_manager, m_queue_mutex, this);

    m_cache_queue_threads.push_back(std::move(thread1));
    m_cache_queue_threads.push_back(std::move(thread2));
    m_cache_queue_threads.push_back(std::move(thread3));
    m_cache_queue_threads.push_back(std::move(thread4));

    m_cache_updater = std::make_unique<AUDIO::CacheUpdaterThread<SQLiteDatabaseManager>>(m_audio_cache_manager, m_queue_mutex, this);

    m_cache_updater_timer = std::make_unique<QTimer>(this);
    connect(m_cache_updater_timer.get(), &QTimer::timeout, this, &MainWindow::persist_cache);
    auto five_seconds = 5000ms;

    // **** m_cache_updater_timer->start(five_seconds);
    // Load data from DB
    //load_schedule_bydate(QDate::currentDate());

    log_info("Loading schedule...");

    // Load the last HISTORY_HOURS too, so played items can be scrolled back to.
    // Uses that hour's own date: started at 00:30 this begins yesterday.
    QDateTime prev_dtime = QDateTime::currentDateTime().addSecs(-HISTORY_HOURS * 3600);

    load_schedule(prev_dtime.date(), prev_dtime.time().hour());

    log_info("Set up playout widgets...");

    set_playout_widgets();

    log_info("Compute schedule timings...");

    if (m_current_playing_item.item == nullptr){
        log_info(" ** NULL WHY **");
        compute_schedule_time();
    }

    log_info("Setup timers...");

    setup_timers();

    ui->swMain->setCurrentIndex(0);

    connect(m_now_play_widget, &NowPlayingPanel::goCurrentClicked, this, &MainWindow::on_go_current);
    connect(m_now_play_widget, &NowPlayingPanel::keep_current, this, &MainWindow::keep_current);

    connect(m_dtw.get(), &OATS::DateTimeWidget::time_updated, this, &MainWindow::time_updated);

    connect(m_jingle_grid.get(), &OATS::JingleGrid::play_jingle, this, &MainWindow::play_jingle);
    connect(m_jingle_grid.get(), &OATS::JingleGrid::stop_all_jingles, this, &MainWindow::stop_all_jingles);


    connect(ui->btnHome, &QPushButton::clicked, this,
            [&](){ ui->swMain->setCurrentIndex(0);
            m_control_page = ControlPage::Home;
        });

    //"background:transparent; color:#22d3ee; font-size:14px; font-weight:bold;"
    // ui->btnHome->setIcon(QIcon(":/images/icons/home03.png"));
    // ui->btnHome->setIconSize(QSize(100,40));

    connect(ui->btnComm, &QPushButton::clicked, this,
            [&](){
                ui->swMain->setCurrentIndex(1);
                m_control_page = ControlPage::Commercial;
                show_next_break_commercial();
               });

//    connect(ui->btnSegue, &QPushButton::clicked, this, [&](){ ui->swMain->setCurrentIndex(2); m_control_page = ControlPage::Segue; });
    connect(ui->btnCarts, &QPushButton::clicked, this,
            [&](){ui->swMain->setCurrentIndex(3);
            m_control_page = ControlPage::Cart;
            });

    connect(ui->btnJingles, &QPushButton::clicked, this,
             [&](){ui->swMain->setCurrentIndex(4); m_control_page = ControlPage::Jingle;
             });

    connect(ui->btnTrackInfo, &QPushButton::clicked, this,
            [&](){ui->swMain->setCurrentIndex(5);
            m_control_page = ControlPage::TrackInfo;
         });

    connect(ui->btnLoad, &QPushButton::clicked, this,
            [&](){ui->swMain->setCurrentIndex(7);
            m_control_page = ControlPage::Load;
         });

    m_control_buttons_group = std::make_unique<QButtonGroup>();

    m_control_buttons_group->addButton(ui->btnHome);
    m_control_buttons_group->addButton(ui->btnComm);
    m_control_buttons_group->addButton(ui->btnCarts);
    m_control_buttons_group->addButton(ui->btnJingles);
    m_control_buttons_group->addButton(ui->btnTrackInfo);
    m_control_buttons_group->addButton(ui->btnLoad);

    connect(ui->btnExit, &QPushButton::clicked, this, &MainWindow::close_window);

    // ui->btnExit->setIcon(QIcon(":/images/icons/exit01.png"));
    // ui->btnExit->setIconSize(QSize(100,40));

    ui->btnExit->setStyleSheet(
        "QPushButton {background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #555D64 , stop:1 #374148 );"
        "border-radius: 20px;"
        "border-style: inset;"
        "border-bottom-width: 1px;"
        "border-radius: 3px;"
        "border-bottom-color:#374148;"
        "color:#FFFFFF;"
        "font-weight:bold;}"
        "QPushButton:hover{background-color:#555D64;border:none; }"
        "QPushButton:pressed{background-color:#555D64; border:none;}"
        );

        //"QPushButton:hover:!pressed{background-color:#808080;}"

    connect(ui->btnPrint1, &QPushButton::clicked, this, [&](){m_audio_cache_manager->print_queue();});
    connect(ui->btnPrint2, &QPushButton::clicked, this, [&](){m_audio_cache_manager->print_cache();});
    connect(ui->btnPrint3, &QPushButton::clicked, this, [&](){m_audio_cache_manager->cache_audio();});
    connect(ui->btnClearQue, &QPushButton::clicked, this, [&](){m_audio_cache_manager->clear_queue();});
    connect(ui->btnClearCache, &QPushButton::clicked, this, [&](){m_audio_cache_manager->clear_cache();});

    connect(ui->btnBreaks, &QPushButton::clicked, this, &MainWindow::print_comm_breaks);
    connect(ui->btnPrintSchedule, &QPushButton::clicked, this, &MainWindow::print_schedule);

//    connect(ui->btnPrintCache, &QPushButton::clicked, this, [&](){m_audio_cache_manager->print_cache();});
    // Audio Library Page
//    connect(ui->btnSearch, &QPushButton::clicked, this, &MainWindow::search_audio);

    m_track_browser = std::make_unique<AUDIO::TrackBrowser>();
    ui->vlTrackBrowser->addWidget(m_track_browser.get());

    m_cart_panel = std::make_unique<OATS::CartPanel>();
    ui->vlCart->addWidget(m_cart_panel.get());

    // qInfo() << "Start timers...";
    // start_timers();

    // One player (one BASS stream) per output: starting B no longer cuts A (review P0-4)
    setup_output_player(m_audio_player, "A");
    setup_output_player(m_audio_player_b, "B");

    m_silence_timer = std::make_unique<QTimer>(this);
    connect(m_silence_timer.get(), &QTimer::timeout, this, &MainWindow::check_silence);
    m_silence_timer->start(SILENCE_POLL_MS);

    m_started_ms = QDateTime::currentMSecsSinceEpoch();
    m_heartbeat_timer = std::make_unique<QTimer>(this);
    connect(m_heartbeat_timer.get(), &QTimer::timeout, this, &MainWindow::heartbeat);
    m_heartbeat_timer->start(HEARTBEAT_SECS * 1000);

    log_info(QString("AUDIO_INIT bass_version=%1 outputs=A,B,C(jingles) loop=off")
                 .arg(QString::number(BASS_GetVersion(), 16)));

    m_jingle_player = std::make_unique<AUDIO::AudioPlayer>();
    m_jingle_player->set_loop(false);
    connect(m_jingle_player.get(), &AUDIO::AudioPlayer::end_of_play, this, &MainWindow::jingle_end_of_play);
    connect(this, &MainWindow::output_C_stopped, m_jingle_grid.get(), &OATS::JingleGrid::stop_play);

    m_current_jingle_item = std::make_unique<OATS::ScheduleItem>();
    //test_concept();

    log_info("style page controls...");

    style_page_controls();
    style_footer_buttons();

    log_info("Calculate time statistics...");

    calculate_time_stats();

    log_info("Time stats done.");

    m_updatedb_mutex = std::make_shared<QMutex>();

    m_audio_meter = std::make_shared<AUDIO::AudioMeter>(m_audio_player);
    m_audio_meter->set_tick_color(QColor("#0479B0"));

    //ui->hlAudioMeter->addWidget(m_audio_meter.get());

    //QLabel* top_label = new QLabel("This is a TOP Label");
    ui->hlTop->addWidget(m_audio_meter.get());

    ui->wigRight->setStyleSheet(PanelTheme::cardStyle("QWidget#wigRight", "#2f9bd6"));


    /*
    QLabel* home_image = new QLabel(this);
    home_image->setAlignment(Qt::AlignCenter);
    QPixmap pm;
    QString filename = "home.png";
    if (pm.load(filename))
    {
        pm.scaled(home_image->size(), Qt::KeepAspectRatio);
        home_image->setPixmap(pm);
    }
    ui->hlTitle->addWidget(home_image);
    */

    ui->lblClient->setText("Player One");

    ui->lblClient->setStyleSheet( "QLabel {"
                                 "  color: #00FFFF;"        // Neon Cyan
                                 "  font-family: 'Arial';"
                                 "  font-weight: bold;"
                                 "  font-size: 32px;"
                                 "  background: transparent;"
                                 "}" );
    QGraphicsDropShadowEffect* glow_effect= new QGraphicsDropShadowEffect(this);
    glow_effect->setBlurRadius(15);
    glow_effect->setOffset(0, 0);
    glow_effect->setColor(QColor(0, 255,255,200));

    ui->lblClient->setGraphicsEffect(glow_effect);

    setStyleSheet("QMainWindow{background-color: #222222;}");

    setWindowTitle("Raven - OATS");

    m_current_hour = QTime::currentTime().hour();

    log_info("Starting timers...");

    start_timers();

    QString load_msg = QString("OATS started. Date: %1 - Time: %2")
                           .arg(QDate::currentDate().toString("dd-MM-yyyy"))
                           .arg(QTime::currentTime().toString("hh:mm"));
    log_info(load_msg);

    //QMainWindow::showFullScreen();
}


MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::uncheck_others(QString object_name)
{
}

void MainWindow::style_page_controls()
{
   //"QPushButton[objectName^='btnHome']{background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #555D64 , stop:1 #374148 );"

    QString btn_style(R"(
        QPushButton {
           background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #555D64 , stop:1 #374148 );
           border-radius: 20px;
           border-style: outset;
           border-bottom-width: 1px;
           border-bottom-color:#374148;
           border-radius: 3px;
           color:#FFFFFF;
           font-weight:bold;
           text-align: bottom;
       }
       QPushButton:hover {
           background-color:#555D64;
           border-width: 1px;
           border-color: #0479B0;
        }
       QPushButton:pressed {
           background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #555D64 , stop:1 #555D64 );
           border-radius: 20px;
           border-style: outset;
           border-bottom-width: 1px;
           border-radius: 3px;
           color:#FFFFFF;
          font-weight:bold;
        }
       QPushButton:checked {
           background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #454500 , stop:1 #777700 );
           border-radius: 20px;
           border-style: outset;
           border-bottom-width: 1px;
           border-radius: 3px;
           color:#FFFFFF;
           font-weight:bold;
        }
        )");

    ui->btnHome->setStyleSheet(btn_style);
    ui->btnComm->setStyleSheet(btn_style);
    ui->btnCarts->setStyleSheet(btn_style);
    ui->btnJingles->setStyleSheet(btn_style);
    ui->btnTrackInfo->setStyleSheet(btn_style);
    ui->btnLoad->setStyleSheet(btn_style);

    ui->btnHome->setCheckable(true);
    ui->btnComm->setCheckable(true);
    ui->btnCarts->setCheckable(true);
    ui->btnJingles->setCheckable(true);
    ui->btnTrackInfo->setCheckable(true);
    ui->btnLoad->setCheckable(true);
}

void MainWindow::style_footer_buttons()
{
    QString btn_style(
        "QPushButton {background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #4F565D, stop:0.5 #353A3F stop:1 #181B1D );"
        "border-radius: 20px;"
        "border-style: outset;"
        "border-bottom-width: 1px;"
        "border-bottom-color:#374148;"
        "border-radius: 3px;"
        "height: 35px;"
        "color:#FFFFFF;"
       "font-weight:normal;}"

        "QPushButton:hover{"
            "background-color:#555D64; "
            "border-width:1px;"
            "border-color:#0479B0;"
            " }"

       "QPushButton:pressed {"
        "background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #555D64 , stop:1 #555D64 );"
        "border-radius: 20px;"
        "border-style: outset;"
        "border-bottom-width: 1px;"
        "border-radius: 3px;"
        "border-color:#0479B0;"
        "color:#FFFFFF;"
       "font-weight:normal;}"

        );

    ui->btnPrint1->setStyleSheet(btn_style);
    ui->btnPrint2->setStyleSheet(btn_style);
    ui->btnPrint3->setStyleSheet(btn_style);
    ui->btnClearQue->setStyleSheet(btn_style);
    ui->btnClearCache->setStyleSheet(btn_style);
    ui->btnBreaks->setStyleSheet(btn_style);
}

void MainWindow::wheelEvent(QWheelEvent* event)
{
    QRect rect = ui->vlPlaylist->contentsRect();
    QPointF pos = event->position();

    if( pos.x() >= rect.topLeft().x()+5 &&
        pos.x() < rect.bottomRight().x()-5 &&
        pos.y() > rect.topLeft().y() &&
        pos.y() <= rect.bottomRight().y()  )
    {
        QPoint degree = event->angleDelta() / 8;
        QPoint step = degree/15;

        ui->gridScroll->setValue(ui->gridScroll->value() + step.y());
    }

}

void MainWindow::test_concept()
{
    std::vector ints{1, 2, 3,4,4,3,6,7};
    std::cout << Average(ints);
}


void MainWindow::setup_timers()
{        
    m_slow_flash_timer = std::make_unique<QTimer>(this);
    connect(m_slow_flash_timer.get(), &QTimer::timeout, this, &MainWindow::slow_flash);

    m_fast_flash_timer = std::make_unique<QTimer>(this);
    connect(m_fast_flash_timer.get(), &QTimer::timeout, this, &MainWindow::fast_flash);

    m_countdown_timer = std::make_unique<QTimer>(this);
    connect(m_countdown_timer.get(), &QTimer::timeout, this, &MainWindow::count_down);

    m_main_player_timer = std::make_unique<QTimer>(this);
    connect(m_main_player_timer.get(), &QTimer::timeout, this, &MainWindow::status_timer);

    m_time_stats_timer = std::make_unique<QTimer>(this);
    connect(m_time_stats_timer.get(), &QTimer::timeout, this, &MainWindow::on_calc_time_stats);

    m_comm_playtime_db_update = std::make_unique<QTimer>(this);
    connect(m_comm_playtime_db_update.get(), &QTimer::timeout, this, &MainWindow::db_update_comm_break_play_status);

    m_audio_playtime_db_update = std::make_unique<QTimer>(this);
    connect(m_audio_playtime_db_update.get(), &QTimer::timeout, this, &MainWindow::update_item_status);

}

void MainWindow::start_timers()
{
    auto SLOW_FLASH_INTERVAL = 400ms;
    auto FAST_FLASH_INTERVAL = 250ms;
    auto MAIN_TIMER_INTERVAL = 25ms;
    auto COUNT_DOWN_INTERVAL = 50ms;
    auto TIME_STATS_INTERVAL = 3000ms;

    auto COMM_PLAYTIME_UPDATE_INTERVAL = 5s;
    auto AUDIO_PLAYTIME_UPDATE_INTERVAL = 6s;

    m_slow_flash_timer->start(SLOW_FLASH_INTERVAL);
    m_fast_flash_timer->start(FAST_FLASH_INTERVAL);
    m_countdown_timer->start(COUNT_DOWN_INTERVAL);
    m_main_player_timer->start(MAIN_TIMER_INTERVAL);
    m_time_stats_timer->start(TIME_STATS_INTERVAL);

    m_comm_playtime_db_update->start(COMM_PLAYTIME_UPDATE_INTERVAL);
    m_audio_playtime_db_update->start(AUDIO_PLAYTIME_UPDATE_INTERVAL);

}

void MainWindow::set_playout_widgets()
{
    ui->vlHeader->setSpacing(5);

    set_datetime_widget();
    set_time_analytics_widget();
    make_play_mode_panel();
    make_output_panel();
    make_comm_viewer_widget();
    make_track_info_widget();
    make_jingle_grid_widget();

    scrollbar_style();
    // Make test panel
    //make_test_panel();
}

void MainWindow::close_win()
{
    close();
}

void MainWindow::set_datetime_widget()
{
    /*
    QWidget* datetime_frame = new QWidget(this);
    setStyleSheet(
        " QWidget{background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #4A5E72 , stop:1 #34424F );"
        "border-radius: 20px;"
        "border-style: outset;"
        "border-bottom-width: 1px;"
        "border-radius: 3px;}"
        );
    datetime_frame->setMinimumHeight(100);

    m_dtw = std::make_unique<OATS::DateTimeWidget>();
    auto curr_time = QTime::currentTime();
    m_dtw->set_time(curr_time);

    auto* hlDatetime = new QHBoxLayout;
    hldatetime->addWidget(m_dtw);

    datetime_frame->setLayout(hlDatetime);

    datetime_frame->addWidget(m_dtw.get());
    ui->hlTestLay->addWidget(datetime_frame);
    m_dtw->start_timer(100);
   */

    auto* clock = new ClockPanel;
    ui->vlHeader->addWidget(clock);


    /*
    m_onair_label = std::make_unique<QLabel>("On-Air");
    m_onair_label->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
    QPixmap onair(":/images/icons/OnAir1.png");
    m_onair_label->setPixmap(onair);
    ui->test_frame_layout->addWidget(m_onair_label.get());
   */

}

void MainWindow::set_time_analytics_widget()
{
    m_stats = new MusicStatsPanel;
    ui->vlHeader->addWidget(m_stats);

    //m_tta_widget = std::make_unique<OATS::TimeAnalyzerTextWidget>();
    //ui->hlHeader->addWidget(m_tta_widget.get());

    /*
    auto m_taw = std::make_unique<TimeAnalyzerWidget>();
    std::map<QString, float> time_slots;

    time_slots["music_remain"] = 0.1;
    time_slots["time_remain"] = 0.1;
    time_slots["talk_time"] = 0.1;

    m_taw->set_time_bar(time_slots);
    ui->hlTimeAnalytics->addWidget(m_taw.get());
   */




}

void MainWindow::draw_horizontal_line()
{
    /*
    QFrame* hline = new QFrame();
    //hline->setGeometry(QRect(320, 150, 118, 3));
    hline->setFrameShape(QFrame::HLine);
    hline->setFrameShadow(QFrame::Sunken);
   */
}

void MainWindow::set_playlist_control_widget()
{
    /*
    m_pcw = std::make_unique<OATS::PlayListControlWidget>();
    connect(m_pcw.get(), &OATS::PlayListControlWidget::go_current, this, &MainWindow::go_current);

    QString style(
            "background-color:#00A36C;"
            "color: #FFFFFF;"
            "font:bold;"
        );

    m_pcw->setStyleSheet(style);

    //ui->hlPlayMode->addWidget(m_pcw.get());
  */
}

void MainWindow::compute_schedule_time()
{
    if (m_current_playing_item.item == nullptr)
        return;

    if (m_current_playing_item.item->audio() == nullptr)
        return;

    int time_counter = m_current_playing_item.item->audio()->playable_duration();

    m_current_playing_item.item->set_current_time(time_counter);
    m_current_playing_item.item->notify();

    for (int i=m_current_playing_item.schedule_index+1; i < static_cast<int>(m_schedule_items.size()); ++i){
        auto si = schedule_item(i);
        if (si == nullptr || si->audio() == nullptr)
            continue;
        time_counter = time_counter + si->audio()->playable_duration();
        si->set_current_time(time_counter);
    }
}

void MainWindow::load_schedule_bydate(QDate date)
{
    build_hour_headers(date, 0);

    fetch_schedule_bydate(date);

    fetch_commercials_bydate(date);

    remove_empty_commercial_breaks();

    build_master_schedule();

}

void MainWindow::build_hour_headers(QDate date, int hr)
{
    log_info("Building schedule headers...");

    QDateTime current_dtime(date, QTime(hr, 0, 0));

    int hour = 1;
    while (hour < HOURS_IN_A_DAY)
    {
        auto header = std::make_unique<OATS::ScheduleItem>();

        set_header_item(header.get(), current_dtime.time().hour(), current_dtime.date());
        m_schedule_items.push_back(std::move(header));

        current_dtime = current_dtime.addSecs(3600);
        ++hour;

    }

}


void MainWindow::fetch_schedule_bydate(QDate date)
{
    assert(m_day_schedule_items.size() == HOURS_IN_A_DAY-1);

    std::stringstream sql;

    sql << " SELECT a.id, a.schedule_date, a.schedule_hour, a.schedule_time, "
        << " a.auto_transition, a.play_date, a.play_time, "
        << " a.schedule_item_type, a.comment, a.booked_spots, "
        << " a.audio_id, b.title, b.filepath, b.duration, b.intro_marker, b.end_marker, b.file_extension,"
        << " b.audio_type, c.id AS artist_id, c.fullname "
        << " FROM rave_schedule a  "
        << " left outer join rave_audio b on a.audio_id = b.id "
        << " left outer join rave_artist c on b.artist_id = c.id ";

    std::string date_filter = std::format(" WHERE a.schedule_date ='{}'",date.toString("yyyy/MM/dd").toStdString());
    std::string order_by    = " ORDER BY a.schedule_hour, a.schedule_time, a.id ";

    sql << date_filter <<  order_by;
    EntityDataModel edm;
    try {
        edm.readRaw(sql.str());
    } catch (DatabaseException& de) {
        log_error(QString("DB_ERROR fetch_schedule_bydate: %1").arg(stoq(de.errorMessage())));
        return;
    }

    auto provider = edm.getDBManager()->provider();

    if (provider->cacheSize() == 0)
        return;

    provider->cache()->first();
    do{

        auto schedule_item = std::make_shared<OATS::ScheduleItem>();
        set_schedule_fields(provider, schedule_item.get());

        m_day_schedule_items[schedule_item->hour()].push_back(schedule_item);

        provider->cache()->next();

    } while(!provider->cache()->isLast());

}

void MainWindow::remove_empty_commercial_breaks()
{
    std::vector<int> s_ids;
    for(auto& [key, value]: m_comm_breaks){
        s_ids.push_back(key);
    }

    auto schedule_not_found = [&](std::shared_ptr<OATS::ScheduleItem> s_item){
        if (s_item->schedule_type() == OATS::ScheduleType::COMM){
            return (std::find(s_ids.begin(), s_ids.end(), s_item->id()) == s_ids.end()) ? true : false;
        }
        return false;
    };

    for(auto& [hour, schedule_items]: m_day_schedule_items) {
        auto deleted_breaks = std::erase_if(schedule_items, schedule_not_found);
    }

}


void MainWindow::build_master_schedule()
{
    for (int hr=0; hr <= HOURS_IN_A_DAY; ++hr)
    {
        for(auto& schedule: m_day_schedule_items[hr]){
            m_master_schedule.push_back(std::move(schedule));
        }
    }
}


void MainWindow::load_schedule(QDate date, int hr)
{
//    fetch_cached_data(hr);

#ifdef DB_SCHEDULE
    fetch_data_from_db(date, hr);
#endif

#ifdef TEMP_SCHEDULE
    fetch_temp_data(hr);
#endif

    log_info("Make playlist grid...");

    make_playlist_grid();

    log_info("Playlist grid done.");

    set_current_play_item();

    connect(ui->gridScroll, &QScrollBar::valueChanged, this, &MainWindow::scroll_changed);

    go_to_current_hour();

   log_info("Loading schedule...done.");

}

void MainWindow::fill_schedule_headers(QDate date)
{
    for(int hr=0; hr <= HOURS_IN_A_DAY-1; ++hr){
        auto header_item = std::make_unique<OATS::ScheduleItem>();
        set_header_item(header_item.get(), hr, date);
        m_schedule_items.push_back(std::move(header_item));
    }
}

namespace {
    // (date_col, hour_col) in [from, to). from and to must be hour aligned.
    std::string window_filter(const std::string& date_col, const std::string& hour_col,
                              const QDateTime& from, const QDateTime& to)
    {
        return std::format(" ({0}, {1}) >= (DATE '{2}', {3}) AND ({0}, {1}) < (DATE '{4}', {5}) ",
                           date_col, hour_col,
                           from.date().toString("yyyy-MM-dd").toStdString(), from.time().hour(),
                           to.date().toString("yyyy-MM-dd").toStdString(), to.time().hour());
    }

    QDateTime hour_key(const QDate& d, int hour)
    {
        return QDateTime(d, QTime(std::clamp(hour, 0, 23), 0, 0));
    }

    QString dt_str(const QDateTime& dt)
    {
        return dt.toString("yyyy-MM-dd HH:mm:ss");
    }
}

// Start-up and manual reload entry point: loads INITIAL_LOAD_HOURS from (date, hr).
void MainWindow::fetch_data_from_db(QDate date, int hr)
{
    const QDateTime from = hour_key(date, hr);
    load_window(from, from.addSecs(INITIAL_LOAD_HOURS * 3600));
}

// Loads every schedule row with (schedule_date, schedule_hour) in [from, to), in broadcast
// order, and appends the rows after the last loaded item. One header is created for each
// (date, hour) that has rows. Times are taken from the scheduler as they are; nothing is
// accumulated or re-sorted.
// Returns the number of items added, or -1 on a DB error (the window is then not marked as
// loaded, so it is retried).
int MainWindow::load_window(const QDateTime& from, const QDateTime& to)
{
    if (!from.isValid() || !to.isValid() || from >= to)
        return 0;

    log_info(QString("SCHEDULE_LOAD from=%1 to=%2").arg(dt_str(from)).arg(dt_str(to)));

    if (!fetch_commercials_window(from, to))
        return -1;

    std::stringstream sql;

    sql << " SELECT a.id, a.schedule_date, a.schedule_hour, a.schedule_time, "
        << " a.auto_transition, a.play_date, a.play_time, "
        << " a.schedule_item_type, a.comment, a.booked_spots, "
        << " a.audio_id, b.title, b.filepath, b.duration, b.intro_marker, b.end_marker, b.file_extension,"
        << " b.audio_type, c.id AS artist_id, c.fullname, a.play_status "
        << " FROM rave_schedule a  "
        << " left outer join rave_audio b on a.audio_id = b.id "
        << " left outer join rave_artist c on b.artist_id = c.id "
        << " WHERE " << window_filter("a.schedule_date", "a.schedule_hour", from, to)
        << " ORDER BY a.schedule_date, a.schedule_hour, a.schedule_time, a.id ";

    EntityDataModel edm;
    try {
        edm.readRaw(sql.str());
    } catch (DatabaseException& de) {
        log_error(QString("DB_ERROR load_window from=%1 to=%2 error=\"%3\"")
                      .arg(dt_str(from)).arg(dt_str(to)).arg(stoq(de.errorMessage())));
        return -1;
    }

    auto provider = edm.getDBManager()->provider();

    const int rows = static_cast<int>(provider->cacheSize());
    int cancelled = 0, empty_breaks = 0, restored_played = 0, bad_rows = 0, headers = 0;

    std::vector<std::unique_ptr<OATS::ScheduleItem>> new_items;
    QDateTime current_key;

    if (rows > 0)
    {
        provider->cache()->first();

        do {
            const std::string play_status = row_value(provider, "play_status");

            if (play_status == "CANCELLED") {
                ++cancelled;
                log_info(QString("SCHEDULE_SKIP_CANCELLED sched_id=%1").arg(stoq(row_value(provider, "id"))));
                provider->cache()->next();
                continue;
            }

            auto sched_item = std::make_unique<OATS::ScheduleItem>();
            set_schedule_fields(provider, sched_item.get());
            provider->cache()->next();

            if (!sched_item->schedule_date().isValid() || !sched_item->schedule_time().isValid()) {
                ++bad_rows;
                log_error(QString("SCHEDULE_BAD_ROW sched_id=%1 (no valid date/time, not loaded)").arg(sched_item->id()));
                continue;
            }

            sched_item->set_planned_start(QDateTime(sched_item->schedule_date(), sched_item->schedule_time()));

            // Played before a restart: show it, but never cue it again
            if (play_status == "PLAYED") {
                sched_item->set_item_status(OATS::ItemStatus::PLAYED);
                sched_item->set_db_update_status(OATS::DBUpdateStatus::Done);
                ++restored_played;
            }

            if (sched_item->schedule_type() == OATS::ScheduleType::COMM)
            {
                const int comm_duration = get_comm_duration(sched_item->id());

                if (comm_duration <= 0) {
                    ++empty_breaks;
                    log_info(QString("BREAK_EMPTY sched_id=%1 planned=%2 (not loaded)")
                                 .arg(sched_item->id()).arg(dt_str(sched_item->planned_start())));
                    continue;
                }

                const auto spots = m_comm_breaks[sched_item->id()].size();

                sched_item->set_current_time(comm_duration);
                sched_item->audio()->set_duration(comm_duration);
                sched_item->audio()->set_title(
                    sched_item->schedule_time().toString("HH:mm").toStdString() +
                    " Commercial Break (" + std::to_string(spots) + " items)");
                sched_item->set_transition_type(OATS::TransitionType::CUT);
            }

            // One header per (date, hour) that has items
            const QDateTime key = hour_key(sched_item->schedule_date(), sched_item->hour());
            if (key != current_key) {
                auto header = std::make_unique<OATS::ScheduleItem>();
                set_header_item(header.get(), sched_item->hour(), sched_item->schedule_date());
                header->set_planned_start(key);
                header->set_schedule_time(key.time());
                new_items.push_back(std::move(header));
                current_key = key;
                ++headers;
            }

            new_items.push_back(std::move(sched_item));

        } while (!provider->cache()->isLast());
    }

    const int added = static_cast<int>(new_items.size());

    if (added > 0)
    {
        // Append at the end of broadcast order, which is just before the head in the
        // (possibly rotated) vector.
        const int head = head_index();
        const int insert_pos = (head < 0) ? static_cast<int>(m_schedule_items.size()) : head;
        const int first_ref = new_items.front()->schedule_ref();

        m_schedule_items.insert(m_schedule_items.begin() + insert_pos,
                                std::make_move_iterator(new_items.begin()),
                                std::make_move_iterator(new_items.end()));

        if (head < 0)
            m_head_ref = first_ref;

        for (int i = insert_pos - 1; i <= insert_pos + added; ++i)
            relink_item(i);

        refresh_indices();

        // The grid shows the first rows of the vector; refresh it if they changed
        if (insert_pos < MAX_GRID_ITEMS)
            display_schedule();
    }

    if (!m_loaded_from.isValid() || from < m_loaded_from)
        m_loaded_from = from;
    if (!m_loaded_until.isValid() || to > m_loaded_until)
        m_loaded_until = to;

    const QString summary = QString("SCHEDULE_LOADED from=%1 to=%2 rows=%3 items=%4 headers=%5 "
                                    "empty_breaks=%6 cancelled=%7 already_played=%8 bad_rows=%9")
                                .arg(dt_str(from)).arg(dt_str(to)).arg(rows).arg(added - headers)
                                .arg(headers).arg(empty_breaks).arg(cancelled).arg(restored_played).arg(bad_rows);
    if (added == 0)
        log_error("SCHEDULE_WINDOW_EMPTY " + summary);
    else
        log_info(summary);

    return added;
}

// Loads the bookings for every break in [from, to). Returns false on a DB error.
bool MainWindow::fetch_commercials_window(const QDateTime& from, const QDateTime& to)
{
    std::stringstream sql;

    sql << " select a.id, a.schedule_id, a.spot_id,  a.booking_status, "
           " a.book_date, a.book_hour, a.book_time, b.audio_id, "
           " d.title, d.duration, d.file_extension, d.filepath "
           " From rave_orderbooking a "
           " left outer join rave_spot b on b.id = a.spot_id "
           " left outer join rave_audio d on d.id = b.audio_id "
           " left outer join rave_schedule e on a.schedule_id = e.id "
        << " WHERE " << window_filter("e.schedule_date", "e.schedule_hour", from, to)
        << " AND b.audio_id IS NOT NULL "
           " AND COALESCE(a.booking_status, 'READY') NOT IN ('CANCELLED', 'PLAYED') "
           " AND a.void_reason_id IS NULL "
           " ORDER BY a.book_date, a.book_time, a.book_seq, a.id ";

    EntityDataModel edm;
    try {
        edm.readRaw(sql.str());
    } catch (DatabaseException& de) {
        log_error(QString("DB_ERROR fetch_commercials_window from=%1 to=%2 error=\"%3\"")
                      .arg(dt_str(from)).arg(dt_str(to)).arg(stoq(de.errorMessage())));
        return false;
    }

    auto provider = edm.getDBManager()->provider();

    log_info(QString("COMM_LOADED from=%1 to=%2 bookings=%3")
                 .arg(dt_str(from)).arg(dt_str(to)).arg(provider->cacheSize()));

    if (provider->cacheSize() == 0)
        return true;

    // A break reloaded in this window replaces what was held for it before (no duplicates)
    std::set<int> seen;

    provider->cache()->first();

    do {
        CommBreak cb;

        cb.booking_id = str_to_int(row_value(provider, "id"));
        cb.schedule_id = str_to_int(row_value(provider, "schedule_id"));
        cb.spot_id = str_to_int(row_value(provider, "spot_id"));
        cb.booking_status = stoq(row_value(provider, "booking_status"));
        cb.book_hour = str_to_int(row_value(provider, "book_hour"));
        cb.book_time = QTime::fromString(stoq(row_value(provider, "book_time")), "hh:mm:ss");
        const std::string audio_id = row_value(provider, "audio_id");
        cb.audio_id = audio_id.empty() ? -1 : str_to_int(audio_id);
        cb.comm_title = stoq(row_value(provider, "title"));
        cb.duration = str_to_int(row_value(provider, "duration"));
        cb.file_extension = stoq(row_value(provider, "file_extension"));

        if (cb.audio_id > -1) {
            auto cached_audio_path = m_audio_cache_manager->get_cached_audio_path(cb.audio_id);
            cb.filepath = (!cached_audio_path.empty()) ? stoq(cached_audio_path)
                                                       : stoq(row_value(provider, "filepath"));
        }

        cb.db_persisted = false;
        cb.break_played = false;
        cb.base_filename = QString::fromStdString(m_audio_tool.make_audio_filename(cb.audio_id));

        if (seen.insert(cb.schedule_id).second)
            m_comm_breaks[cb.schedule_id].clear();

        m_comm_breaks[cb.schedule_id].push_back(cb);

        provider->cache()->next();

    } while (!provider->cache()->isLast());

    return true;
}

// Keeps at least HORIZON_HOURS of schedule loaded ahead of now. Runs from status_timer
// (rate limited) and when no next item can be found. On a DB error it logs and returns;
// the next check retries.
void MainWindow::ensure_horizon(bool force)
{
    const QDateTime now = QDateTime::currentDateTime();

    if (m_last_horizon_check.isValid()) {
        const qint64 since = m_last_horizon_check.secsTo(now);
        if (since >= 0 && since < (force ? FORCED_CHECK_SECS : HORIZON_CHECK_SECS))
            return;
    }
    m_last_horizon_check = now;

    if (!m_loaded_until.isValid())
        return;   // start-up load has not run yet

    const QDateTime wanted = now.addSecs(HORIZON_HOURS * 3600);
    const QDateTime this_hour = hour_key(now.date(), now.time().hour());

    for (int round = 0; round < 8 && m_loaded_until < wanted; ++round)
    {
        QDateTime from = m_loaded_until;

        // After a long outage do not load hours that are already over
        if (from < this_hour) {
            log_error(QString("SCHEDULE_GAP not_loaded_from=%1 to=%2 (hours already past)")
                          .arg(dt_str(from)).arg(dt_str(this_hour)));
            from = this_hour;
        }

        const QDateTime to = from.addSecs(REFILL_HOURS * 3600);

        if (load_window(from, to) < 0) {
            log_error(QString("SCHEDULE_HORIZON_LOW loaded_until=%1 minutes_left=%2 (DB error, will retry)")
                          .arg(dt_str(m_loaded_until)).arg(now.secsTo(m_loaded_until) / 60));
            return;
        }

        if (m_loaded_until < to)
            m_loaded_until = to;
    }

    prune_played();
}

// Drops finished items older than PRUNE_AFTER_HOURS from the front of broadcast order,
// so memory stays flat over days. Stops at the first item that is still needed.
void MainWindow::prune_played()
{
    const int n = static_cast<int>(m_schedule_items.size());
    const int head = head_index();
    if (n == 0 || head < 0)
        return;

    const QDateTime cutoff = QDateTime::currentDateTime().addSecs(-PRUNE_AFTER_HOURS * 3600);

    std::set<int> prune_refs;
    int new_head_ref = -1;

    for (int k = 0; k < n; ++k)
    {
        auto si = m_schedule_items[(head + k) % n].get();

        bool removable = si->planned_start().isValid() && si->planned_start() < cutoff
                         && !is_referenced(si)
                         && si->db_update_status() != OATS::DBUpdateStatus::Ready
                         && si->item_status() != OATS::ItemStatus::PLAYING
                         && si->item_status() != OATS::ItemStatus::CUED
                         && si->item_status() != OATS::ItemStatus::PAUSED;

        // Keep a break while any of its played spots still waits for its DB write
        if (removable && si->schedule_type() == OATS::ScheduleType::COMM && m_comm_breaks.contains(si->id())) {
            for (const auto& cb : m_comm_breaks[si->id()]) {
                if (cb.break_played && !cb.db_persisted) {
                    removable = false;
                    break;
                }
            }
        }

        if (!removable) {
            new_head_ref = si->schedule_ref();
            break;
        }

        prune_refs.insert(si->schedule_ref());
    }

    if (prune_refs.empty() || new_head_ref == -1)
        return;   // nothing to prune, or everything is old (keep it rather than empty the list)

    for (auto const& item : m_schedule_items) {
        if (!prune_refs.contains(item->schedule_ref()))
            continue;
        unbind_from_grid(item.get());
        if (item->schedule_type() == OATS::ScheduleType::COMM)
            m_comm_breaks.erase(item->id());
    }

    std::erase_if(m_schedule_items, [&](const std::unique_ptr<OATS::ScheduleItem>& item) {
        return prune_refs.contains(item->schedule_ref());
    });

    m_head_ref = new_head_ref;

    const int h = head_index();
    relink_item(h);
    relink_item(h - 1);

    refresh_indices();

    log_info(QString("SCHEDULE_PRUNED removed=%1 remaining=%2 older_than=%3")
                 .arg(prune_refs.size()).arg(m_schedule_items.size()).arg(dt_str(cutoff)));

    display_schedule();
}

int MainWindow::head_index()
{
    if (m_schedule_items.empty())
        return -1;

    const int idx = index_of(m_head_ref);
    if (idx >= 0)
        return idx;

    // Head lost (should not happen): fall back to the earliest planned item
    auto it = std::min_element(m_schedule_items.begin(), m_schedule_items.end(),
                               [](const std::unique_ptr<OATS::ScheduleItem>& a,
                                  const std::unique_ptr<OATS::ScheduleItem>& b) {
                                   return a->planned_start() < b->planned_start();
                               });
    m_head_ref = (*it)->schedule_ref();
    return static_cast<int>(std::distance(m_schedule_items.begin(), it));
}

// Vector indices shift when items are inserted or erased: re-derive the cached ones.
void MainWindow::refresh_indices()
{
    for (CurrentPlayItem* cpi : {&m_current_playing_item, &m_current_cued_item}) {
        if (cpi->item == nullptr)
            continue;
        const int idx = index_of(cpi->item->schedule_ref());
        if (idx < 0)
            continue;   // idle/blank stand-in, not in the list
        cpi->schedule_index = idx;
        cpi->grid_index = idx;
        cpi->item->set_index(idx);
    }

    sync_scrollbar();
}

void MainWindow::unbind_from_grid(const OATS::ScheduleItem* si)
{
    for (auto const& grid_item : m_schedule_grid) {
        if (grid_item->schedule_item() == si)
            grid_item->set_subject(blank_item());
    }
}


int MainWindow::get_comm_duration(int schedule_id)
{
    auto comm_breaks = m_comm_breaks[schedule_id];
    int duration=0;
    for (auto& comm : comm_breaks){
        duration += comm.duration;
    }
    return duration;
}


void MainWindow::fetch_commercials_bydate(QDate date)
{
    qInfo() << "Fetch commercial by date...";

    std::stringstream sql;

    sql << " select a.id, a.schedule_id, a.spot_id,  a.booking_status, "
           " a.book_date, a.book_hour, a.book_time, b.audio_id, "
           " d.title, d.duration, d.file_extension, d.filepath "
           " From rave_orderbooking a "
           " left outer join rave_spot b on b.id = a.spot_id "
           " left outer join rave_audio d on d.id = b.audio_id "
           " left outer join rave_schedule e on a.schedule_id = e.id ";

    QDate next_date = date.addDays(1);

    std::string first_date =  date.toString("yyyy/MM/dd").toStdString();
    std::string second_date = next_date.toString("yyyy/MM/dd").toStdString();

    std::string date_filter = std::format(" WHERE e.schedule_date BETWEEN '{}' AND '{}'", first_date, second_date );

    //std::string date_filter = std::format(" WHERE a.book_date = '{}'",date.toString("yyyy/MM/dd").toStdString());
    std::string audio_filter = " AND b.audio_id IS NOT NULL "
                               " AND COALESCE(a.booking_status, 'READY') NOT IN ('CANCELLED', 'PLAYED') "
                               " AND a.void_reason_id IS NULL ";

    std::string order_by     = " ORDER BY a.book_date, a.book_time, a.book_seq ";

    sql << date_filter << audio_filter << order_by;

    EntityDataModel edm;
    try {
        edm.readRaw(sql.str());
    } catch (DatabaseException& de) {
        log_error(QString("DB_ERROR fetch_commercials_bydate: %1").arg(stoq(de.errorMessage())));
        return;
    }

    auto provider = edm.getDBManager()->provider();

    qInfo() << QString("Commercial count found: %1").arg(QString::number(provider->cacheSize()));

    if (provider->cacheSize() == 0)
        return;

    provider->cache()->first();

    int hour_count = 1;
    QStringList hours;
    QDate book_date;

    do{
        auto it_begin = provider->cache()->currentElement()->begin();
        auto it_end = provider->cache()->currentElement()->end();

        CommBreak cb;

        for (; it_begin != it_end; ++it_begin)
        {
            std::string field_name = (*it_begin).first;
            std::string field_value = (*it_begin).second;

            if (field_name == "id") { cb.booking_id = str_to_int(field_value); }
            if (field_name == "schedule_id") { cb.schedule_id = str_to_int(field_value); }
            if (field_name == "spot_id") { cb.spot_id = str_to_int(field_value); }
            if (field_name == "booking_status") {cb.booking_status = QString::fromStdString(field_value); }
            if (field_name == "book_hour") {cb.book_hour = str_to_int(field_value);}
            if (field_name == "book_time") {cb.book_time = QTime::fromString(QString::fromStdString(field_value), "hh:mm:ss"); }
            if (field_name == "audio_id") {cb.audio_id = str_to_int(field_value); }
            if (field_name == "title") {cb.comm_title = QString::fromStdString(field_value);}
            if (field_name == "duration") { cb.duration = str_to_int(field_value); }
            if (field_name == "file_extension") { cb.file_extension = QString::fromStdString(field_value); }
            if (field_name == "book_date") {book_date = QDate::fromString(QString::fromStdString(field_value), "yyyy-MM-dd"); }

            if (field_name == "filepath")
            {
                if (cb.audio_id > -1)
                {
                    auto cached_audio_path = m_audio_cache_manager->get_cached_audio_path(cb.audio_id);
                    cb.filepath = (!cached_audio_path.empty()) ? stoq(cached_audio_path) : stoq(field_value);
                }
            }

        }

        cb.db_persisted = false;
        cb.break_played = false;
        cb.base_filename = QString::fromStdString(m_audio_tool.make_audio_filename(cb.audio_id));

        if (m_comm_breaks.contains(cb.schedule_id)) {
           m_comm_breaks[cb.schedule_id].push_back(cb) ;
        } else {
            std::vector<CommBreak> comm_breaks;
            comm_breaks.push_back(cb);
            m_comm_breaks[cb.schedule_id] = comm_breaks;
        }

        if (hour_count > HOURS_IN_A_DAY) {
            break;
        }

        QString hourstr = QString::number(cb.book_hour);
        if (!hours.contains(hourstr)) {
            hours << hourstr;
            ++hour_count;
        }

        provider->cache()->next();

    } while(!provider->cache()->isLast());

}


void MainWindow::set_header_item(OATS::ScheduleItem* header, int hr, QDate dt)
{
    //header->set_schedule_type(OATS::ScheduleType::HOUR_HEADER);
    header->set_schedule_type("HOUR_HEADER");

    auto audio = std::make_shared<AUDIO::Audio>();
    audio->set_title("HOUR: "+std::to_string(hr)+" Header "+dt.toString("dd/MM/yyyy").toStdString());
    audio->set_duration(0);
    header->set_transition_type(OATS::TransitionType::STOP);
    header->set_schedule_ref(s_sched_ref++);
    header->set_schedule_date(dt);
    header->set_hour(hr);
    header->set_audio(std::move(audio));
    header->set_play_channel("X");
}

void MainWindow::set_schedule_fields(BaseDataProvider* provider,
                                     OATS::ScheduleItem* schedule)
{
    std::shared_ptr<AUDIO::Audio> audio = std::make_shared<AUDIO::Audio>();

    auto it_begin = provider->cache()->currentElement()->begin();
    auto it_end = provider->cache()->currentElement()->end();

    for (; it_begin != it_end; ++it_begin){

        std::string field_name = (*it_begin).first;
        std::string field_value = (*it_begin).second;

        if (field_name == "id"){
            schedule->set_id(str_to_int(field_value));
        }

        schedule->set_schedule_ref(s_sched_ref++);
        /* ********* */

        if (field_name == "live_transition"){
            schedule->set_item_status(schedule->str_to_status(field_value));
        }

        schedule->set_play_channel(play_channel());

        if (field_name == "schedule_item_type"){
            schedule->set_schedule_type(field_value);
        }

        if (field_name == "schedule_hour")
            schedule->set_hour(str_to_int(field_value));

        if (field_name == "schedule_time"){
            schedule->set_schedule_time(QTime::fromString(QString::fromStdString(field_value), "hh:mm:ss"));
            schedule->set_break_time(QTime::fromString(QString::fromStdString(field_value), "hh:mm:ss"));
        }

        if (field_name == "schedule_date"){
            schedule->set_schedule_date(QDate::fromString(QString::fromStdString(field_value), "yyyy-MM-dd"));
        }

        // Only the transitions OATS implements are taken from the scheduler
        // (1 Mix, 2 Cut, 7 Stop). Anything else keeps the default (MIX).
        if (field_name == "auto_transition" && !field_value.empty()) {
            const int code = str_to_int(field_value);
            if (code == 1 || code == 2 || code == 7)
                schedule->set_transition_type(OATS::ScheduleItem::transition_from_db(code, schedule->transition_type()));
        }


        if (field_name == "play_date"){
            schedule->set_play_date(QDate::fromString(QString::fromStdString(field_value), "yyyy/MM/dd"));
        }

        if (field_name == "play_time")
            schedule->set_play_time(QTime::fromString(QString::fromStdString(field_value), "hh:mm:ss"));

        if (field_name == "comment")
            schedule->set_comment(field_value);

        if (field_name == "booked_spots")
            schedule->set_booked_spots(str_to_int(field_value));

        if (field_name == "duration"){
            audio->set_duration(str_to_double(field_value));
            //schedule->set_break_duration(str_to_int(field_value));
        }

        if (field_name == "intro_marker") {
            audio->set_intro_marker(str_to_double(field_value));
        }

        if (field_name == "end_marker") {
            audio->set_end_marker(str_to_double(field_value));
        }

        if (field_name == "audio_id"){
            //schedule->set_audio(str_to_int(field_value));
            if (!field_value.empty())
                audio->setId(str_to_int(field_value));
        }

        if (field_name == "title")
            audio->set_title(field_value);

        if (field_name ==  "filepath")
            audio->set_file_path(field_value);

//        if (field_name == "fullname")
//            audio.set_artist(field_value);

        if (field_name == "artist_id")
            if(!field_value.empty())
                audio->set_artist(std::stoi(field_value));

        if (field_name == "file_extension")
            audio->set_file_extension(field_value);

        if (field_name == "audio_type"){
            if (!field_value.empty())
                audio->set_audio_type(field_value);
        }

    }

    schedule->set_audio(std::move(audio));
}

void MainWindow::fetch_temp_data(int hr)
{
}

void MainWindow::make_playlist_grid()
{
    ui->vlPlaylist->setSpacing(1);
    ui->vlPlaylist->setContentsMargins(0,0,0,2);

    std::string ch = ChannelA;

    for (int i=0; i < MAX_GRID_ITEMS; ++i)
    {
        auto si = schedule_item(i);

        if (si == nullptr)
            si = blank_item();

        auto grid_item = std::make_unique<OATS::ScheduleGridItem>(si);
        si->notify();

        connect(grid_item.get(), &OATS::ScheduleGridItem::move_up, this, &MainWindow::item_move_up);
        connect(grid_item.get(), &OATS::ScheduleGridItem::move_down, this, &MainWindow::item_move_down);
        connect(grid_item.get(), &OATS::ScheduleGridItem::make_current, this, &MainWindow::make_item_current);
        connect(grid_item.get(), &OATS::ScheduleGridItem::insert_item, this, &MainWindow::grid_clicked);
        connect(grid_item.get(), &OATS::ScheduleGridItem::delete_item, this, &MainWindow::delete_schedule_item);
        connect(grid_item.get(), &OATS::ScheduleGridItem::reload_schedule, this, &MainWindow::reload_schedule);

        connect(this, &MainWindow::update_artist_title, grid_item.get(), &OATS::ScheduleGridItem::update_artist_title);

        connect(grid_item.get(), &OATS::ScheduleGridItem::play_audio, this, &MainWindow::play_cued_audio);
        connect(grid_item.get(), &OATS::ScheduleGridItem::stop_audio, this, &MainWindow::stop_playing_audio);
        connect(grid_item.get(), &OATS::ScheduleGridItem::fade_audio, this, &MainWindow::fade_playing_audio);
        connect(grid_item.get(), &OATS::ScheduleGridItem::pause_audio, this, &MainWindow::pause_playing_audio);

        connect(grid_item.get(), &OATS::ScheduleGridItem::transition_stop, this, &MainWindow::transition_stop);
        connect(grid_item.get(), &OATS::ScheduleGridItem::transition_mix, this, &MainWindow::transition_mix);
        connect(grid_item.get(), &OATS::ScheduleGridItem::transition_cut, this, &MainWindow::transition_cut);

        ui->vlPlaylist->addWidget(grid_item.get());
        m_schedule_grid.push_back(std::move(grid_item));

    }

    //ui->vlPlaylist->insertStretch(-1,1);

    sync_scrollbar();

}

void MainWindow::highlight_current_hour_header()
{
    for (int i=0; i < MAX_GRID_ITEMS; ++i)
    {
        auto si = schedule_item(i);

        if (si != nullptr && si->schedule_type() == OATS::ScheduleType::HOUR_HEADER){
            si->notify();
        }

    }

}



OATS::ScheduleItem* MainWindow::schedule_item(int index)
{
    if (index < 0 || index >= static_cast<int>(m_schedule_items.size()))
        return nullptr;

    return m_schedule_items[index].get();

}

std::vector<std::shared_ptr<OATS::ScheduleItem>>& MainWindow::get_schedule_item(int hour)
{
    return m_day_schedule_items[hour];
}

std::string MainWindow::play_channel()
{
    return "";
    return (s_channel == ChannelA ) ? ChannelB : ChannelA ;
}

void MainWindow::make_output_panel()
{
    m_outputA = create_output_panel("A");
    m_outputB = create_output_panel("B");

    m_outputC = create_output_panel_c();
}

OATS::OutputPanel* MainWindow::create_output_panel(const QString panel_name)
{
    auto panel = std::make_unique<OATS::OutputPanel>(panel_name);
    panel->set_id(m_output_panels.size()+1);
    ui->hlOutput->addWidget(panel.get());

    connect(panel.get(), &OATS::OutputPanel::play_item, this, &MainWindow::play_button);
    connect(panel.get(), &OATS::OutputPanel::stop_play, this, &MainWindow::stop_button);
    connect(panel.get(), &OATS::OutputPanel::fade_audio, this, &MainWindow::fade_button);
    connect(panel.get(), &OATS::OutputPanel::pause_audio, this, &MainWindow::pause_button);

    auto rPtr = panel.get();
    m_output_panels.push_back(std::move(panel));

    return rPtr;
}

OATS::OutputPanel* MainWindow::create_output_panel_c()
{
    auto panel = std::make_unique<OATS::OutputPanel>("C");

    panel->set_id(m_output_panels.size());
    ui->hlOutput->addWidget(panel.get());

    connect(panel.get(), &OATS::OutputPanel::play_item, this, &MainWindow::play_c_button);
    connect(panel.get(), &OATS::OutputPanel::stop_play, this, &MainWindow::stop_c_button);
    connect(panel.get(), &OATS::OutputPanel::fade_audio, this, &MainWindow::fade_c_button);
    connect(panel.get(), &OATS::OutputPanel::pause_audio, this, &MainWindow::pause_c_button);

    auto rPtr = panel.get();
    m_output_panels.push_back(std::move(panel));

    return rPtr;
    // ui->hlOutput->addWidget(m_outputC.get());
}

void MainWindow::play_button(OATS::OutputPanel* op)
{
    if (op->panel_status() == OATS::PanelStatus::PAUSED)
    {
        std::cout << "Resume audio ....\n" ;
        resume_audio(op);
        return;

    }

    op->set_fade_trigger_tick_stamp(1);
    play_audio(op);

}

void MainWindow::stop_button(OATS::OutputPanel* op)
{
    if (op->panel_status() == OATS::PanelStatus::PLAYING)
    {
        op->schedule_item()->set_transition_type(OATS::TransitionType::STOP);
        stop_audio(op);   // stops only this output's player

        for(auto const& op : m_output_panels)
        {
            op->set_start_trigger_tick_stamp(-1);
            op->set_fade_trigger_tick_stamp(-1);
        }

        QString audio_name = op->schedule_item()->audio()->title()->to_qstring();
        QString filename = op->schedule_item()->audio()->full_audio_filename();

         QString msg = QString("Manual Stop: OP: %1  : Audio: %2 - %3 ")
                                    .arg(op->panel_name())
                                    .arg(audio_name)
                                    .arg(filename);
        log_info(msg);

        // m_play_mode_panel->update_ouput_status_label(OATS::PlayMode::Stop, "");
        m_now_play_widget->setTitle("");

        calculate_trigger_times();
    }
}

void MainWindow::fade_button(OATS::OutputPanel* op)
{
    fade_audio(op);
}

void MainWindow::pause_button(OATS::OutputPanel* op)
{
    pause_audio(op);
}

void MainWindow::play_c_button()
{
    play_outputC(m_outputC);

}

void MainWindow::stop_c_button()
{

    if (m_outputC->panel_status() == OATS::PanelStatus::PLAYING)
    {
        m_outputC->set_panel_status(OATS::PanelStatus::STOP);
        m_outputC->schedule_item()->set_item_status(OATS::ItemStatus::STOP);
        m_outputC->schedule_item()->set_transition_type(OATS::TransitionType::STOP);
        m_jingle_player->stop_play();
        m_outputC->set_start_trigger_tick_stamp(-1);

        m_outputC->reset_play_button();
        m_outputC->reset_stop_button();
        m_outputC->set_forced_fade_out(false);

        m_outputC->update_progress_bar(0);
        m_outputC->clear_panel();

        QString audio_name = m_outputC->schedule_item()->audio()->title()->to_qstring();
        QString filename = m_outputC->schedule_item()->audio()->full_audio_filename();

         QString msg = QString("Manual Stop: OP: %1  : Audio: %2 - %3 ")
                                    .arg(m_outputC->panel_name())
                                    .arg(audio_name)
                                    .arg(filename);
        log_info(msg);
    }
}

void MainWindow::fade_c_button()
{
    fade_audio(m_outputC);
}


void MainWindow::pause_c_button()
{
    pause_jingle(m_outputC);
}


void MainWindow::make_play_mode_panel()
{
    m_now_play_widget = new NowPlayingPanel;
    ui->vlHeader->addWidget(m_now_play_widget);

    m_play_mode_panel = std::make_unique<OATS::PlayModePanel>();
   // ui->hlPlayMode->addWidget(m_play_mode_panel.get());

}

void MainWindow::make_test_panel()
{
    QWidget* test_frame = new QWidget(this);
    test_frame->setStyleSheet(
        "QWidget{background-color: qlineargradient(x1:0 y1:0, x2:0 y2:1, stop:0 #4A5E72 , stop:1 #34424F );"
        "   border-radius: 20px;"
        "   border-style: outset;"
        "   border-bottom-width: 1px;"
        "   border-radius: 3px;}"
        );

    test_frame->setMinimumHeight(70);
    log_info("Create test QFrame...");
}

void MainWindow::scrollbar_style()
{
    const QString scrollBarStyle = R"(
    QScrollBar:vertical {
        background: #1e1e1e;
        width: 10px;
        margin: 0px;
        border-radius: 0px;  /*7px;*/
    }

    QScrollBar::handle:vertical {
        background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
            stop:0 #7cc4e8, stop:0.5 #2f9bd6, stop:1 #1e739f);
        min-height: 30px;
        border-radius: 0px; /*7px;*/
    }

    QScrollBar::handle:vertical:hover {
        background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
            stop:0 #a8d9f2, stop:0.5 #5cb5e4, stop:1 #2f9bd6);
    }

    QScrollBar::handle:vertical:pressed {
        background: #247ba8;
    }

    QScrollBar::add-line:vertical,
    QScrollBar::sub-line:vertical {
        height: 0px;
    }

    QScrollBar::add-page:vertical,
    QScrollBar::sub-page:vertical {
        background: none;
    }

    /* ---------- Horizontal scrollbar ---------- */
    QScrollBar:horizontal {
        background: #1e1e1e;
        height: 14px;
        margin: 0px;
        border-radius: 7px;
    }

    QScrollBar::handle:horizontal {
        background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
            stop:0 #7cc4e8, stop:0.5 #2f9bd6, stop:1 #1e739f);
        min-width: 30px;
        border-radius: 7px;
    }

    QScrollBar::handle:horizontal:hover {
        background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
            stop:0 #a8d9f2, stop:0.5 #5cb5e4, stop:1 #2f9bd6);
    }

    QScrollBar::handle:horizontal:pressed {
        background: #247ba8;
    }

    QScrollBar::add-line:horizontal,
    QScrollBar::sub-line:horizontal {
        width: 0px;
    }

    QScrollBar::add-page:horizontal,
    QScrollBar::sub-page:horizontal {
        background: none;
    }
    )";

    ui->gridScroll->setStyleSheet(scrollBarStyle);

}

void MainWindow::make_comm_viewer_widget()
{
    m_comm_viewer = std::make_unique<DATA::CommercialViewer>(this);
    ui->vlCommViewer->addWidget(m_comm_viewer.get());
}

void MainWindow::make_track_info_widget()
{
    m_track_info = std::make_unique<TrackInfo>(this);
    QVBoxLayout* vlTrackInfo = new QVBoxLayout();
    vlTrackInfo->addWidget(m_track_info.get());
    ui->pgTrackInfo->setLayout(vlTrackInfo);
}

void MainWindow::make_jingle_grid_widget()
{
    m_jingle_grid = std::make_unique<OATS::JingleGrid>();

    ui->vlJingle->addWidget(m_jingle_grid.get());
}


void MainWindow::scroll_down()
{
    std::rotate(m_schedule_items.begin(), m_schedule_items.begin()+1, m_schedule_items.end());

    /*

    if (ui->gridScroll->value() ==  MAX_GRID_ITEMS) {
        qDebug() << "---- SCROLL END ---- ";
        qDebug() << m_schedule_items[MAX_GRID_ITEMS]->schedule_date();
        auto next_date = m_schedule_items[MAX_GRID_ITEMS]->schedule_date().addDays(1);
        build_hour_headers(next_date, 0);

        //load_schedule(QDate::currentDate(), 0);
    }
   */
}

void MainWindow::scroll_up()
{
    std::rotate(m_schedule_items.rbegin(), m_schedule_items.rbegin()+1, m_schedule_items.rend());
}


void MainWindow::display_schedule(int grid_pos, int from_item_index)
{
    std::string ch{""};
    std::string prev_ch{""};

    sync_scrollbar();

    int index = std::max(0, grid_pos);
    const int grid_rows = std::min(static_cast<int>(m_schedule_grid.size()), static_cast<int>(MAX_GRID_ITEMS));

    while (index < grid_rows)
    {
        auto schedule = schedule_item(from_item_index++);

        if (schedule == nullptr) {
            // Past the end of the playlist: show an empty row instead of crashing
            m_schedule_grid[index++]->set_subject(blank_item());
            continue;
        }

        if (schedule->audio() == nullptr || schedule->audio()->title()->value() == "")
            continue;

        m_schedule_grid[index++]->set_subject(schedule);
    }

}


void MainWindow::reprint_schedule(int from_pos)
{
    for(int i=std::max(0, from_pos); i<MAX_GRID_ITEMS && i < static_cast<int>(m_schedule_grid.size()); ++i){
        auto schedule = schedule_item(i);
        if (schedule != nullptr)
            m_schedule_grid[i]->set_subject(schedule);
    }
}

void MainWindow::print_schedule()
{
    for(const auto& si : m_schedule_items) {
        std::string str_time = si->schedule_time().toString("hh:mm:ss").toStdString();
        std::cout << str_time << ": " << si->schedule_ref() << ": "<< si->audio()->title()->value() <<  '\n';
    }
}

void MainWindow::recompute_time(int from_pos)
{
    QTime new_time;
    QTime prev_schedule_time;

    std::string play_channel{""};

    if (from_pos < 0 || from_pos >= static_cast<int>(m_schedule_grid.size()))
        return;

    auto grid_si = m_schedule_grid[from_pos > 0 ? from_pos-1 : from_pos]->schedule_item();
    if (grid_si != nullptr)
        play_channel = grid_si->play_channel();

    int audio_duration = 0;
    if (auto first = schedule_item(from_pos); first != nullptr)
        first->set_schedule_time(QTime::currentTime());

    for(int i=from_pos; i<MAX_GRID_ITEMS-1; ++i)
    {
        if (i > 0)
        {
            auto current_schedule = schedule_item(i);

            if (current_schedule == nullptr || current_schedule->audio() == nullptr)
                break;

            if (current_schedule->schedule_type() == OATS::ScheduleType::COMM
                || current_schedule->schedule_type() == OATS::ScheduleType::HOUR_HEADER)
                continue;

            if (!prev_schedule_time.isValid()) {
                new_time = current_schedule->schedule_time();
            } else {
                new_time = prev_schedule_time;
            }

            new_time = new_time.addMSecs(audio_duration);

            play_channel = (play_channel == ChannelA) ? ChannelB : ChannelA;

            current_schedule->set_play_channel(play_channel);
            current_schedule->set_schedule_time(new_time);

            m_schedule_grid[i]->schedule_item()->set_schedule_time(new_time);
            m_schedule_grid[i]->set_subject(current_schedule);

            audio_duration = current_schedule->audio()->playable_duration();
            prev_schedule_time = current_schedule->schedule_time();
        }
    }
}

QTime MainWindow::schedule_time_at(int index)
{
    QTime new_time;

    auto curr_schedule_item = schedule_item(index);

    if (index == 0)
        return curr_schedule_item->schedule_time();

    auto prev_schedule_item = schedule_item(index-1);

    if (prev_schedule_item->schedule_type() != OATS::ScheduleType::HOUR_HEADER){
        new_time = prev_schedule_item->schedule_time().addMSecs( prev_schedule_item->audio()->playable_duration());
    }else{
        new_time = curr_schedule_item->schedule_time();
    }

    return new_time;

}


// The scrollbar value is the broadcast position of the top row (0 = first loaded item),
// so scrolling back reaches the played items and the bar matches the list.
void MainWindow::scroll_changed(int new_pos)
{
    const int n = static_cast<int>(m_schedule_items.size());
    const int h = head_index();
    if (n == 0 || h < 0)
        return;

    const int target = (h + std::clamp(new_pos, 0, n - 1)) % n;
    if (target > 0)
        std::rotate(m_schedule_items.begin(), m_schedule_items.begin() + target, m_schedule_items.end());

    m_scrollbar_current_value = new_pos;

    display_schedule();
}



void MainWindow::on_go_current(bool clicked)
{
    go_current();

    log_info("Go current clicked.");

}

void MainWindow::go_current()
{
    // grid_index goes stale when the grid is scrolled (rotated), so look the item up
    const int cur = (m_current_playing_item.item != nullptr)
                        ? index_of(m_current_playing_item.item->schedule_ref()) : -1;

    if (cur > 0)
    {
       std::rotate(m_schedule_items.begin(),
                    m_schedule_items.begin() + cur,
                    m_schedule_items.end());

       display_schedule();
       m_current_playing_item.grid_index = 0;

       // Set pointer links
       if (m_current_playing_item.item != nullptr)
           relink_item(index_of(m_current_playing_item.item->schedule_ref()));

    }

       cue_item();
}


void MainWindow::go_to_current_hour()
{
    int header_index = 0;

    // Header of the hour on air now. Date aware: the list can span two days.
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime best;
    for (int i=0; i < static_cast<int>(m_schedule_items.size()); ++i)
    {
        auto si = m_schedule_items[i].get();
        if (si->schedule_type() == OATS::ScheduleType::HOUR_HEADER &&
            si->planned_start().isValid() && si->planned_start() <= now &&
            (!best.isValid() || si->planned_start() > best))
        {
            best = si->planned_start();
            header_index = i;
        }
    }

    if (header_index > 0 && header_index < static_cast<int>(m_schedule_items.size()))
        std::rotate(m_schedule_items.begin(), m_schedule_items.begin() + header_index, m_schedule_items.end());

    // Was scroll_changed(0), which rotated one row back up and pushed the header off the top
    display_schedule();
    highlight_current_hour_header();

}

void MainWindow::keep_current(bool checked)
{
    go_current();

    m_keep_current = checked;

    QString msg =  QString("Keep current... %1").arg( checked ? "ON" : "OFF" );
    log_info(msg);

}

void MainWindow::play_jingle(OATS::Jingle* jingle)
{
    m_current_jingle_item->set_schedule_date(QDate::currentDate());
    m_current_jingle_item->set_hour(QTime::currentTime().hour());
    m_current_jingle_item->set_schedule_type("JINGLE");
    m_current_jingle_item->set_transition_type(OATS::TransitionType::STOP);
    m_current_jingle_item->set_id(-1);
    m_current_jingle_item->set_schedule_ref(999);
    m_current_jingle_item->set_comment("JINGLE-PLAY");
    m_current_jingle_item->set_schedule_time(QTime::currentTime());

    m_current_jingle_item->set_audio(jingle->audio());
    m_current_jingle_item->set_play_channel("C");

    cue_schedule_item(m_current_jingle_item.get(), m_outputC);

    play_outputC(m_outputC);

//    m_jingle_player->play_audio(JinglePlayoutChannel, QString::fromStdString(audio_filename));

}

void MainWindow::stop_all_jingles()
{
    stop_c_button();

    /*
    m_outputC->set_panel_status(OATS::PanelStatus::STOP);
    m_outputC->schedule_item()->set_item_status(OATS::ItemStatus::STOP);
    m_jingle_player->stop_play();
    */

}

void MainWindow::move_top_current_hour()
{
    int index = 0;

    for (const auto& s_item : m_schedule_items){
        if (s_item->hour() == QDateTime::currentDateTime().time().hour() &&
            s_item->schedule_date() == QDate::currentDate()){
            break;
        }
        ++index;
    }

    if (index > MAX_GRID_ITEMS){
        ui->gridScroll->setValue((ui->gridScroll->maximum() - (ui->gridScroll->maximum()-index)));
    }else{
        ui->gridScroll->setValue(index+2);
    }

     if (index < static_cast<int>(m_schedule_items.size()))
         std::rotate( m_schedule_items.begin(), m_schedule_items.begin()+index, m_schedule_items.end() );
     display_schedule();
}

void MainWindow::set_current_play_item()
{
    //if (m_schedule_items.size() > 0)
    //{

     if (m_idle_item == nullptr) {
         m_idle_item = std::make_unique<OATS::ScheduleItem>();
         auto audio = std::make_shared<AUDIO::Audio>();
         audio->set_title("");
         audio->set_duration(0);
         m_idle_item->set_audio(std::move(audio));
         m_idle_item->set_schedule_type("SONG");
         m_idle_item->set_schedule_ref(-1);
     }

     m_current_playing_item.item = m_idle_item.get();
     m_current_playing_item.output_panel = nullptr;
     m_current_playing_item.schedule_index = -1;
     m_current_playing_item.grid_index = -1;

     /*
     for (auto& s_item: m_schedule_items)
     {
        //auto s_item = schedule_item(0);
        //if (s_item == nullptr)
         //   return;

        if (s_item->schedule_type() == OATS::ScheduleType::HOUR_HEADER)
            continue;

        m_current_playing_item.item = s_item.get();
        m_current_playing_item.schedule_index = s_item->index();
        m_current_playing_item.grid_index = 0;

        make_item_current(s_item->schedule_ref(), m_current_playing_item.grid_index);

        break;
    }
    */

}


void MainWindow::time_updated()
{
   // if (m_play_mode_panel->keep_current_checked())
    if (m_keep_current) {
       go_current();
    }

}

void MainWindow::persist_cache()
{
    // Starts a thread that writes cache to database
    m_cache_updater->start();
}

void MainWindow::slow_flash()
{
    auto TEN_SECONDS  = 10000ms;
    auto FIVE_SECONDS =  5000ms;

    auto current_time = m_audio_tool.get_tick_count();

    // Output A

    if (m_outputA->panel_status() == OATS::PanelStatus::CUED &&
        m_outputA->start_trigger_tick_stamp() > 0){

        auto tick_count_diff_OPA = m_outputA->start_trigger_tick_stamp() - current_time;

        if ( tick_count_diff_OPA < TEN_SECONDS.count() && tick_count_diff_OPA > FIVE_SECONDS.count() ) {
            m_outputA->slow_flash_play_button();
        }
    } else if (m_outputA->panel_status() == OATS::PanelStatus::PLAYING){

        if ((m_outputA->time_remaining() < TEN_SECONDS.count()) &&
            (m_outputA->time_remaining() > FIVE_SECONDS.count()) ){
            m_outputA->slow_flash_stop_button();
        }
    }

    // Output B

    if (m_outputB->panel_status() == OATS::PanelStatus::CUED &&
        m_outputB->start_trigger_tick_stamp() > 0)
    {
        auto tick_count_diff_OPB = m_outputB->start_trigger_tick_stamp() - current_time;
        if ( tick_count_diff_OPB < TEN_SECONDS.count() && tick_count_diff_OPB > FIVE_SECONDS.count() ){
            m_outputB->slow_flash_play_button();
        }
    } else if (m_outputB->panel_status() == OATS::PanelStatus::PLAYING){
        if ((m_outputB->time_remaining() < TEN_SECONDS.count()) &&
            (m_outputB->time_remaining() > FIVE_SECONDS.count()) ){
            m_outputB->slow_flash_stop_button();
        }
    }

    // Output C

    if (m_outputC->panel_status() == OATS::PanelStatus::CUED) {
        auto tick_count_diff_OPC = m_outputC->start_trigger_tick_stamp() - current_time;
        if (tick_count_diff_OPC < TEN_SECONDS.count() &&
                tick_count_diff_OPC > FIVE_SECONDS.count()) {
            m_outputC->slow_flash_play_button();
        }
        else if (m_outputC->panel_status() == OATS::PanelStatus::PLAYING) {
            if ((m_outputC->time_remaining() < TEN_SECONDS.count()) &&
               (m_outputC->time_remaining() > FIVE_SECONDS.count()) ) {
               m_outputC->slow_flash_stop_button();
            }

        }

    }

}

void MainWindow::fast_flash()
{
    auto FIVE_SECONDS = 5000ms;

    auto current_time = m_audio_tool.get_tick_count();


    // Output A
    if (m_outputA->panel_status() == OATS::PanelStatus::CUED &&
        m_outputA->start_trigger_tick_stamp() > 0 )
    {
        auto tick_count_diff_OPA = m_outputA->start_trigger_tick_stamp() - current_time;

        if ( (tick_count_diff_OPA < FIVE_SECONDS.count()) && (tick_count_diff_OPA > 0) )
        {
            m_outputA->fast_flash_play_button(OATS::ButtonFlashColor::GREEN);
        }
    } else {
        if (m_outputA->panel_status() == OATS::PanelStatus::PLAYING){
            if ( (m_outputA->time_remaining() < FIVE_SECONDS.count() ) &&
                 ( m_outputA->time_remaining() > 0 ) ) {
                m_outputA->fast_flash_stop_button();
            }
        }
    }

    // Output B
    if (m_outputB->panel_status() == OATS::PanelStatus::CUED &&
        m_outputB->start_trigger_tick_stamp() > 0)
    {
        auto tick_count_diff_OPB = m_outputB->start_trigger_tick_stamp() - current_time;

        if ( (tick_count_diff_OPB < FIVE_SECONDS.count()) && (tick_count_diff_OPB > 0) ){
            m_outputB->fast_flash_play_button(OATS::ButtonFlashColor::GREEN);
        }
    } else {
        if (m_outputB->panel_status() == OATS::PanelStatus::PLAYING){
            if ((m_outputB->time_remaining() < FIVE_SECONDS.count()) &&
                (m_outputB->time_remaining() > 0) ){
                m_outputB->fast_flash_stop_button();
            }
        }
    }

    // Output C
    if (m_outputC->panel_status() == OATS::PanelStatus::CUED)
    {
        auto tick_count_diff_OPC = m_outputC->start_trigger_tick_stamp() - current_time;

        if ((tick_count_diff_OPC < FIVE_SECONDS.count()) &&
            (tick_count_diff_OPC > 0) ){
            m_outputC->fast_flash_play_button(OATS::ButtonFlashColor::GREEN);
        }
        else {
            if (m_outputC->panel_status() == OATS::PanelStatus::PLAYING){
                if ((m_outputC->time_remaining() < FIVE_SECONDS.count()) &&
                    (m_outputC->time_remaining() > 0)){
                    m_outputC->fast_flash_stop_button();
                }
            }
        }


    }
}

void MainWindow::count_down()
{
    auto trigger_ticker = m_audio_tool.get_tick_count();

    switch (m_outputA->panel_status())
    {
    case OATS::PanelStatus::WAITING:
        break;
    case OATS::PanelStatus::CUED:
        break;

    case OATS::PanelStatus::PLAYING: {

        if (m_outputA->panel_status()== OATS::PanelStatus::PAUSED)
            return;

        long long remaining = 0;
        long long elapsed = 0;
        double  audio_duration = m_outputA->schedule_item()->audio()->playable_duration();

        if (m_outputA->pause_tick_stamp() > 0 ) {
            elapsed =  m_outputA->pause_tick_stamp() - m_outputA->start_tick_stamp();
            m_outputA->set_start_tick_stamp(trigger_ticker-elapsed);
            m_outputA->set_pause_tick_stamp(0);

        } else {
            elapsed = trigger_ticker - m_outputA->start_tick_stamp();
        }

        if (m_outputA->forced_fade_out())
        {
          remaining  = m_outputA->forced_fade_duration() - OATS::FORCED_FADE_OUT_COUNT_DOWN;
          m_outputA->set_forced_fade_duration(remaining);

        } else {
            remaining  = audio_duration - elapsed;
        }

        if ( elapsed < m_outputA->schedule_item()->audio()->intro_marker()->value() )
        {
            // Intro is still in progress
            auto duration_seconds = (int)(m_outputA->schedule_item()->audio()->intro_marker()->value() - elapsed)/100;
            int ds_u1 = (int)duration_seconds/10;
            int ds_u2 = duration_seconds % 10;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputA->set_cue_time_string(cue_string);
            m_outputA->set_progress_bar_background(OATS::ProgressBarBGColor::RED);

            m_outputA->update_progress_bar( 100 - round(( ((float)(m_outputA->schedule_item()->audio()->intro_marker()->value() - elapsed ) /
                                     m_outputA->schedule_item()->audio()->intro_marker()->value()) * 100 )
                    ) );

        } else if ( remaining < m_outputA->schedule_item()->audio()->fade_out_marker()->value() &&
                    !m_outputA->forced_fade_out()) {

            int duration_seconds = (int)remaining / 1000;
            int ds_u1 = (int)duration_seconds / 60;
            int ds_u2 = duration_seconds % 60;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputA->set_cue_time_string(cue_string);
            m_outputA->set_progress_bar_background(OATS::ProgressBarBGColor::GREEN);

            if (m_outputA->schedule_item()->audio()->fade_out_marker()->value() > 0) {
                m_outputA->update_progress_bar(
                            100 - round( ((float)m_outputA->time_remaining() /
                                          m_outputA->schedule_item()->audio()->fade_out_marker()->value()
                                          ) * 100 )
                            );
            }

        } else {

            int duration_seconds = (int)remaining / 1000;
            int ds_u1 = (int)duration_seconds / 60;
            int ds_u2 = duration_seconds % 60;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputA->set_cue_time_string(cue_string);

            m_outputA->set_progress_bar_background(OATS::ProgressBarBGColor::BLUE);

            /*
            // Chunck Color!!!!!
            if (m_outputA->schedule_item()->audio().fade_out() > 0) {
                m_outputA->set_progress_bar_background();
            } else {
                m_outputA->set_progress_bar_background();
            }
            */

            m_outputA->update_progress_bar(100 - round(  ((float)m_outputA->time_remaining() /
                                 (audio_duration - m_outputA->schedule_item()->audio()->intro_marker()->value()) ) * 100 ) );
        }

    }
    break;

    case OATS::PanelStatus::STOP:
        calculate_trigger_times();
        break;

    }

    // Output B
    switch (m_outputB->panel_status())
    {
     case OATS::PanelStatus::WAITING:
        break;
     case OATS::PanelStatus::CUED:
        break;
     case OATS::PanelStatus::PLAYING:
      {
         if (m_outputB->panel_status() == OATS::PanelStatus::PAUSED)
             return;

         long long remaining = 0;
         long long elapsed = 0;
         double  audio_duration = m_outputB->schedule_item()->audio()->playable_duration();

         if (m_outputB->forced_fade_out()){

            remaining  = m_outputB->forced_fade_duration() - OATS::FORCED_FADE_OUT_COUNT_DOWN;
            m_outputB->set_forced_fade_duration(remaining);

         } else {

            if (m_outputB->pause_tick_stamp() > 0 )
            {
                elapsed =  m_outputB->pause_tick_stamp() - m_outputB->start_tick_stamp();
                m_outputB->set_start_tick_stamp(trigger_ticker-elapsed);
                m_outputB->set_pause_tick_stamp(0);

            } else {

                elapsed = trigger_ticker -  m_outputB->start_tick_stamp();

            }

             remaining  = audio_duration - elapsed;
         }


        if ( elapsed < m_outputB->schedule_item()->audio()->intro_marker()->value() ){
            // intro is still in progress
            auto duration_seconds = (int)(m_outputB->schedule_item()->audio()->intro_marker()->value() - elapsed)/100;
            int ds_u1 = (int)duration_seconds/10;
            int ds_u2 = duration_seconds % 10;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputB->set_cue_time_string(cue_string);
            m_outputB->set_progress_bar_background(OATS::ProgressBarBGColor::RED);

            m_outputB->update_progress_bar(
                        100 - round(((float)(m_outputB->schedule_item()->audio()->intro_marker()->value() - elapsed ) /
                                     m_outputB->schedule_item()->audio()->intro_marker()->value()) * 100 )
                    );
        } else if ( remaining < m_outputB->schedule_item()->audio()->fade_out_marker()->value() &&
                   !m_outputB->forced_fade_out() ) {
            int duration_seconds = (int)remaining / 1000;
            int ds_u1 = (int)duration_seconds / 60;
            int ds_u2 = duration_seconds % 60;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputB->set_cue_time_string(cue_string);
            m_outputB->set_progress_bar_background(OATS::ProgressBarBGColor::GREEN);

            if (m_outputB->schedule_item()->audio()->fade_out_marker()->value() > 0) {
                m_outputB->update_progress_bar(
                            100 - round( ((float)m_outputB->time_remaining() /
                                          m_outputB->schedule_item()->audio()->fade_out_marker()->value()
                                          ) * 100 )
                            );
            }
        } else {
            int duration_seconds = (int)remaining / 1000;
            int ds_u1 = (int)duration_seconds / 60;
            int ds_u2 = duration_seconds % 60;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputB->set_cue_time_string(cue_string);

            m_outputB->set_progress_bar_background(OATS::ProgressBarBGColor::BLUE);

            // Chunck Color!!!!!
            /*
            if (m_outputA->schedule_item()->audio().fade_out() > 0) {
                m_outputA->set_progress_bar_background();
            } else {
                m_outputA->set_progress_bar_background();
            }
            */

            m_outputB->update_progress_bar(100 - round( ((float)m_outputB->time_remaining() /
                                      (audio_duration -
                                       m_outputB->schedule_item()->audio()->intro_marker()->value()) ) * 100 ) );

        }
      }
      break;
    case OATS::PanelStatus::STOP:
        calculate_trigger_times();
        break;

    }

    // Output C

    switch (m_outputC->panel_status())
    {
    case OATS::PanelStatus::WAITING:
        break;
    case OATS::PanelStatus::CUED:
        break;
    case OATS::PanelStatus::PLAYING:
    {
        if (m_outputC->panel_status() == OATS::PanelStatus::PAUSED)
            return;

        long long remaining = 0;
        long long elapsed = 0;

        double audio_duration = m_outputC->schedule_item()->audio()->playable_duration();

        if (m_outputC->forced_fade_out()) {
            remaining = m_outputC->forced_fade_duration() - OATS::FORCED_FADE_OUT_COUNT_DOWN;
            m_outputC->set_forced_fade_duration(remaining);
        } else {

            if (m_outputC->pause_tick_stamp() > 0 )
            {
                elapsed	= m_outputC->pause_tick_stamp() - m_outputC->start_tick_stamp();
                m_outputC->set_start_tick_stamp(trigger_ticker - elapsed);
                m_outputC->set_pause_tick_stamp(0);

            } else {

                elapsed = trigger_ticker - m_outputC->start_tick_stamp();

            }


            remaining = audio_duration - elapsed;
        }



        if ( elapsed < m_outputC->schedule_item()->audio()->intro_marker()->value() )
        {
            // intro is still in progress
            auto duration_seconds = (int)(m_outputC->schedule_item()->audio()->intro_marker()->value() - elapsed)/100;
            int ds_u1 = (int)duration_seconds / 10;
            int ds_u2 = duration_seconds % 10;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                                   .arg(ds_u2, 2, 10, QChar('0'));
            m_outputC->set_cue_time_string(cue_string);
            m_outputC->set_progress_bar_background(OATS::ProgressBarBGColor::RED);

            m_outputC->update_progress_bar( 100 - round(( ((float)(m_outputC->schedule_item()->audio()->intro_marker()->value() - elapsed ) /
                                     m_outputC->schedule_item()->audio()->intro_marker()->value()) * 100 )
                    ) );

        } else if ( remaining < m_outputC->schedule_item()->audio()->fade_out_marker()->value() &&
                     !m_outputC->forced_fade_duration() )
        {
            int duration_seconds = (int)remaining / 1000;
            int ds_u1 = (int)duration_seconds / 60;
            int ds_u2 = duration_seconds % 60;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputC->set_cue_time_string(cue_string);
            m_outputC->set_progress_bar_background(OATS::ProgressBarBGColor::GREEN);

            if (m_outputC->schedule_item()->audio()->fade_out_marker()->value() > 0) {
                m_outputC->update_progress_bar(
                            100 - round( ((float)m_outputC->time_remaining() /
                                          m_outputC->schedule_item()->audio()->fade_out_marker()->value()
                                          ) * 100 )
                            );
            }

        } else {

            int duration_seconds = (int)remaining / 1000;
            int ds_u1 = (int)duration_seconds / 60;
            int ds_u2 = duration_seconds % 60;
            QString cue_string = QString("%1:%2").arg(ds_u1, 2, 10, QChar('0'))
                                                 .arg(ds_u2, 2, 10, QChar('0'));
            m_outputC->set_cue_time_string(cue_string);

            //m_outputC->set_progress_bar_background(OATS::ProgressBarBGColor::BLUE);

            /*
            // Chunck Color!!!!!
            if (m_outputA->schedule_item()->audio().fade_out() > 0) {
                m_outputA->set_progress_bar_background();
            } else {
                m_outputA->set_progress_bar_background();
            }
            */

            m_outputC->update_progress_bar(100 - round(  ((float)m_outputC->time_remaining() /
                                 (audio_duration -
                                  m_outputC->schedule_item()->audio()->intro_marker()->value()) ) * 100 )
                    );
        }
    }
    break;

    case OATS::PanelStatus::STOP:
        calculate_trigger_times();
        break;


        }

}

void MainWindow::status_timer()
{
    int elapsed{0};
    int remaining{0};
    auto trigger_ticker = m_audio_tool.get_tick_count();

    // Timer health: loop lag (GUI thread blocked) and wall-clock jumps
    {
        const qint64 wall = QDateTime::currentMSecsSinceEpoch();
        if (m_last_status_tick > 0) {
            const long long steady_delta = trigger_ticker - m_last_status_tick;
            const long long wall_delta = wall - m_last_status_wall;
            m_lag_max_ms = std::max(m_lag_max_ms, steady_delta);
            if (steady_delta > 200)
                log_warn(QString("TIMER_LAG expected_ms=25 actual_ms=%1").arg(steady_delta));
            if (std::llabs(wall_delta - steady_delta) > 2000)
                log_warn(QString("CLOCK_JUMP wall_delta_ms=%1 steady_delta_ms=%2").arg(wall_delta).arg(steady_delta));
        }
        m_last_status_tick = trigger_ticker;
        m_last_status_wall = wall;
    }

    // Check if hour has changed, highlight hour header
    if (m_current_hour != QTime::currentTime().hour()){
        highlight_current_hour_header();
        m_current_hour = QTime::currentTime().hour();
        log_info(QString("HOUR_CHANGE now=%1 loaded_until=%2 items=%3")
                     .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"))
                     .arg(m_loaded_until.toString("yyyy-MM-dd HH:mm"))
                     .arg(m_schedule_items.size()));
        ensure_horizon(true);
        const QDateTime now = QDateTime::currentDateTime();
        m_hour_jump_pending = QDateTime(now.date(), QTime(now.time().hour(), 0, 0));
        m_hour_jump_last_reason.clear();
    }

    // Top-of-hour jump: tried on every tick until it is done or there is nothing to do.
    // A crossfade or a cue that is still settling at the exact second no longer loses it.
    if (m_hour_jump_pending.isValid()) {
        const qint64 waited_s = m_hour_jump_pending.secsTo(QDateTime::currentDateTime());
        if (jump_to_new_hour(m_hour_jump_pending)) {
            m_hour_jump_pending = QDateTime();
        } else if (waited_s > HOUR_JUMP_WINDOW_SECS || waited_s < 0) {
            log_warn(QString("HOUR_JUMP_GAVE_UP hour=%1 last_reason=%2")
                         .arg(m_hour_jump_pending.toString("yyyy-MM-dd HH:mm"))
                         .arg(m_hour_jump_last_reason));
            m_hour_jump_pending = QDateTime();
        }
    }

    // Keep enough schedule loaded ahead (rate limited inside; cheap when nothing to do)
    ensure_horizon();


    switch (m_outputA->panel_status())
    {
     case OATS::PanelStatus::STOP:
        m_outputA->set_start_trigger_tick_stamp(-1);
        break;
     case OATS::PanelStatus::WAITING:
        m_outputA->set_start_trigger_tick_stamp(-1);
        break;
     case OATS::PanelStatus::CUED:

        if ( m_outputA->start_trigger_tick_stamp() > -1 &&
             m_outputA->start_trigger_tick_stamp() <= (trigger_ticker) )
        {
            hand_over(m_outputB);   // MIX fades B out, anything else stops it

            play_audio(m_outputA);
        }
        // Do some outputC stuff
        break;

     case OATS::PanelStatus::PLAYING:
            //fade_audio(m_outputA);
         if (m_outputA->panel_status() == OATS::PanelStatus::PAUSED)
                return;

          if (m_outputA->start_tick_stamp() > 0)
          {
              if (m_outputA->forced_fade_out()){
                  elapsed = trigger_ticker - m_outputA->start_tick_stamp();
                  remaining = m_outputA->forced_fade_stamp() - OATS::FORCED_FADE_OUT_STATUS_COUNT;
                  if (remaining < 0)
                      remaining = 0;

                  m_outputA->set_forced_fade_stamp(remaining);

              } else {

                  if (m_outputA->pause_tick_stamp() > 0)
                  {
                     elapsed =  m_outputA->pause_tick_stamp() - m_outputA->start_tick_stamp();
                     m_outputA->set_start_tick_stamp(trigger_ticker - elapsed);
                     m_outputA->set_pause_tick_stamp(0);

                  }else {
                      elapsed = trigger_ticker - m_outputA->start_tick_stamp();
                  }

                  remaining = m_outputA->schedule_item()->audio()->playable_duration() - elapsed;


              }

              m_outputA->set_time_remaining(remaining);


            if ( (remaining <= 0) || (m_outputA->start_tick_stamp() < 0) ) {
                stop_audio(m_outputA);
            }

          }
    }

    // Output B

    switch(m_outputB->panel_status())
    {
     case OATS::PanelStatus::STOP:
        m_outputB->set_start_trigger_tick_stamp(-1);
        break;
     case OATS::PanelStatus::WAITING:
        m_outputB->set_start_trigger_tick_stamp(-1);
        break;
     case OATS::PanelStatus::CUED:
        if (m_outputB->start_trigger_tick_stamp() > -1  &&
            m_outputB->start_trigger_tick_stamp() <= (trigger_ticker) )
        {
            // Each output has its own stream now: MIX fades A out, anything else stops it
            hand_over(m_outputA);

            play_audio(m_outputB);
        }
        break;

     case OATS::PanelStatus::PLAYING:
         if (m_outputB->panel_status() == OATS::PanelStatus::PAUSED)
             return;

         if (m_outputB->start_tick_stamp() > 0)
         {
             if (m_outputB->forced_fade_out()){
                 elapsed = trigger_ticker - m_outputB->start_tick_stamp();
                 remaining = m_outputB->forced_fade_stamp() - OATS::FORCED_FADE_OUT_STATUS_COUNT;
                 if (remaining < 0)
                     remaining = 0;

                     m_outputB->set_forced_fade_stamp(remaining);

             } else {

                 if (m_outputB->pause_tick_stamp() > 0) {
                     elapsed =  m_outputB->pause_tick_stamp() - m_outputB->start_tick_stamp();
                     m_outputB->set_start_tick_stamp(trigger_ticker-elapsed);
                     m_outputB->set_pause_tick_stamp(0);
                 } else {
                     elapsed = trigger_ticker - m_outputB->start_tick_stamp();
                 }

                 remaining = m_outputB->schedule_item()->audio()->playable_duration() - elapsed;

             }

            m_outputB->set_time_remaining(remaining);


            if ((remaining <= 0) || (m_outputB->start_tick_stamp() < 0))
            {
                stop_audio(m_outputB);
            }

         }
    }


    // Output C

    switch(m_outputC->panel_status())
    {
       case OATS::PanelStatus::STOP:
        m_outputC->set_start_trigger_tick_stamp(-1);
        break;

       case OATS::PanelStatus::WAITING:
        m_outputC->set_start_trigger_tick_stamp(-1);
        break;

       case OATS::PanelStatus::CUED:
        break;

       case OATS::PanelStatus::PLAYING:
           if (m_outputC->panel_status() == OATS::PanelStatus::PAUSED)
               return;

           if (m_outputC->start_tick_stamp() > 0)
           {
               if (m_outputC->forced_fade_out()){
                   elapsed = trigger_ticker - m_outputC->start_tick_stamp();

                   remaining = m_outputC->forced_fade_stamp() - OATS::FORCED_FADE_OUT_STATUS_COUNT;

                   if (remaining < 0)
                       remaining = 0;

                   m_outputC->set_forced_fade_stamp(remaining);

               } else {

                   if (m_outputC->pause_tick_stamp() > 0)
                   {
                       elapsed =  m_outputC->pause_tick_stamp() - m_outputC->start_tick_stamp();
                       m_outputC->set_start_tick_stamp(trigger_ticker - elapsed);
                       m_outputC->set_pause_tick_stamp(0);

                   }else {
                       elapsed = trigger_ticker - m_outputC->start_tick_stamp();
                   }

                   remaining = m_outputC->schedule_item()->audio()->playable_duration() - elapsed;
               }

               m_outputC->set_time_remaining(remaining);

               if ( (remaining <= 0) || (m_outputC->start_tick_stamp() < 0) ) {
                   //stop_audio(m_outputC);   // TODO: Investigate this issue: This stop, stops everything!!
               }

           }

    }

    if (m_keep_current) {

       //qDebug() << "Keep current is TRUE.";
        go_current();
    }

}

void MainWindow::on_calc_time_stats()
{
    calculate_time_stats();
}


int MainWindow::index_of(int item_ref)
{
    auto it = std::find_if(m_schedule_items.begin(), m_schedule_items.end(),
                           FindByRef(item_ref));
    if (it != m_schedule_items.end()){
        return std::distance(m_schedule_items.begin(), it);
    }else{
        return -1;
    }
}

int MainWindow::next_output_panel_id(int current_panel_id)
{
    return ((current_panel_id+1) <= m_output_panels.size()-1 ? ++current_panel_id : --current_panel_id);
}

OATS::OutputPanel* MainWindow::find_output_panel(int panel_id)
{
    for (auto const& panel : m_output_panels){
        if (panel->id() == panel_id)
            return panel.get();
    }

    return nullptr;
}

// Next item to cue after `current_item`, chosen by broadcast order (never by comparing
// times, which breaks at midnight and when playout runs late or early).
// Skips headers, played items, items in error and anything already playing.
// If the end of the loaded schedule is reached, more schedule is loaded and the search
// is repeated once. Returns nullptr if there is nothing to cue.
OATS::ScheduleItem* MainWindow::find_next_schedule_item(OATS::ScheduleItem* current_item)
{
    if (current_item == nullptr)
        return nullptr;

    auto cueable = [&](OATS::ScheduleItem* si) {
        return si != nullptr && si != current_item && si->audio() != nullptr
               && si->schedule_type() != OATS::ScheduleType::HOUR_HEADER
               && si->item_status() != OATS::ItemStatus::ERROR_01
               && si->item_status() != OATS::ItemStatus::PLAYED
               && si->item_status() != OATS::ItemStatus::PLAYING
               && si->transition_type() != OATS::TransitionType::SKIP;
    };

    auto search = [&]() -> OATS::ScheduleItem* {
        const int n = static_cast<int>(m_schedule_items.size());
        const int head = head_index();
        if (n == 0 || head < 0)
            return nullptr;

        const int current = index_of(current_item->schedule_ref());

        if (current < 0) {
            // Nothing from the list is current yet (start-up): take the first unplayed
            // item that has not already finished according to the plan.
            const QDateTime now = QDateTime::currentDateTime();
            OATS::ScheduleItem* first_unplayed = nullptr;
            for (int k = 0; k < n; ++k) {
                auto si = m_schedule_items[(head + k) % n].get();
                if (!cueable(si))
                    continue;
                if (first_unplayed == nullptr)
                    first_unplayed = si;
                const QDateTime ends = si->planned_start().addMSecs(
                    static_cast<qint64>(si->audio()->playable_duration()));
                if (!si->planned_start().isValid() || ends > now)
                    return si;
            }
            return first_unplayed;
        }

        // Walk forward in broadcast order; reaching the head means the end of the schedule
        for (int k = 1; k < n; ++k) {
            const int idx = (current + k) % n;
            if (idx == head)
                break;
            auto si = m_schedule_items[idx].get();
            if (cueable(si))
                return si;
        }
        return nullptr;
    };

    auto next = search();

    if (next == nullptr) {
        ensure_horizon(true);
        next = search();
    }

    return next;
}

void MainWindow::cue_commercial_item(OATS::ScheduleItem* next_schedule_item,
                                     OATS::OutputPanel* next_output_panel)
{

    //set_commercial_items_filepath(next_schedule_item->id());

    if (!can_cue_on(next_schedule_item, next_output_panel))
        return;

    next_schedule_item->set_item_status(OATS::ItemStatus::CUED);
    next_output_panel->cue_item(next_schedule_item);
    next_output_panel->set_panel_status(OATS::PanelStatus::CUED);

    m_current_cued_item.item = next_schedule_item;

    auto comm_duration = get_comm_duration(next_schedule_item->id());

    auto duration_seconds = (int)comm_duration/1000;
    auto intro_seconds = 0;
    auto fade_seconds = 0;

    int is_u1 = (int)intro_seconds/60;
    int is_u2 = intro_seconds % 60;

    int ds_u1 = (int)duration_seconds/60;
    int ds_u2 = duration_seconds % 60;

    int fs_u1 = (int)fade_seconds/60;
    int fs_u2 = fade_seconds % 60;

    QString cue_string = QString("%1:%2 / %3:%4 / %5:%6").arg(is_u1, 2, 10, QChar('0'))
                                                         .arg(is_u2, 2, 10, QChar('0'))
                                                         .arg(ds_u1, 2, 10, QChar('0'))
                                                         .arg(ds_u2, 2, 10, QChar('0'))
                                                         .arg(fs_u1, 2, 10, QChar('0'))
                                                         .arg(fs_u2, 2, 10, QChar('0'));
    next_output_panel->set_cue_time_string(cue_string);

    next_output_panel->update_progress_bar(0);

    if (next_schedule_item->audio()->intro_marker()->value() > 0) {
        next_output_panel->set_progress_bar_background(OATS::ProgressBarBGColor::RED);
    } else {
        next_output_panel->set_progress_bar_background(OATS::ProgressBarBGColor::BLUE);
    }

    calculate_trigger_times();

    // TODO: Cache all commercial audio items
//    queue_for_caching(next_schedule_item->audio());

}

void MainWindow::cue_schedule_item(OATS::ScheduleItem* next_schedule_item, OATS::OutputPanel* next_output_panel)
{
    //set_scheduled_item_filepath(next_schedule_item);  // TODO: Future enhancement - cache audio

    if (!can_cue_on(next_schedule_item, next_output_panel))
        return;

    next_schedule_item->set_item_status(OATS::ItemStatus::CUED);
    next_output_panel->cue_item(next_schedule_item);
    next_output_panel->set_panel_status(OATS::PanelStatus::CUED);

    m_current_cued_item.item = next_schedule_item;

    auto duration_seconds = (int)(next_schedule_item->audio()->playable_duration()/1000);

    auto intro_seconds = (int)next_schedule_item->audio()->intro_marker()->value()/1000;
    auto fade_seconds = (int)next_schedule_item->audio()->fade_delay_marker()->value()/1000;

    int is_u1 = (int)intro_seconds/60;
    int is_u2 = intro_seconds % 60;

    int ds_u1 = (int)duration_seconds/60;
    int ds_u2 = duration_seconds % 60;

    int fs_u1 = (int)fade_seconds/60;
    int fs_u2 = fade_seconds % 60;

    QString cue_string = QString("%1:%2 / %3:%4 / %5:%6").arg(is_u1, 2, 10, QChar('0'))
                                                         .arg(is_u2, 2, 10, QChar('0'))
                                                         .arg(ds_u1, 2, 10, QChar('0'))
                                                         .arg(ds_u2, 2, 10, QChar('0'))
                                                         .arg(fs_u1, 2, 10, QChar('0'))
                                                         .arg(fs_u2, 2, 10, QChar('0'));
    next_output_panel->set_cue_time_string(cue_string);

    next_output_panel->update_progress_bar(0);

    if (next_schedule_item->audio()->intro_marker()->value() > 0) {
        next_output_panel->set_progress_bar_background(OATS::ProgressBarBGColor::RED);
    } else {
        next_output_panel->set_progress_bar_background(OATS::ProgressBarBGColor::BLUE);
    }

    calculate_trigger_times();

    display_schedule();

    //queue_for_caching(next_schedule_item->audio());

}

/*
void MainWindow::set_commercial_items_filepath(int schedule_id)
{
    auto comm_breaks = m_comm_breaks[schedule_id];
    for (auto& comm_break: comm_breaks){
        qDebug() << "Comm Break: "<< comm_break.filepath;
        std::string cached_audio_path =
            m_audio_cache_manager->get_cached_audio_path(comm_break.audio_id);

        // point the scheduled item filepath to audio cache filepath
        if (!cached_audio_path.empty())
            comm_break.filepath = QString::fromStdString(cached_audio_path);
    }

}
*/

void MainWindow::set_scheduled_item_filepath(OATS::ScheduleItem* schedule_item)
{
    std::string cache_audio_filepath =
            m_audio_cache_manager->get_cached_audio_path(schedule_item->audio()->id());

    // point the scheduled item filepath to audio cache filepath
    if (!cache_audio_filepath.empty())
        schedule_item->audio()->set_file_path(cache_audio_filepath);
}
void MainWindow::set_cache_last_play_dtime(OATS::ScheduleItem* schedule_item)
{
    m_audio_cache_manager->set_cache_audio_last_play_dtime(schedule_item->audio()->id());
}


int MainWindow::calculate_yield_contribution(OATS::ScheduleItem* item)
{
    return 0;
}

void MainWindow::calculate_trigger_times()
{
    assert(m_outputA != nullptr);
    assert(m_outputB != nullptr);

    if (m_current_playing_item.item == nullptr || m_current_playing_item.item->audio() == nullptr)
        return;

    long long current_play_start_time{0};

    // Which output the current item is really on. The item's play_channel label can be
    // re-assigned by recompute_time(); after a skip or dead-air recovery it then pointed
    // at the wrong output, the start trigger went to the playing output instead of the
    // cued one, and automatic playout stopped.
    const bool current_on_a = (m_current_playing_item.output_panel != nullptr)
                                  ? (m_current_playing_item.output_panel == m_outputA)
                                  : (m_current_playing_item.item->play_channel() == ChannelA);

    if (m_current_playing_item.item->item_status() == OATS::ItemStatus::PLAYING)
    {
        double audio_duration = m_current_playing_item.item->audio()->playable_duration();

        current_play_start_time = current_on_a ? m_outputA->start_tick_stamp()
                                               : m_outputB->start_tick_stamp();

        if (current_play_start_time <= 0)
            return;   // that output has not started: no trigger can be computed yet

        // Check if current playing item need to contribute to the Time Mark Yield
        int time_yield = calculate_yield_contribution(m_current_playing_item.item);

        if (time_yield > 0){

            if (time_yield > 500) {
                m_current_playing_item.item->audio()->set_duration(
                            (audio_duration - time_yield) +
                            (YIELD_FADE_DELAY - m_current_playing_item.item->audio()->fade_delay_marker()->value())
                            );
                m_current_playing_item.item->audio()->set_fade_delay_marker(YIELD_FADE_DELAY);
                m_current_playing_item.item->audio()->set_fade_out_marker(YIELD_FADE_OUT);
            }else{
                m_current_playing_item.item->audio()->set_duration( audio_duration - time_yield );

            }

        } // time_yield > 0

        compute_schedule_time();

        auto next_schedule_item = find_next_schedule_item(m_current_playing_item.item);

        long long drop_start_mark{-1};
        long long fade_start_mark{-1};
        long long track_start_mark{-1};
        int segue_interval{-1};

        if (next_schedule_item != nullptr && next_schedule_item->audio() != nullptr)
        {
            double next_audio_duration = next_schedule_item->audio()->playable_duration();

            if (m_current_playing_item.item->transition_type() == OATS::TransitionType::STOP)
            {
                drop_start_mark = -1;
                fade_start_mark = -1;
                track_start_mark= -1;

            }else if(m_current_playing_item.item->transition_type() == OATS::TransitionType::CUT){
                segue_interval = m_current_playing_item.item->audio()->extro_marker()->value() -
                                                             next_schedule_item->audio()->intro_marker()->value();

                track_start_mark = (current_play_start_time + audio_duration);  // - 500;
                fade_start_mark = -1; // Don't fade

            } else if (m_current_playing_item.item->transition_type() == OATS::TransitionType::MIX){
                segue_interval = (m_current_playing_item.item->audio()->extro_marker()->value() +
                                  next_schedule_item->audio()->intro_marker()->value()) -
                                  m_current_playing_item.item->audio()->fade_delay_marker()->value();

                if (m_current_playing_item.item->audio()->fade_delay_marker()->value() >
                                                       (next_audio_duration -
                                                        next_schedule_item->audio()->fade_delay_marker()->value() ) ){

                        m_current_playing_item.item->audio()->set_fade_delay_marker((next_audio_duration -
                                                                     next_schedule_item->audio()->fade_delay_marker()->value()) ); // - 500);
                }

                track_start_mark = (current_play_start_time + audio_duration) -
                                   m_current_playing_item.item->audio()->fade_delay_marker()->value();

                fade_start_mark = (current_play_start_time + audio_duration)-
                                   m_current_playing_item.item->audio()->fade_out_marker()->value();

              }

             // Do some drop item calculations
             drop_start_mark = -1;

             // Top of the hour: the first item of a new hour does not start before hh:00.
             // Mixes accumulate, so the hour used to begin up to ~30 s early. The last item
             // of the old hour now plays on past its mix point, up to its own end; if it ends
             // before hh:00 the new hour starts then (EARLY_START), so there is no dead air.
             if (track_start_mark > 0 && next_schedule_item->planned_start().isValid() &&
                 m_current_playing_item.item->planned_start().isValid()) {
                 const QDateTime np = next_schedule_item->planned_start();
                 const QDateTime next_hour(np.date(), QTime(np.time().hour(), 0, 0));
                 const qint64 ms_to_hour = QDateTime::currentDateTime().msecsTo(next_hour);
                 if (m_current_playing_item.item->planned_start() < next_hour && ms_to_hour > 0) {
                     const long long hour_tick = m_audio_tool.get_tick_count() + ms_to_hour;
                     const long long end_tick = current_play_start_time + static_cast<long long>(audio_duration);
                     const long long held = std::min(hour_tick, end_tick);
                     if (held > track_start_mark && m_hour_hold_logged_id != next_schedule_item->id()) {
                         m_hour_hold_logged_id = next_schedule_item->id();
                         log_info(QString("HOUR_HOLD next_sched_id=%1 hour=%2 held_ms=%3 until=%4")
                                      .arg(next_schedule_item->id())
                                      .arg(next_hour.toString("yyyy-MM-dd HH:mm"))
                                      .arg(held - track_start_mark)
                                      .arg(held == hour_tick ? "top_of_hour" : "end_of_item"));
                     }
                     if (held > track_start_mark) {
                         track_start_mark = held;
                         fade_start_mark = -1;
                     }
                 }
             }

            }


        if (current_on_a){
            m_outputB->set_start_trigger_tick_stamp(track_start_mark);
            m_outputB->set_fade_trigger_tick_stamp(fade_start_mark);
        }else{
            m_outputA->set_start_trigger_tick_stamp(track_start_mark);
            m_outputA->set_fade_trigger_tick_stamp(fade_start_mark);
        }

    }
}

void MainWindow::calculate_time_stats()
{
    int min = QTime::currentTime().minute();
    int sec = QTime::currentTime().second();
    int msec = QTime::currentTime().msec();

    // long msec_in_an_hour = 3600000;
    // long msec_in_a_minute = 60000;
    // long msec_in_a_second = 1000

    long hour_remaining = 3600000 - ((min * 60000) + (sec * 1000) + msec);

    long time_counter = 0.0;

    if (m_current_playing_item.item == nullptr || m_current_playing_item.item->audio() == nullptr)
        return;

    if (m_outputA == nullptr || m_outputB == nullptr || m_stats == nullptr)
        return;

    // (Crash fixed: the loop below used to read m_schedule_items[size()].)
    if (m_current_playing_item.item->play_channel() == ChannelA)
    {
        if (m_outputA->panel_status() == OATS::PanelStatus::PLAYING)
        {
            time_counter = m_outputA->time_remaining();

        }else if (m_outputA->panel_status() == OATS::PanelStatus::PLAYED){
            time_counter = 0;
        } else{

            time_counter = m_current_playing_item.item->audio()->playable_duration();
        }
    }

    if (m_current_playing_item.item->play_channel() == ChannelB){
        if (m_outputB->panel_status() == OATS::PanelStatus::PLAYING){
            time_counter = m_outputB->time_remaining();
        }else if (m_outputB->panel_status() == OATS::PanelStatus::PLAYED) {
            time_counter = 0;
        } else {
            time_counter = m_current_playing_item.item->audio()->playable_duration();
        }
    }

    if (m_current_playing_item.item->schedule_type() != OATS::ScheduleType::HOUR_HEADER) {
        if (m_current_playing_item.item->transition_type() == OATS::TransitionType::MIX){

            //TODO: Initialize audio in m_current_playing_item.item
            if ( m_current_playing_item.item->audio() != nullptr) {
                time_counter -= m_current_playing_item.item->audio()->fade_delay_marker()->value();
            }

        }
    }


    for (int i=std::max(0, m_current_playing_item.schedule_index+1); i < static_cast<int>(m_schedule_items.size()); ++i)
    {
        if (m_schedule_items[i]->schedule_type()== OATS::ScheduleType::HOUR_HEADER)
            break;
        if (m_schedule_items[i]->audio() == nullptr)
            continue;
        time_counter += m_schedule_items[i]->audio()->playable_duration();

        if (m_schedule_items[i]->transition_type() == OATS::TransitionType::MIX){
        time_counter -= m_schedule_items[i]->audio()->fade_delay_marker()->value();
        }

    }


    long music_remaining = time_counter;
    long talk_remaining = hour_remaining - music_remaining;

    music_remaining = (int)music_remaining / 1000;

    int m_r1 = (int)music_remaining / 60;
    int m_r2 = music_remaining % 60;

    hour_remaining = (int)hour_remaining / 1000;
    int h_r1 = (int)hour_remaining / 60;
    int h_r2 = hour_remaining % 60;

    talk_remaining = (int)talk_remaining / 1000;
    int t_r1 = (int)talk_remaining / 60;
    int t_r2 = talk_remaining % 60;

    QString music_remain_txt = QString("%1:%2")
                                   .arg( m_r1, 2, 10, QChar('0'))
                                   .arg(m_r2, 2, 10, QChar('0'));

    QString hour_remain_txt = QString("%1:%2")
                                  .arg(h_r1, 2, 10, QChar('0'))
                                  .arg(h_r2, 2, 10, QChar('0'));

    QString talk_remain_txt = QString("%1:%2")
                                  .arg(t_r1, 2, 10, QChar('0'))
                                  .arg(t_r2, 2, 10, QChar('0'));


    //auto time_stats = std::make_tuple(music_remain_txt, hour_remain_txt, talk_remain_txt);

    m_stats->setMusicRemaining(music_remaining);
    m_stats->setHourRemaining(hour_remaining);
    m_stats->setTalkTime(talk_remaining);


}

void MainWindow::play_audio(OATS::OutputPanel* op)
{
    if (op == nullptr || op->schedule_item() == nullptr || op->schedule_item()->audio() == nullptr)
        return;

    if (op->panel_status() == OATS::PanelStatus::CUED)
    {
        op->set_panel_status(OATS::PanelStatus::PLAYING);
        op->schedule_item()->set_item_status(OATS::ItemStatus::PLAYING);
        op->schedule_item()->set_play_start_time(QTime::currentTime());

        op->set_start_tick_stamp(m_audio_tool.get_tick_count());

        op->schedule_item()->notify();

        int grid_index = index_of(op->schedule_item()->schedule_ref());

        // This output's own player (A and B no longer share one stream)
        auto player = player_for(op);
        m_audio_meter->set_player(op->panel_name() == "B" ? m_audio_player_b : m_audio_player);
        m_operator_stopped = false;
        m_silence[op->panel_name()] = SilenceWatch{};

        if (op->schedule_item()->schedule_type() == OATS::ScheduleType::COMM)
        {
            // Never start a break on top of spots left over from a previous one
            player->clear_playlist();

            auto break_items = m_comm_breaks[op->schedule_item()->id()];

            for(auto& item : break_items)
            {
                QString base_filename = QString::fromStdString(m_audio_tool.make_audio_filename(item.audio_id));
                auto audio_file = item.filepath+ base_filename+ "."+ item.file_extension;

                item.base_filename = base_filename;

                QString msg = QString("Play Comm: OP: %1  :Audio: %2").arg(op->panel_name()).arg(audio_file);
                log_info(msg);

                player->append_playlist(grid_index,
                                                op->schedule_item()->id(),
                                                op->panel_name(),
                                                audio_file);
            }

            log_info("** Comm Playing Audio ** ");

            player->play_audio();

        }else{
            auto audio = op->schedule_item()->audio();

            //FIXME: full_audio_filename to read from cache
            QString audio_filepath = audio->full_audio_filename();

            QString msg = QString("Play: %1").arg(audio_filepath);
            log_info(msg);

            player->play_audio(audio_filepath);
        }

        // int grid_index = index_of(op->schedule_item()->schedule_ref());

        m_current_playing_item.output_panel = op;
        m_current_playing_item.item = op->schedule_item();

        m_current_playing_item.schedule_index = op->schedule_item()->index();
        m_current_playing_item.grid_index = grid_index;

        int next_id = next_output_panel_id(op->id());
        auto next_output_panel = find_output_panel(next_id);

        auto next_schedule_item = find_next_playable(op->schedule_item());

        if (next_schedule_item != nullptr && next_output_panel != nullptr &&
            m_current_playing_item.item != next_schedule_item)
        {
            // Set output channel for the next item
            next_schedule_item->set_play_channel(
                (op->schedule_item()->play_channel() == ChannelA) ? ChannelB : ChannelA);

            {

                if (next_schedule_item->schedule_type() == OATS::ScheduleType::COMM){
                        cue_commercial_item(next_schedule_item, next_output_panel);
                }else{
                        cue_schedule_item(next_schedule_item, next_output_panel);
                }
            }
        } else {
            log_error(QString("NO_NEXT_ITEM after sched_id=%1 time=%2 - nothing cued")
                          .arg(op->schedule_item()->id())
                          .arg(op->schedule_item()->schedule_time().toString("HH:mm:ss")));
        }

        if (grid_index >= 0 && grid_index < static_cast<int>(m_schedule_grid.size()))
            recompute_time(grid_index);

        // recompute_time() relabels channels by alternating rows; the item on air must
        // carry the output it is really on (used for triggers and the grid)
        op->schedule_item()->set_play_channel(op->panel_name() == "B" ? ChannelB : ChannelA);

        // Re-time everything after this item from the real start time, so the playlist
        // matches the clock again after a late start, a skip or a dead-air recovery
        retime_from(op->schedule_item(), op);

        // Triggers for the cued item, now that the current output and its start are known
        calculate_trigger_times();

        m_now_play_widget->setTitle(m_current_playing_item.item->audio()->title()->to_qstring());

        broadcast_player_mode(OATS::PlayerMode::Playing);

    }


}
void MainWindow::broadcast_player_mode(OATS::PlayerMode pm)
{
    for (auto const& grid_item : m_schedule_grid) {
        if (grid_item->schedule_item() != nullptr)
            grid_item->schedule_item()->update_player_mode(pm);
    }

    m_player_mode = pm;  //OATS::PlayerMode::Playing;
}

void MainWindow::stop_audio(OATS::OutputPanel* op)
{
    if (op == nullptr)
        return;

    const auto stopped_transition = (op->schedule_item() != nullptr)
                                        ? op->schedule_item()->transition_type()
                                        : OATS::TransitionType::STOP;

    if (op->schedule_item() != nullptr &&
        op->schedule_item()->item_status() == OATS::ItemStatus::PLAYING)
    {
        const long long played_ms = (op->start_tick_stamp() > 0)
                                        ? m_audio_tool.get_tick_count() - op->start_tick_stamp() : -1;
        {
            auto si = op->schedule_item();
            const long long dur_ms = (si->audio() != nullptr)
                                         ? static_cast<long long>(si->audio()->playable_duration()) : -1;
            const QDateTime end = QDateTime::currentDateTime();
            OATS::PlayoutLog::asrun({
                si->schedule_type() == OATS::ScheduleType::COMM ? "BREAK" : "ITEM",
                op->panel_name(), QString::number(si->id()), "",
                QString::number(si->audio() != nullptr ? si->audio()->id() : -1),
                si->planned_start().toString(Qt::ISODate),
                played_ms >= 0 ? end.addMSecs(-played_ms).toString(Qt::ISODateWithMs) : "",
                end.toString(Qt::ISODateWithMs),
                QString::number(played_ms), QString::number(dur_ms),
                (played_ms >= 0 && dur_ms > 0 && played_ms >= dur_ms - 2000) ? "COMPLETE" : "CUT",
                si->audio() != nullptr ? si->audio()->title()->to_qstring() : "",
                si->audio() != nullptr && si->schedule_type() != OATS::ScheduleType::COMM
                    ? si->audio()->full_audio_filename() : ""});
        }

        log_info(QString("ITEM_STOP out=%1 sched_id=%2 played_ms=%3 dur_ms=%4 trans=%5")
                     .arg(op->panel_name()).arg(op->schedule_item()->id()).arg(played_ms)
                     .arg(op->schedule_item()->audio() != nullptr
                              ? static_cast<long long>(op->schedule_item()->audio()->playable_duration()) : -1)
                     .arg(stoq(op->schedule_item()->transition_type_text())));

        op->set_panel_status(OATS::PanelStatus::PLAYED);
        op->set_start_trigger_tick_stamp(-1);
        op->set_fade_trigger_tick_stamp(-1);

        op->schedule_item()->set_play_date(QDate::currentDate());
        op->schedule_item()->set_play_time(QTime::currentTime());

        op->schedule_item()->set_item_status(OATS::ItemStatus::PLAYED);

        op->schedule_item()->notify();

        QString sched_id = QString("Schedule ID: %1").arg(QString::number(op->schedule_item()->id()));
        log_info(sched_id);

        set_cache_last_play_dtime(op->schedule_item());

        if (op->schedule_item()->schedule_type() == OATS::ScheduleType::COMM) {
           // mark_comm_as_played(op->schedule_item()->id());
        } else {
            op->schedule_item()->set_db_update_status(OATS::DBUpdateStatus::Ready);
        }
    }

    // Stop only this output's player (A and B used to share one stream)
    if (auto player = player_for(op); player != nullptr) {
        player->stop_play();
        player->clear_playlist();   // a stopped break must not leave spots queued
    }

    //display_schedule(ui->gridScroll->value()+1);
    display_schedule();

    op->reset_play_button();
    op->reset_stop_button();
    op->set_forced_fade_out(false);

    op->update_progress_bar(0);
    op->clear_panel();

    // A cue onto this output is deferred while it is still on air (fading out after a
    // MIX): now that it has stopped, cue the next item on it.
    if (op == m_outputA || op == m_outputB) {
        OATS::OutputPanel* other = (op == m_outputA) ? m_outputB : m_outputA;
        if (other != nullptr && other->panel_status() == OATS::PanelStatus::PLAYING &&
            op->panel_status() != OATS::PanelStatus::CUED)
            cue_item();
    }

    // With overlapping outputs the other one may already be on air: leave it alone
    const bool other_playing =
        (op != m_outputA && m_outputA != nullptr && m_outputA->panel_status() == OATS::PanelStatus::PLAYING) ||
        (op != m_outputB && m_outputB != nullptr && m_outputB->panel_status() == OATS::PanelStatus::PLAYING);

    if (!other_playing) {
        // m_play_mode_panel->update_ouput_status_label(OATS::PlayMode::Stop,"");
        m_now_play_widget->setTitle("");
        broadcast_player_mode(OATS::PlayerMode::Stop);

        // A STOP transition (scheduled or the operator's Stop button) is intentional
        // silence: the dead-air monitor must not restart playout.
        if (op->panel_name() != "C" && stopped_transition == OATS::TransitionType::STOP)
            m_operator_stopped = true;
    }

}

void MainWindow::fade_audio(OATS::OutputPanel* op)
{
    if (op == nullptr || op->schedule_item() == nullptr)
        return;

    if (op->schedule_item()->item_status() == OATS::ItemStatus::PLAYING)
    {
        auto FADE_DURATION = 3000;

        op->set_forced_fade_duration(FADE_DURATION);
        op->set_forced_fade_stamp(FADE_DURATION);
        op->set_forced_fade_out(true);

        if (op->panel_name() == "C") {
            m_jingle_player->fade_audio();
            return;
        }

        player_for(op)->fade_audio();
    }
}


void MainWindow::pause_audio(OATS::OutputPanel* op)
{
    if (op == nullptr || op->schedule_item() == nullptr)
        return;

    if (op->schedule_item()->item_status() == OATS::ItemStatus::PLAYING)
    {
        // TODO: Log this action

        op->set_panel_status(OATS::PanelStatus::PAUSED);
        op->schedule_item()->set_item_status(OATS::ItemStatus::PAUSED);

        op->set_pause_tick_stamp(m_audio_tool.get_tick_count());
        op->schedule_item()->notify();

        player_for(op)->pause_audio();

        // m_play_mode_panel->update_ouput_status_label(OATS::PlayMode::Paused,
        //                                              op->panel_name());

        //m_now_play_widget->setTitle(op->panel_name());

        display_schedule();

        broadcast_player_mode(OATS::PlayerMode::Pause);

    }
}

void MainWindow::pause_jingle(OATS::OutputPanel* op)
{
    if (op == nullptr || op->schedule_item() == nullptr)
        return;

    if (op->schedule_item()->item_status() == OATS::ItemStatus::PLAYING)
    {
        // TODO: Log this action

        op->set_panel_status(OATS::PanelStatus::PAUSED);
        op->schedule_item()->set_item_status(OATS::ItemStatus::PAUSED);

        op->set_pause_tick_stamp(m_audio_tool.get_tick_count());
        op->schedule_item()->notify();

        // m_play_mode_panel->update_ouput_status_label(OATS::PlayMode::Paused,
        //                                              op->panel_name());

        //m_now_play_widget->setTitle(op->panel_name());

        m_jingle_player->pause_audio();

        //display_schedule();

    }
}


void MainWindow::resume_audio(OATS::OutputPanel* op)
{
    if (op == nullptr || op->schedule_item() == nullptr || op->schedule_item()->audio() == nullptr)
        return;

    op->set_panel_status(OATS::PanelStatus::PLAYING);
    op->schedule_item()->set_item_status(OATS::ItemStatus::PLAYING);
    op->schedule_item()->set_play_start_time(QTime::currentTime());

    op->schedule_item()->notify();

    auto audio = op->schedule_item()->audio();

    //FIXME: full_audio_filename to read from cache
    std::string audio_filename = audio->full_audio_filename().toStdString();
    QString audio_file = QString::fromStdString(audio_filename);


    player_for(op)->resume_audio();
    display_schedule();

    QString msg = QString("Resume play: %1").arg(audio_file);
    log_info(msg);

    //m_play_mode_panel->update_ouput_status_label(OATS::PlayMode::Playing, op->panel_name());
    //m_now_play_widget->setTitle(op->panel_name());

}

void MainWindow::resume_jingle(OATS::OutputPanel* op)
{
    if (op == nullptr || op->schedule_item() == nullptr || op->schedule_item()->audio() == nullptr)
        return;

    op->set_panel_status(OATS::PanelStatus::PLAYING);
    op->schedule_item()->set_item_status(OATS::ItemStatus::PLAYING);
    op->schedule_item()->set_play_start_time(QTime::currentTime());

    op->schedule_item()->notify();

    auto audio = op->schedule_item()->audio();

    //FIXME: full_audio_filename to read from cache
    QString audio_filename = audio->full_audio_filename();

    QString msg = QString("Resume play: %1").arg(audio_filename);
    log_info(msg);

    m_jingle_player->resume_audio();
    // display_schedule();

}



void MainWindow::mark_comm_as_played(int schedule_id, const QString base_filename )
{
    // Was try_lock() + unconditional unlock(): unlocking a mutex this thread
    // does not hold is undefined behaviour.
    QMutexLocker locker(m_updatedb_mutex.get());

    log_info("* mark comm break item *");

    for (auto& comm_break : m_comm_breaks[schedule_id]) {

        log_info("Comm: "+comm_break.base_filename);

        // Skip spots already marked: the same spot can be booked twice in one break
        if (comm_break.base_filename == base_filename && !comm_break.break_played) {
            log_info("Mark: "+base_filename);
            comm_break.break_played = true;
            comm_break.db_persisted = false;
            comm_break.play_date = QDate::currentDate();
            comm_break.play_time = QTime::currentTime();
            comm_break.played_audio_id = m_audio_tool.filename_to_id(base_filename);
            break;
        }
    }

}

void MainWindow::update_item_status()
{
    // Runs from a timer. A DB exception escaping a Qt slot terminates the process,
    // so catch here and leave the record Ready: it is retried on the next tick.
    for (const auto& item : m_schedule_items ) {
        if (item->db_update_status() != OATS::DBUpdateStatus::Ready)
            continue;

        try {
            if (item->id() == -1 && item->item_status() == OATS::ItemStatus::PLAYED) {
                create_schedule_item(item);
            } else {
                update_item(item);
            }
            item->set_db_update_status(OATS::DBUpdateStatus::Done);
        } catch (DatabaseException& de) {
            log_error(QString("ASRUN_WRITE_FAILED sched_id=%1 ref=%2 error=\"%3\" (will retry)")
                          .arg(item->id()).arg(item->schedule_ref()).arg(stoq(de.errorMessage())));
            break;   // DB is likely down: stop this round, retry everything next tick
        } catch (...) {
            log_error(QString("ASRUN_WRITE_FAILED sched_id=%1 unknown exception (will retry)").arg(item->id()));
            break;
        }
    }
}


void MainWindow::create_schedule_item(const std::unique_ptr<OATS::ScheduleItem>& si)
{
    QString item_str = QString("Creating item...: %1").arg(si->audio()->title()->to_qstring());
    log_info(item_str);

    auto schedule = std::make_unique<Schedule>();

    int audio_id = si->audio()->id();

    schedule->set_audio(audio_id);
    schedule->set_schedule_hour(si->hour());
    schedule->set_schedule_date(si->schedule_date());
    schedule->set_schedule_time(si->schedule_time());
    schedule->set_schedule_item_type(si->schedule_type_to_db());
    schedule->set_auto_transition(OATS::ScheduleItem::transition_to_db(si->transition_type()));
    schedule->set_play_date(si->play_date());
    schedule->set_play_time(si->play_time());
    schedule->set_play_status(si->item_status_text());
    schedule->set_comment(si->comment());

    auto sched_model = std::make_unique<EntityDataModel>(
        std::make_shared<Schedule>()
        );
    sched_model->createEntity(std::move(schedule));

    update_audio_play_count(audio_id);
}

void MainWindow::update_item(const std::unique_ptr<OATS::ScheduleItem>& si)
{
    Schedule schedule;

    int audio_id = si->audio()->id();

    schedule.setId(si->id());
    schedule.set_audio(audio_id);
    schedule.set_schedule_date(si->schedule_date());
    schedule.set_schedule_hour(si->hour());
    // Write back the scheduler's planned time, not the recomputed display time
    schedule.set_schedule_time(si->planned_start().isValid() ? si->planned_start().time() : si->schedule_time());
    schedule.set_auto_transition(OATS::ScheduleItem::transition_to_db(si->transition_type()));
    schedule.set_play_date(si->play_date());
    schedule.set_play_time(si->play_time());
    schedule.set_play_status(si->item_status_text());
    schedule.set_schedule_item_type(si->schedule_type_to_db());
    schedule.set_comment(si->comment());

    auto sched_model = std::make_unique<EntityDataModel>(
        std::make_shared<Schedule>()
        );

    QString msg = QString("Updating schedule record for schedule ID: %1 Time: %2 ")
                      .arg(QString::number(si->id()))
                      .arg(si->play_time().toString("hh:mm:ss"));

    log_info(msg);

    sched_model->updateEntity(schedule);

    bool results = update_audio_play_count(audio_id);

}

bool MainWindow::update_audio_play_count(int audio_id)
{
    // Update Audio: increment field play_count
    std::ostringstream sql;
    sql << " Update rave_audio set play_count = COALESCE(play_count, 0) + 1"
        << " Where id = "+std::to_string(audio_id);

    log_info(QString("Updating audio record - audio ID: %1").arg(QString::number(audio_id)));
    EntityDataModel edm;
    try {
        edm.executeRawSQL(sql.str());
    } catch (DatabaseException& de) {
        // Play count is statistics only: log and carry on, never retry-loop on it
        log_error(QString("DB_ERROR play_count audio_id=%1: %2").arg(audio_id).arg(stoq(de.errorMessage())));
        return false;
    }

    return true;
}


void MainWindow::db_update_comm_break_play_status()
{
    QMutexLocker locker(m_updatedb_mutex.get());

    std::vector<int> break_ids;
    std::vector<CommBreak*> pending;     // marked persisted only after the DB commit

    std::string update_statement{""};

    for(auto& [break_id, commercials]: m_comm_breaks) {

        for(auto& comm: commercials) {

            if (comm.break_played && !comm.db_persisted) {

                std::string booking_status =" booking_status = 'PLAYED', ";
                std::string play_date = std::format(" play_date = '{}', ",
                                        comm.play_date.toString("yyyy-MM-dd").toStdString());
                std::string play_time = std::format(" play_time = '{}', ",
                                        comm.play_time.toString("HH:mm:ss").toStdString());
                std::string played_audio = std::format(" played_audio = {} ",
                                       std::to_string(comm.played_audio_id));
                std::string where_filter = std::format(" Where id = {}", comm.booking_id);

                std::ostringstream sql;

                sql << " Update rave_orderbooking set "
                    << booking_status
                    << play_date
                    << play_time
                    << played_audio
                    << where_filter
                    << ";";

                update_statement += sql.str();

                pending.push_back(&comm);
                break_ids.push_back(comm.booking_id);

            }
        }
    }

    if (break_ids.size() > 0) {

        EntityDataModel edm;
        try {
            edm.executeRawSQL(update_statement);
            for (auto* comm : pending)
                comm->db_persisted = true;
        } catch (DatabaseException& de) {
            // Proof-of-play must not be lost: leave db_persisted=false, retry next tick
            log_error(QString("PROOF_OF_PLAY_WRITE_FAILED bookings=%1 error=\"%2\" (will retry)")
                          .arg(stoq(join(break_ids, ",")))
                          .arg(stoq(de.errorMessage())));
        }

        update_statement = "";

        /*
        for (auto& b_id: break_ids){
            for(auto& comm : m_comm_breaks[b_id]){
                comm.db_persisted = true;
              }
        }
        */

    }

    //auto two_seconds = 2s;
    //m_updatedb_timer->start(two_seconds);

}

void MainWindow::print_comm_breaks()
{
    for(auto&[break_id, commercials]: m_comm_breaks){
        if (commercials.size() == 0)
            continue;
        for(auto& comm : commercials){
            if (comm.break_played){
                qDebug() << "Break ID: " << break_id;
                qDebug() << "-------------------------------------------------";
                qDebug() << "Booking ID: "<< comm.booking_id;
                qDebug() << "Schedule ID: "<< comm.schedule_id;
                qDebug() << "Book Hour: "<< comm.book_hour;
                qDebug() << "Book Time: "<< comm.book_time.toString("HH:mm");
                qDebug() << "Spot ID: "<< comm.spot_id;
                qDebug() << "Book HR: "<< comm.book_hour;
                qDebug() << "Break Played: "<< QVariant(comm.break_played).toString();
                qDebug() << "DB Persisted: "<< QVariant(comm.db_persisted).toString();
                qDebug() << "\n";
            }
        }
    }

}



void MainWindow::play_outputC(OATS::OutputPanel* op)
{
    if (op == nullptr || op->schedule_item() == nullptr || op->schedule_item()->audio() == nullptr)
        return;

    if (op->panel_status() == OATS::PanelStatus::PAUSED) {
        op->set_panel_status(OATS::PanelStatus::PLAYING);
        op->schedule_item()->set_item_status(OATS::ItemStatus::PLAYING);
        resume_jingle(op);
        return;
    }

    op->set_panel_status(OATS::PanelStatus::PLAYING);
    op->schedule_item()->set_item_status(OATS::ItemStatus::PLAYING);

    op->schedule_item()->set_play_start_time(QTime::currentTime());
    op->set_start_tick_stamp(m_audio_tool.get_tick_count());

//    op->schedule_item()->notify();

    QString audio_fullname = op->schedule_item()->audio()->full_audio_filename();

    int grid_index = index_of(op->schedule_item()->schedule_ref());

    // m_jingle_player->append_playlist(
    //               grid_index,
    //               op->schedule_item()->id(),
    //               JinglePlayoutChannel,
    //               audio_fullname);

    m_jingle_player->play_audio(audio_fullname);

}

void MainWindow::item_move_up(int schedule_ref, int grid_pos)
{
    if (grid_pos == 0)
        return;

    int index = index_of(schedule_ref);
    auto item_to_move = schedule_item(index);

    auto prev_si = schedule_item(index-1);

    if (item_to_move == nullptr || prev_si == nullptr)
        return;

    // Block going on top of a playing item
    if ((item_to_move->item_status() == OATS::ItemStatus::CUED) &&
        (prev_si->item_status() == OATS::ItemStatus::PLAYING)){

        QMessageBox::information(this, tr("OATS"),
                                 tr("Cannot move CUED item past a playing item."),
                                 QMessageBox::Ok);
        return;
    }

    std::iter_swap(m_schedule_items.begin()+index, m_schedule_items.begin()+(index-1));

    m_schedule_grid[grid_pos]->set_subject(schedule_item(index));
    m_schedule_grid[grid_pos-1]->set_subject(schedule_item(index-1));

    cue_item();

    recompute_time(0);

    // Set pointer links
    relink_item(index);
    relink_item(index_of(schedule_ref));

}

void MainWindow::item_move_down(int schedule_ref, int grid_pos)
{
    if (grid_pos+1 > MAX_GRID_ITEMS-1)
        return;

    int index = index_of(schedule_ref);

    auto item_to_move = schedule_item(index);

    auto next_index = index+1;

    if (item_to_move == nullptr || next_index >= static_cast<int>(m_schedule_items.size())-1)
        return;

    if (grid_pos < 0 || grid_pos+1 >= static_cast<int>(m_schedule_grid.size()))
        return;

    auto next_si = schedule_item(next_index);

    //auto temp_status = next_si->item_status();

    if (next_si->item_status() == OATS::ItemStatus::PLAYING) {
        item_to_move->set_item_status(OATS::ItemStatus::CUED);
    }

    std::iter_swap(m_schedule_items.begin()+index, m_schedule_items.begin()+(index+1));

    m_schedule_grid[grid_pos]->set_subject(schedule_item(index));
    m_schedule_grid[grid_pos+1]->set_subject(schedule_item(index+1));

    cue_item();

    recompute_time(0);

    // Set pointer links
    relink_item(index);
    relink_item(index_of(schedule_ref));


}

void MainWindow::make_item_current(int schedule_ref, int grid_pos)
{
    assert(m_outputA != nullptr);
    assert(m_outputB != nullptr);

    int index = index_of(schedule_ref);
    //auto si = schedule_item(index);

    if (grid_pos < 0 || grid_pos >= static_cast<int>(m_schedule_grid.size()))
        return;

    auto si = m_schedule_grid[grid_pos]->schedule_item();

    if (si == nullptr || si == blank_item() || si->audio() == nullptr)
        return;

    if (si->item_status() == OATS::ItemStatus::PLAYING)
        return;

    if (si->item_status() == OATS::ItemStatus::ERROR_01)
        return;

    if ( grid_pos < m_current_playing_item.grid_index)
    {
         if (m_current_playing_item.item->item_status()==OATS::ItemStatus::PLAYING) {
            QMessageBox::information(this, tr("OATS"),
                         tr("Cannot schedule past playing item"),
                         QMessageBox::Ok);
            return;
         }
    }

    if ((m_current_cued_item.item != nullptr) &&
        (m_current_cued_item.item->item_status() != OATS::ItemStatus::PLAYING) )
    {
        m_current_cued_item.item->set_item_status(OATS::ItemStatus::WAITING);
        m_current_cued_item.item->notify();
    }

    //set_scheduled_item_filepath(si); // TODO: Future enhancement - cache audio

    // This schedule item is the current item
    m_current_cued_item.item = si;

    QTime curr_time = QTime::currentTime();
    //int item_duration = si->audio()->duration()->value();
    int item_duration = si->audio()->playable_duration();

    si->set_schedule_time(QTime::currentTime());
    si->set_item_status(OATS::ItemStatus::CUED);
    si->set_schedule_time(curr_time);
    si->set_schedule_time(curr_time.addMSecs(item_duration));
    si->set_play_channel(ChannelA);
    si->notify();
    m_schedule_grid[grid_pos]->set_subject(si);

    QString cue_string = output_string(si);

    m_outputA->set_panel_status(OATS::PanelStatus::CUED);
    m_outputA->cue_item(si);
    m_outputA->set_cue_time_string(cue_string);

    int i = index_of(si->schedule_ref());
    si->set_play_channel(ChannelA);

    m_scrollbar_current_value = grid_pos;

    recompute_time(grid_pos);
    display_schedule(grid_pos, i);

    "Make Current- Title: Dear Malika Time: 17:04  Duration: ";
    QString msg = QString("Make current: %1 ");

}

void MainWindow::grid_clicked(int schedule_ref, int grid_pos)
{
    switch(m_control_page)
    {
      case ControlPage::Home:
        break;
      case ControlPage::Commercial:
        show_commercial(schedule_ref);
        break;
      case ControlPage::Segue:
        qDebug() << "Segue page ...";
        break;
      case ControlPage::Cart:
        qDebug() << "Cart page ... ";
        break;
      case ControlPage::Jingle:
        qDebug() << "Jingle page ...";
        break;
      case ControlPage::TrackInfo:
        show_track_info(schedule_ref);
        break;
      case ControlPage::Load:
        load_item(schedule_ref, grid_pos);
        break;
     default:
        qDebug() << "None-existance page";
    }
}

void MainWindow::delete_schedule_item(int schedule_ref, int grid_pos)
{
    int index = index_of(schedule_ref);

    auto si = schedule_item(index);

    if (si == nullptr)
        return;

    // We don't delete a played item!
    if (si->item_status()== OATS::ItemStatus::PLAYED)
        return;

    // We don't delete commercials and hour headers
    if (si->schedule_type()==OATS::ScheduleType::COMM ||
        si->schedule_type()==OATS::ScheduleType::HOUR_HEADER)
        return;

    auto it = std::find_if(m_schedule_items.begin(), m_schedule_items.end(),
                           [&](std::unique_ptr<OATS::ScheduleItem> const& item){return item->schedule_ref()==si->schedule_ref() ;});

    if (it == m_schedule_items.end())
        return;


    if (si->item_status()==OATS::ItemStatus::CUED ||
        si->item_status() == OATS::ItemStatus::WAITING)
    {
        // Clear every raw pointer to the item before it is destroyed
        if (m_outputA->schedule_item() == si)
            m_outputA->delete_cued_item();

        if (m_outputB->schedule_item() == si)
            m_outputB->delete_cued_item();

        if (m_current_cued_item.item == si)
            m_current_cued_item.item = nullptr;

        for (auto const& grid_item : m_schedule_grid) {
            if (grid_item->schedule_item() == si)
                grid_item->set_subject(blank_item());
        }

        if (si->schedule_ref() == m_head_ref) {
            const int n = static_cast<int>(m_schedule_items.size());
            m_head_ref = (n > 1) ? m_schedule_items[(index + 1) % n]->schedule_ref() : -1;
        }

        m_schedule_items.erase(it);

        // `index` now holds the item that followed the deleted one
        relink_item(index);
        relink_item(index-1);
        refresh_indices();

        sync_scrollbar();

        display_schedule(grid_pos, index);

        if (m_current_playing_item.item != nullptr)
            cue_item();
    }


}

void MainWindow::reload_schedule(int schedule_ref, int grid_pos)
{
    auto si = schedule_item(index_of(schedule_ref));

    if (si == nullptr || !si->schedule_date().isValid())
        return;

    // Reload from the start of this item's (date, hour) to the end of what is loaded
    const QDateTime reload_from = hour_key(si->schedule_date(), si->hour());
    const QDateTime reload_to = std::max(m_loaded_until, reload_from.addSecs(3600));

    auto in_reload_range = [&](const std::unique_ptr<OATS::ScheduleItem>& item){
        return item->schedule_date().isValid() &&
               hour_key(item->schedule_date(), item->hour()) >= reload_from;
    };

    // Refuse while something in that range is playing or cued: erasing it would
    // leave the output panels pointing at freed memory.
    for (auto const& item : m_schedule_items) {
        if (in_reload_range(item) && is_referenced(item.get())) {
            QMessageBox::information(this, tr("OATS"),
                                     tr("Cannot reload while an item in that range is playing or cued."),
                                     QMessageBox::Ok);
            return;
        }
    }

    for (auto const& item : m_schedule_items) {
        if (!in_reload_range(item))
            continue;
        unbind_from_grid(item.get());
        if (item->schedule_type() == OATS::ScheduleType::COMM)
            m_comm_breaks.erase(item->id());
    }

    auto erased = std::erase_if(m_schedule_items, in_reload_range);

    if (m_schedule_items.empty())
        m_head_ref = -1;

    // The erased range is the tail of broadcast order, so load_window appends it back
    m_loaded_until = reload_from;

    log_info(QString("SCHEDULE_RELOAD from=%1 to=%2 removed=%3")
                 .arg(dt_str(reload_from)).arg(dt_str(reload_to)).arg(erased));

    const int h = head_index();
    relink_item(h);
    relink_item(h - 1);
    refresh_indices();

    load_window(reload_from, reload_to);

    display_schedule(grid_pos, std::max(0, index_of(schedule_ref)));

}

void MainWindow::play_cued_audio()
{
    for(auto const& op : m_output_panels) {
        if (op->panel_status() == OATS::PanelStatus::CUED) {
            play_button(op.get());
            break;
        }
   }
}

void MainWindow::stop_playing_audio()
{
    for(auto const& op : m_output_panels) {
        if (op->panel_status() == OATS::PanelStatus::PLAYING) {
            stop_button(op.get());
            break;
        }
    }
}

void MainWindow::fade_playing_audio()
{
    for(auto const& op : m_output_panels) {
        if (op->panel_status() == OATS::PanelStatus::PLAYING) {
            fade_button(op.get());
            break;
        }
    }
}

void MainWindow::pause_playing_audio()
{
    for(auto const& op: m_output_panels) {
        if (op->panel_status() == OATS::PanelStatus::PLAYING) {
            pause_button(op.get());
            break;
        }

    }
}


void MainWindow::load_item(int schedule_ref, int grid_pos)
{
    //std::shared_ptr<AUDIO::Audio> audio = std::make_shared<AUDIO::Audio>(*m_track_browser->current_selected_audio());
    std::shared_ptr<AUDIO::Audio> audio = m_track_browser->current_selected_audio();

    if (audio == nullptr)
        return;

    if (grid_pos < 0 || grid_pos >= static_cast<int>(m_schedule_grid.size()))
        return;

    auto item_at_cursor = m_schedule_grid[grid_pos]->schedule_item();

    if (item_at_cursor == nullptr || item_at_cursor == blank_item() ||
        item_at_cursor->audio() == nullptr || index_of(schedule_ref) < 0)
        return;

    if (item_at_cursor->item_status() == OATS::ItemStatus::CUED)
        item_at_cursor->set_item_status(OATS::ItemStatus::WAITING);

    auto new_item = std::make_unique<OATS::ScheduleItem>();

    new_item->set_audio(audio);
    new_item->set_id(-1);
    new_item->set_hour(item_at_cursor->hour());
    new_item->set_schedule_date(item_at_cursor->schedule_date());
    new_item->set_schedule_type(audio->audio_type()->value());
    new_item->set_item_status(OATS::ItemStatus::WAITING);
    new_item->set_transition_type(OATS::TransitionType::MIX);
    new_item->set_schedule_ref(s_sched_ref++);
    new_item->set_comment("MANUAL-LOAD");

    // Planned start with date, so an item added at 23:58 is planned for tomorrow 00:0x
    QDateTime new_planned;
    if (item_at_cursor->schedule_type() == OATS::ScheduleType::HOUR_HEADER){
        new_planned = item_at_cursor->planned_start().isValid()
                          ? item_at_cursor->planned_start() : QDateTime::currentDateTime();
    } else if (item_at_cursor->planned_start().isValid()) {
        new_planned = item_at_cursor->planned_start().addMSecs(
                          static_cast<qint64>(item_at_cursor->audio()->playable_duration()));
    } else {
        new_planned = QDateTime(item_at_cursor->schedule_date().isValid() ? item_at_cursor->schedule_date()
                                                                          : QDate::currentDate(),
                                item_at_cursor->schedule_time().isValid() ? item_at_cursor->schedule_time()
                                                                          : QTime::currentTime());
    }
    new_planned.setTime(QTime(new_planned.time().hour(), new_planned.time().minute(), new_planned.time().second()));

    QTime new_time = new_planned.time();

    new_item->set_planned_start(new_planned);
    new_item->set_schedule_date(new_planned.date());
    new_item->set_schedule_time(new_time);
    new_item->set_hour(new_time.hour());

    // check if audio exist
    QString filename = audio->full_audio_filename();
    if (!m_audio_tool.audio_exist(filename)){
        new_item->set_item_status(OATS::ItemStatus::ERROR_01);
        new_item->set_transition_type(OATS::TransitionType::SKIP);
    }

   if (new_item->transition_type() != OATS::TransitionType::SKIP){
     //  queue_for_caching(schedule_audio);
     //  queue_for_caching(audio);
   }

    auto play_channel = [&](){
        //return ChannelA;
        auto prev_si = schedule_item(grid_pos);
        if (prev_si == nullptr)
            return ChannelA;

        return (prev_si->play_channel() == ChannelA) ? ChannelB : ChannelA;

        //return ChannelA;
    };

    new_item->set_play_channel(play_channel());

    if (m_current_playing_item.item == nullptr){
        m_current_playing_item.item = new OATS::ScheduleItem();
        *m_current_playing_item.item =  *new_item.get();
    }

    QTime new_item_schedule_time = new_item->schedule_time();

    //--- Lambda::insert_schedule_item  ---
    //---
    auto insert_schedule_item = [&](OATS::ScheduleType s_type){
        int insert_pos = -1;

        if (s_type == OATS::ScheduleType::HOUR_HEADER) {
            insert_pos = index_of(schedule_ref)+1;
        } else {

            // If you drop on top of a plying item, take the new item below the playing item
            if (item_at_cursor->item_status() == OATS::ItemStatus::PLAYING) {

                insert_pos = index_of(schedule_ref)+1;

            } else {

                insert_pos = index_of(schedule_ref); //+1;

            }

        }

        OATS::ScheduleItem* sched_item(new_item.get());

        insert_pos = std::clamp(insert_pos, 0, static_cast<int>(m_schedule_items.size()));

        // Dropped on the first item in broadcast order: the new item becomes the first
        const bool new_head = (schedule_ref == m_head_ref && insert_pos == head_index());

        auto it = m_schedule_items.begin()+insert_pos;
        m_schedule_items.insert(it,  std::move(new_item));

        if (new_head || m_head_ref == -1)
            m_head_ref = sched_item->schedule_ref();

        refresh_indices();


        // ---- Set Pointer Links ----
        auto index = index_of(sched_item->schedule_ref()) ;
        if (index == 0) {
            // If no items before this item - previous item is itself!
            sched_item->set_prev_item(sched_item);
        } else {
            sched_item->set_prev_item(m_schedule_items[index-1].get());
        }

        if (m_schedule_items.size() > index) {

            // Check if we are at the top of the list
            if (index-1 > 0 ) {
                sched_item->set_prev_item(m_schedule_items[index-1].get());
                m_schedule_items[index-1]->set_next_item(sched_item);
            } else {
                sched_item->set_prev_item(sched_item);
            }

            if (index+1 < m_schedule_items.size()) {
                sched_item->set_next_item(m_schedule_items[index+1].get());
                m_schedule_items[index+1]->set_prev_item(sched_item);
            } else {
                sched_item->set_next_item(sched_item);
            }

       }
       // End -- Pointer links ----

    };
    // End: Insert_schedule_item

    insert_schedule_item(item_at_cursor->schedule_type());

    if (new_item_schedule_time > m_current_playing_item.item->schedule_time()) {
        qDebug() << "load_item::new_item_schedule_time > m_current_playing_item.item->schedule_time() ";
       display_schedule();
    }

    sync_scrollbar();

    cue_item();

    recompute_time(0);

    broadcast_player_mode(m_player_mode);

    // Set pointer links


}

void MainWindow::cue_item()
{
    if (m_current_playing_item.item == nullptr) {
        display_schedule();
        return;
    }

    auto next_schedule_item = find_next_playable(m_current_playing_item.item);

    if (next_schedule_item == nullptr || next_schedule_item->audio() == nullptr) {
        qDebug() << "Next item Audio is null";
        return;
    }

    // No time-of-day guard here: it failed across midnight and whenever playout ran late.
    // A late item is still cued (dead air is worse); lateness is logged.
    if (next_schedule_item->planned_start().isValid()) {
        const qint64 late_s = next_schedule_item->planned_start().secsTo(QDateTime::currentDateTime());
        if (late_s > LATE_CUE_WARN_SECS)
            log_info(QString("CUE_LATE sched_id=%1 planned=%2 late_by_s=%3")
                         .arg(next_schedule_item->id())
                         .arg(next_schedule_item->planned_start().toString("yyyy-MM-dd HH:mm:ss"))
                         .arg(late_s));
    }

    if (m_current_playing_item.item != next_schedule_item) {
        int next_index = index_of(next_schedule_item->schedule_ref());

        next_schedule_item->set_index(next_index);

        // output_panel is null until the first item has played (e.g. Go Current at start-up)
        const bool current_on_a = (m_current_playing_item.output_panel != nullptr &&
                                   m_current_playing_item.output_panel->panel_name() == "A");

        if (current_on_a) {
          next_schedule_item->set_play_channel(ChannelB);
          cue_schedule_item(next_schedule_item, m_outputB);
        } else {
          next_schedule_item->set_play_channel(ChannelA);
          cue_schedule_item(next_schedule_item, m_outputA);
        }

    }

}

void MainWindow::queue_for_caching(std::shared_ptr<AUDIO::Audio> audio)
{
   auto audio_cache = std::make_shared<AUDIO::AudioCache>(audio);

   /*
   audio_cache->set_audio_id(audio->id());
   audio_cache->set_title(audio->title()->value());
   audio_cache->set_artist_name(audio->artist_fullname());
   audio_cache->set_orig_filepath(audio->audio_lib_path()->value());
   audio_cache->set_cache_filepath(AUDIO_CACHE_LOCATION.toStdString());
   audio_cache->set_audio_type(audio->audio_type()->value());
   audio_cache->set_cache_datetime(QDateTime::currentDateTime());
   audio_cache->set_file_extension(audio->file_extension()->value());
   */

   /*
   audio_cache->set_audio_id(audio.id());
   audio_cache->set_title(audio.title());
   audio_cache->set_artist_name(audio.artist());
   audio_cache->set_orig_filepath(audio.file_path());
   audio_cache->set_audio_type(audio.audio_type());
   audio_cache->set_file_extension(audio.file_extension());
   */

   audio_cache->set_cache_filepath(AUDIO_CACHE_LOCATION.toStdString());
   audio_cache->set_cache_datetime(QDateTime::currentDateTime());
   audio_cache->set_audio_id(audio->id());

   //std::cout << audio_cache;

    for (auto const& cq_thread : m_cache_queue_threads){
        if (cq_thread->thread_status() == AUDIO::ThreadStatus::READY){
            cq_thread->queue_add(std::move(audio_cache));
            if (!cq_thread->isRunning()){
                cq_thread->start();
                break;
            }
        }
    }

}

void MainWindow::show_next_break_commercial()
{
    // Show next commercial break from the current item.

    //int index = index_of(schedule_ref);
    auto current_time = QTime::currentTime();

    for(int i=0; i<m_schedule_items.size()-1; ++i){

        if (m_schedule_items[i]->schedule_type() == OATS::ScheduleType::COMM)
        {
            auto schedule = schedule_item(i);

            if (schedule->break_time() >= current_time)
            {
                m_comm_viewer->clear();
                m_comm_viewer->create_view_headers();
                fetch_commercial_from_db(schedule->id());
                m_comm_viewer->set_title("Commercial Break: "+schedule->break_time().toString("HH:mm"));
                break;
            }

        }
    }
}


void MainWindow::show_commercial(int schedule_ref)
{
    // Show next commercial break from the current item.

    int index = index_of(schedule_ref);

    for(int i=index; i<m_schedule_items.size(); ++i){
        if (m_schedule_items[i]->schedule_type() == OATS::ScheduleType::COMM){

            auto schedule = schedule_item(i);
            m_comm_viewer->clear();
            m_comm_viewer->create_view_headers();
            fetch_commercial_from_db(schedule->id());

            m_comm_viewer->set_title("Commercial Break: "+schedule->schedule_time().toString("HH:mm"));

            break;
        }
    }

}

void MainWindow::show_track_info(int schedule_ref)
{
    int index = index_of(schedule_ref);
    auto schedule = schedule_item(index);

    if (schedule == nullptr)
        return;

    if ((schedule->schedule_type() == OATS::ScheduleType::HOUR_HEADER) ||
       (schedule->schedule_type() == OATS::ScheduleType::COMM))
        return;

    auto history =  make_history(schedule->audio()->id());

    m_track_info->show_audio_info(schedule->audio(), history);

}

History MainWindow::make_history(int audio_id)
{
    History history;

    if (audio_id < 0)
        return history;

    Schedule schedule;
    auto edm = std::make_unique<EntityDataModel>(std::make_shared<Schedule>());

    QString date_format = "yyyy-MM-dd";
    QString d_range1 = QDate::currentDate().addDays(-7).toString(date_format);
    QString d_range2 = QDate::currentDate().toString(date_format);

    QString date_range = "'"+d_range1+"' and '"+d_range2+ "'";

    auto date_filter = std::make_tuple(schedule.schedule_date()->dbColumnName(),
                                       " between ",
                                       date_range.toStdString());
    auto audio_filter = std::make_tuple(schedule.audio()->dbColumnName(),
                                        " = ",
                                        audio_id);

    try{
        edm->search(edm->prepareFilter(date_filter, audio_filter));
    } catch(DatabaseException& de) {
        showMessage(de.errorMessage());
    }

    for (auto& [name, entity] : edm->modelEntities()){
        Schedule* sched = dynamic_cast<Schedule*>(entity.get());
        history[sched->schedule_date()->value().dayOfWeek()].push_back(sched->schedule_hour()->value());
    }

    return history;

}


QString MainWindow::output_string(OATS::ScheduleItem* si)
{
    auto audio_duration = si->audio()->playable_duration();

    auto duration_seconds = (int)(audio_duration/1000);

    auto intro_seconds = (int)si->audio()->intro_marker()->value()/1000;

    auto fade_seconds = (int)si->audio()->fade_delay_marker()->value()/1000;

    int is_u1 = (int)intro_seconds/60;
    int is_u2 = intro_seconds % 60;

    int ds_u1 = (int)duration_seconds/60;
    int ds_u2 = duration_seconds % 60;

    int fs_u1 = (int)fade_seconds/60;
    int fs_u2 = fade_seconds % 60;

    QString cue_string = QString("%1:%2 / %3:%4 / %5:%6").arg(is_u1, 2, 10, QChar('0'))
                                                         .arg(is_u2, 2, 10, QChar('0'))
                                                         .arg(ds_u1, 2, 10, QChar('0'))
                                                         .arg(ds_u2, 2, 10, QChar('0'))
                                                         .arg(fs_u1, 2, 10, QChar('0'))
                                                         .arg(fs_u2, 2, 10, QChar('0'));

    return cue_string;
}

void MainWindow::transition_stop(int item_ref, int grid_index)
{
    int index = index_of(item_ref);

    auto si = schedule_item(index);
    if (si == nullptr || grid_index < 0 || grid_index >= static_cast<int>(m_schedule_grid.size()))
        return;

    si->set_transition_type(OATS::TransitionType::STOP);

    if (m_current_playing_item.item != nullptr &&
        si->schedule_ref() == m_current_playing_item.item->schedule_ref())
        m_current_playing_item.item->set_transition_type(OATS::TransitionType::STOP);

    m_schedule_grid[grid_index]->set_subject(si);

    calculate_trigger_times();
}

void MainWindow::transition_mix(int item_ref, int grid_index)
{
    int index = index_of(item_ref);
    auto si = schedule_item(index);
    if (si == nullptr || grid_index < 0 || grid_index >= static_cast<int>(m_schedule_grid.size()))
        return;

    si->set_transition_type(OATS::TransitionType::MIX);
    m_schedule_grid[grid_index]->set_subject(si);

    calculate_trigger_times();
}

void MainWindow::transition_cut(int item_ref, int grid_index)
{
    int index = index_of(item_ref);
    auto si = schedule_item(index);
    if (si == nullptr || grid_index < 0 || grid_index >= static_cast<int>(m_schedule_grid.size()))
        return;

    si->set_transition_type(OATS::TransitionType::CUT);
    m_schedule_grid[grid_index]->set_subject(si);
}


void MainWindow::print_schedule_items()
{
    for (const auto& item : m_schedule_items) {
        qDebug() << *item.get();
    }
}

void MainWindow::print_grid()
{
    int i = 0;
    qDebug() << " -------------------- ";
    for(const auto& item: m_schedule_grid){
        qDebug() << i++ << ":" << "Audio: " << item->schedule_item()->audio()->title()->to_qstring()
                 << "Play Channel: " << stoq(item->schedule_item()->play_channel());
    }
    qDebug() << " -------------------- ";
}

void MainWindow::fetch_commercial_from_db(int schedule_id)
{
    std::stringstream sql;

    sql <<"select a.id, a.schedule_date, a.schedule_time, a.schedule_hour, "
        <<" b.schedule_id, b.spot_id,   "
        <<" c.name spot_title, c.spot_duration, c.real_duration, c.client_id,   "
        <<" d.audio_id, "
        <<" e.name client_name   "
        <<" from rave_schedule a "
        <<" left outer join rave_orderbooking b on a.id = b.schedule_id "
        <<" left outer join rave_spot c on b.spot_id = c.id "
        <<" left outer join rave_spotaudio d on c.id = d.spot_id "
        <<" left outer join rave_client e on c.client_id = e.id ";

    std::string where_filter = std::format(" where a.id = {}", std::to_string(schedule_id));
    std::string order_by = " Order by b.book_seq ";


    sql << where_filter << order_by;

   EntityDataModel edm;
   try {
       edm.readRaw(sql.str());
   } catch (DatabaseException& de) {
       log_error(QString("DB_ERROR fetch_commercial_from_db: %1").arg(stoq(de.errorMessage())));
       return;
   }

   auto provider = edm.getDBManager()->provider();

   if (provider->cacheSize() == 0)
       return;

   QList<QStandardItem*> columns;

   provider->cache()->first();

   std::string spot_title;
   std::string client_name;
   std::string spot_duration;

   do{
       auto it_begin = provider->cache()->currentElement()->begin();
       auto it_end = provider->cache()->currentElement()->end();

       for(; it_begin != it_end; ++it_begin)
       {
           std::string field_name = (*it_begin).first;
           std::string field_value = (*it_begin).second;

           if (field_name == "spot_title"){
               spot_title = field_value;
           }

           if (field_name == "spot_duration"){
               spot_duration = field_value;
           }

           if (field_name == "client_name"){
               client_name = field_value;
           }
       }

       auto title = new QStandardItem(QString::fromStdString(spot_title));
       auto client = new QStandardItem(QString::fromStdString(client_name));
       auto duration = new QStandardItem(QString::fromStdString(spot_duration));
       columns.append(title);
       columns.append(client);
       columns.append(duration);

       m_comm_viewer->model()->appendRow(columns);
       columns.clear();

       provider->cache()->next();
   } while (!provider->cache()->isLast());

}

void MainWindow::end_of_play()
{
    // No longer connected: each output's player reports through on_player_end(output).
    qDebug() << "Audio play finished.";
}

void MainWindow::play_next()
{
    qDebug() << "Playing next audio...";
}

void MainWindow::audio_played(QString played_audio)
{
    if (m_current_playing_item.item == nullptr)
        return;

    log_info(m_current_playing_item.item->schedule_type_to_str());
    log_info("Played Audio: "+played_audio);

    if (m_current_playing_item.item->schedule_type() == OATS::ScheduleType::COMM) {

        QFileInfo fi(played_audio);
        mark_comm_as_played(m_current_playing_item.item->id(), fi.baseName() );

    }

}

void MainWindow::play_started()
{
    qDebug() << "Audio play started...";

}

void MainWindow::play_item_index(int grid_index, int schedule_id, int index)
{
    auto it = m_comm_breaks.find(schedule_id);
    if (it == m_comm_breaks.end())
        return;

    const auto& break_items = it->second;
    if (index < 0 || index >= static_cast<int>(break_items.size())) {
        log_error(QString("SPOT_INDEX_OUT_OF_RANGE sched_id=%1 index=%2 spots=%3")
                      .arg(schedule_id).arg(index).arg(break_items.size()));
        return;
    }

    const auto& comm_break = break_items[index];
    log_info(QString("SPOT_START sched_id=%1 booking_id=%2 spot_id=%3 audio_id=%4 idx=%5/%6 title=\"%7\"")
                 .arg(schedule_id).arg(comm_break.booking_id).arg(comm_break.spot_id)
                 .arg(comm_break.audio_id).arg(index+1).arg(break_items.size()).arg(comm_break.comm_title));

    // Update whichever grid row currently shows this break (if any)
    for (auto const& grid_item : m_schedule_grid) {
        auto si = grid_item->schedule_item();
        if (si != nullptr && si->schedule_type() == OATS::ScheduleType::COMM && si->id() == schedule_id)
            grid_item->update_artist_title(comm_break.comm_title);
    }
}

void MainWindow::jingle_end_of_play()
{
    emit output_C_stopped();
    qDebug() << "Stopped jingle player";
    stop_c_button();
    // m_jingle_player->stop_play();
}

void MainWindow::close_window()
{
    QMessageBox msg_box;
    msg_box.setIcon(QMessageBox::Warning);
    msg_box.setText("Closing OATS");
    msg_box.setInformativeText("Are you sure you want to close the application?");
    msg_box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msg_box.setDefaultButton(QMessageBox::No);

    int result = msg_box.exec();

    if (result == QMessageBox::Yes){
       close();
    }

}

void MainWindow::to_lower(std::string& str)
{
    std::transform(str.begin(), str.end(), str.begin(), [](unsigned char c){
      return std::tolower(c) ;
    });
}

void MainWindow::print(QString msg)
{
    qDebug() << msg;
}

void MainWindow::print_output_status()
{
    for (auto const& panel: m_output_panels){
        qDebug() << "PANEL STATUS: "<< panel->panel_name() << ": "<< panel->panel_status_text();
    }

}

// ---------------------------------------------------------------------------
// Per-output players, end-of-audio handling, cue-time checks, silence monitor
// ---------------------------------------------------------------------------

void MainWindow::setup_output_player(std::shared_ptr<AUDIO::AudioPlayer>& player, const QString& output)
{
    player = std::make_shared<AUDIO::AudioPlayer>();
    player->set_loop(false);

    connect(player.get(), &AUDIO::AudioPlayer::play_failed, this, [this, output](QString file) {
        log_error(QString("OPEN_FAILED out=%1 file=\"%2\" action=SKIP").arg(output, file));
    });
    connect(player.get(), &AUDIO::AudioPlayer::end_of_play, this, [this, output]() {
        on_player_end(output);
    });
    connect(player.get(), &AUDIO::AudioPlayer::item_result, this,
            [this, output](int schedule_id, QString file, qint64 played_ms, bool completed) {
        on_item_result(output, schedule_id, file, played_ms, completed);
    });
    connect(player.get(), &AUDIO::AudioPlayer::sig_play_item_index, this, &MainWindow::play_item_index);
}

AUDIO::AudioPlayer* MainWindow::player_for(OATS::OutputPanel* op)
{
    if (op != nullptr && op->panel_name() == "B")
        return m_audio_player_b.get();
    if (op != nullptr && op->panel_name() == "C")
        return m_jingle_player.get();
    return m_audio_player.get();
}

// The outgoing output when the next item starts. Each output has its own stream, so a
// MIX can overlap: fade the outgoing output and let its countdown stop it. Any other
// transition stops it straight away.
void MainWindow::hand_over(OATS::OutputPanel* from)
{
    if (from == nullptr || from->panel_status() != OATS::PanelStatus::PLAYING)
        return;

    auto si = from->schedule_item();

    if (si != nullptr && si->transition_type() == OATS::TransitionType::MIX) {
        if (!from->forced_fade_out())
            fade_audio(from);
    } else {
        stop_audio(from);
    }
}

// BASS reports that the last file on this output's player really finished.
// Until now OATS waited for the database duration to run out, which gave dead air
// whenever a file was shorter than the database said.
void MainWindow::on_player_end(const QString& output)
{
    OATS::OutputPanel* op = (output == "B") ? m_outputB : m_outputA;

    if (op == nullptr || op->panel_status() != OATS::PanelStatus::PLAYING)
        return;   // already stopped by the countdown or the operator

    auto si = op->schedule_item();
    const long long played_ms = (op->start_tick_stamp() > 0)
                                    ? m_audio_tool.get_tick_count() - op->start_tick_stamp() : -1;
    const long long dur_ms = (si != nullptr && si->audio() != nullptr)
                                 ? static_cast<long long>(si->audio()->playable_duration()) : -1;

    log_info(QString("AUDIO_ENDED out=%1 sched_id=%2 played_ms=%3 dur_ms=%4%5")
                 .arg(output).arg(si != nullptr ? si->id() : -1).arg(played_ms).arg(dur_ms)
                 .arg((dur_ms > 0 && played_ms >= 0 && dur_ms - played_ms > 2000) ? " note=shorter_than_db" : ""));

    OATS::OutputPanel* other = (op == m_outputA) ? m_outputB : m_outputA;

    // Start the next item now if it was going to start automatically anyway
    const bool start_next = other != nullptr
                            && other->panel_status() == OATS::PanelStatus::CUED
                            && other->start_trigger_tick_stamp() > -1
                            && si != nullptr
                            && si->transition_type() != OATS::TransitionType::STOP;

    stop_audio(op);

    if (start_next) {
        log_info(QString("EARLY_START out=%1 reason=previous_audio_ended").arg(other->panel_name()));
        play_audio(other);
    }
}

// One result per file a player started (songs, and each spot of a break).
void MainWindow::on_item_result(const QString& output, int schedule_id, const QString& file,
                                qint64 played_ms, bool completed)
{
    if (schedule_id < 0) {
        log_info(QString("AUDIO_RESULT out=%1 played_ms=%2 result=%3 file=\"%4\"")
                     .arg(output).arg(played_ms)
                     .arg(played_ms < 0 ? "FAILED" : (completed ? "COMPLETE" : "CUT"))
                     .arg(file));
        return;
    }

    // A spot in a commercial break
    const QString base_filename = QFileInfo(file).baseName();

    const CommBreak* spot = nullptr;
    if (auto it = m_comm_breaks.find(schedule_id); it != m_comm_breaks.end()) {
        for (const auto& cb : it->second) {
            if (cb.base_filename == base_filename && !cb.break_played) {
                spot = &cb;
                break;
            }
        }
    }

    const int expected_ms = (spot != nullptr) ? spot->duration : -1;

    // Proof of play: a spot counts as played if it ran to its end (or to within the
    // tolerance of its booked length). A cut spot is logged so traffic can make it good.
    QString result;
    if (played_ms < 0)
        result = "FAILED";
    else if (completed || (expected_ms > 0 && played_ms >= expected_ms - SPOT_TOLERANCE_MS))
        result = "COMPLETE";
    else
        result = "CUT";

    const QString line = QString("SPOT_END out=%1 sched_id=%2 booking_id=%3 spot_id=%4 played_ms=%5 "
                                 "expected_ms=%6 result=%7 file=\"%8\"")
                             .arg(output).arg(schedule_id)
                             .arg(spot != nullptr ? spot->booking_id : -1)
                             .arg(spot != nullptr ? spot->spot_id : -1)
                             .arg(played_ms).arg(expected_ms).arg(result).arg(file);

    const QDateTime end = QDateTime::currentDateTime();
    OATS::PlayoutLog::asrun({
        "SPOT", output, QString::number(schedule_id),
        QString::number(spot != nullptr ? spot->booking_id : -1),
        QString::number(spot != nullptr ? spot->audio_id : -1),
        "",
        played_ms >= 0 ? end.addMSecs(-played_ms).toString(Qt::ISODateWithMs) : "",
        end.toString(Qt::ISODateWithMs),
        QString::number(played_ms), QString::number(expected_ms), result,
        spot != nullptr ? spot->comm_title : "", file});

    if (result == "COMPLETE") {
        log_info(line);
        mark_comm_as_played(schedule_id, base_filename);
    } else {
        log_error(line);
    }
}

// Next item to cue, skipping items whose audio cannot be played.
OATS::ScheduleItem* MainWindow::find_next_playable(OATS::ScheduleItem* current_item)
{
    for (int attempt = 0; attempt < 50; ++attempt) {
        auto next = find_next_schedule_item(current_item);
        if (next == nullptr || verify_playable(next))
            return next;
        // verify_playable() marked it ERROR_01, so the next search skips it
    }
    log_error("NO_PLAYABLE_ITEM 50 items in a row failed the cue check");
    return nullptr;
}

// Cue-time check: the file exists and the duration is usable. For a break, every spot
// is checked; missing spots are dropped (and logged) so the rest of the break still airs.
bool MainWindow::verify_playable(OATS::ScheduleItem* si)
{
    if (si == nullptr || si->audio() == nullptr)
        return false;

    auto fail = [&](const QString& why) {
        si->set_item_status(OATS::ItemStatus::ERROR_01);
        si->notify();
        log_error(QString("ITEM_SKIP sched_id=%1 ref=%2 planned=%3 reason=%4 title=\"%5\"")
                      .arg(si->id()).arg(si->schedule_ref())
                      .arg(si->planned_start().toString("yyyy-MM-dd HH:mm:ss"))
                      .arg(why).arg(si->audio()->title()->to_qstring()));
        return false;
    };

    if (si->schedule_type() == OATS::ScheduleType::COMM)
    {
        auto it = m_comm_breaks.find(si->id());
        if (it == m_comm_breaks.end() || it->second.empty())
            return fail("BREAK_HAS_NO_SPOTS");

        auto& spots = it->second;
        std::erase_if(spots, [&](const CommBreak& cb) {
            if (cb.break_played)
                return false;
            const QString base = QString::fromStdString(m_audio_tool.make_audio_filename(cb.audio_id));
            const QString file = cb.filepath + base + "." + cb.file_extension;
            if (m_audio_tool.audio_exist(file) && cb.duration > 0)
                return false;
            log_error(QString("SPOT_SKIP sched_id=%1 booking_id=%2 spot_id=%3 audio_id=%4 reason=%5 file=\"%6\"")
                          .arg(cb.schedule_id).arg(cb.booking_id).arg(cb.spot_id).arg(cb.audio_id)
                          .arg(cb.duration > 0 ? "FILE_MISSING" : "NO_DURATION").arg(file));
            return true;
        });

        const int duration = get_comm_duration(si->id());
        if (spots.empty() || duration <= 0)
            return fail("NO_PLAYABLE_SPOTS");

        si->set_current_time(duration);
        si->audio()->set_duration(duration);
        si->audio()->set_title(si->schedule_time().toString("HH:mm").toStdString() +
                               " Commercial Break (" + std::to_string(spots.size()) + " items)");
        return true;
    }

    if (si->audio()->playable_duration() <= 0)
        return fail("NO_DURATION");

    if (!m_audio_tool.audio_exist(si->audio()->full_audio_filename()))
        return fail(QString("FILE_MISSING file=\"%1\"").arg(si->audio()->full_audio_filename()));

    return true;
}

// Stops `op` and starts the next item (silence detected, etc.).
void MainWindow::skip_to_next(OATS::OutputPanel* op, const QString& reason)
{
    if (op == nullptr)
        return;

    auto si = op->schedule_item();
    log_error(QString("ITEM_SKIP out=%1 sched_id=%2 reason=%3")
                  .arg(op->panel_name()).arg(si != nullptr ? si->id() : -1).arg(reason));

    OATS::OutputPanel* other = (op == m_outputA) ? m_outputB : m_outputA;

    stop_audio(op);

    if (other != nullptr && other->panel_status() != OATS::PanelStatus::CUED)
        cue_item();

    if (other != nullptr && other->panel_status() == OATS::PanelStatus::CUED)
        play_audio(other);
    else if (op->panel_status() == OATS::PanelStatus::CUED)
        play_audio(op);
    else
        log_error(QString("SKIP_FAILED out=%1 nothing cued to play").arg(op->panel_name()));
}

// Layer 1 dead-air monitor (review P0-12): every SILENCE_POLL_MS, check the RMS level of
// each output that OATS believes is playing. Below SILENCE_LEVEL for SILENCE_SECS means
// dead air: log it and skip to the next item. Also detects "nothing is playing" when
// the operator has not stopped playout.
void MainWindow::check_silence()
{
    const long long now = m_audio_tool.get_tick_count();

    struct Out { QString name; OATS::OutputPanel* op; AUDIO::AudioPlayer* player; };
    const Out outs[] = { {"A", m_outputA, m_audio_player.get()},
                         {"B", m_outputB, m_audio_player_b.get()} };

    bool any_playing = false;
    bool any_paused = false;

    for (const auto& o : outs)
    {
        auto& w = m_silence[o.name];

        if (o.op != nullptr && o.op->panel_status() == OATS::PanelStatus::PAUSED)
            any_paused = true;

        if (o.op == nullptr || o.player == nullptr || o.op->panel_status() != OATS::PanelStatus::PLAYING) {
            w = SilenceWatch{};
            continue;
        }

        any_playing = true;

        // Grace period after a start (intros), and no check while fading out
        if (o.op->start_tick_stamp() <= 0 || now - o.op->start_tick_stamp() < SILENCE_GRACE_MS ||
            o.op->forced_fade_out()) {
            w.quiet_since = -1;
            continue;
        }

        const float level = o.player->rms_level(0.25f);

        if (level >= SILENCE_LEVEL) {
            if (w.alarmed)
                log_info(QString("SILENCE_RECOVERED out=%1 quiet_ms=%2").arg(o.name).arg(now - w.quiet_since));
            w = SilenceWatch{};
            continue;
        }

        if (w.quiet_since < 0)
            w.quiet_since = now;

        if (!w.alarmed && now - w.quiet_since >= SILENCE_SECS * 1000LL) {
            w.alarmed = true;
            auto si = o.op->schedule_item();
            log_error(QString("SILENCE_DETECTED out=%1 sched_id=%2 audio_id=%3 level_db=%4 stream=%5 "
                              "quiet_ms=%6 action=SKIP file=\"%7\"")
                          .arg(o.name)
                          .arg(si != nullptr ? si->id() : -1)
                          .arg((si != nullptr && si->audio() != nullptr) ? si->audio()->id() : -1)
                          .arg(level > 0.0f ? QString::number(20.0 * std::log10(level), 'f', 1) : "-inf")
                          .arg(level < 0.0f ? "not_playing" : "quiet")
                          .arg(now - w.quiet_since)
                          .arg((si != nullptr && si->audio() != nullptr) ? si->audio()->full_audio_filename() : ""));
            skip_to_next(o.op, "SILENCE");
            return;   // states changed; check again next tick
        }
    }

    const bool jingle_playing = (m_outputC != nullptr && m_outputC->panel_status() == OATS::PanelStatus::PLAYING);

    if (any_playing || any_paused || jingle_playing || m_operator_stopped) {
        if (m_dead_air_alarmed)
            log_info(QString("DEAD_AIR_RECOVERED quiet_ms=%1").arg(now - m_dead_air_since));
        m_dead_air_since = -1;
        m_dead_air_alarmed = false;
        return;
    }

    if (m_dead_air_since < 0)
        m_dead_air_since = now;

    if (!m_dead_air_alarmed && now - m_dead_air_since >= DEAD_AIR_SECS * 1000LL) {
        m_dead_air_alarmed = true;
        log_error(QString("DEAD_AIR nothing playing for %1 ms and playout not stopped by the operator; "
                          "loaded_until=%2 action=CUE_AND_PLAY")
                      .arg(now - m_dead_air_since).arg(m_loaded_until.toString("yyyy-MM-dd HH:mm")));

        OATS::OutputPanel* cued = nullptr;
        if (m_outputA != nullptr && m_outputA->panel_status() == OATS::PanelStatus::CUED)
            cued = m_outputA;
        else if (m_outputB != nullptr && m_outputB->panel_status() == OATS::PanelStatus::CUED)
            cued = m_outputB;

        if (cued == nullptr) {
            cue_item();
            if (m_outputA != nullptr && m_outputA->panel_status() == OATS::PanelStatus::CUED)
                cued = m_outputA;
            else if (m_outputB != nullptr && m_outputB->panel_status() == OATS::PanelStatus::CUED)
                cued = m_outputB;
        }

        if (cued != nullptr) {
            play_audio(cued);
        } else {
            log_error(QString("DEAD_AIR_UNRESOLVED nothing could be cued; retry in %1 s").arg(DEAD_AIR_RETRY_SECS));
            // Re-arm: try again after the retry interval
            m_dead_air_alarmed = false;
            m_dead_air_since = now + (DEAD_AIR_RETRY_SECS - DEAD_AIR_SECS) * 1000LL;
        }
    }
}

// Keeps the scrollbar in step with the (rotated) playlist: its value is the broadcast
// position of the top grid row, counted from the head. Signals are blocked, so this never
// triggers scroll_changed().
void MainWindow::sync_scrollbar()
{
    const int n = static_cast<int>(m_schedule_items.size());
    const int h = head_index();
    const int pos = (n == 0 || h < 0) ? 0 : (n - h) % n;

    QSignalBlocker block(ui->gridScroll);
    ui->gridScroll->setMinimum(0);
    ui->gridScroll->setMaximum(std::max(0, n - 1));
    ui->gridScroll->setPageStep(1);
    ui->gridScroll->setValue(pos);
    m_scrollbar_current_value = pos;
}

// Top of a new hour: if the item on air belongs to an earlier hour, fade it and start the
// first item of the new hour. A commercial break is never cut: it finishes, and the top of
// the hour is what is cued after it.
// Returns true when the hour is handled (jumped, or nothing to do), false to try again on
// the next tick (e.g. a crossfade is still running). Every outcome is logged.
bool MainWindow::jump_to_new_hour(const QDateTime& hour_start)
{
    const QString hour_str = hour_start.toString("yyyy-MM-dd HH:mm");

    auto finish = [&](const QString& reason) {
        log_info(QString("HOUR_JUMP_SKIPPED hour=%1 reason=%2").arg(hour_str).arg(reason));
        return true;
    };
    auto retry = [&](const QString& reason) {
        if (reason != m_hour_jump_last_reason)
            log_info(QString("HOUR_JUMP_WAIT hour=%1 reason=%2").arg(hour_str).arg(reason));
        m_hour_jump_last_reason = reason;
        return false;
    };

    if (m_operator_stopped)
        return finish("operator_stopped");

    // The output on air (not the one fading out)
    OATS::OutputPanel* on_air = nullptr;
    bool fading = false;
    for (OATS::OutputPanel* op : {m_outputA, m_outputB}) {
        if (op == nullptr || op->panel_status() != OATS::PanelStatus::PLAYING || op->schedule_item() == nullptr)
            continue;
        if (op->forced_fade_out())
            fading = true;
        else
            on_air = op;
    }
    if (on_air == nullptr)
        return fading ? retry("crossfade_in_progress") : finish("nothing_on_air");

    auto current = on_air->schedule_item();
    if (!current->planned_start().isValid())
        return finish(QString("no_plan sched_id=%1").arg(current->id()));
    if (current->planned_start() >= hour_start)
        return finish(QString("already_in_hour sched_id=%1 planned=%2")
                          .arg(current->id()).arg(current->planned_start().toString("yyyy-MM-dd HH:mm:ss")));

    // Header of the new hour
    const int n = static_cast<int>(m_schedule_items.size());
    const int head = head_index();
    int header = -1;
    for (int i = 0; i < n; ++i) {
        auto si = m_schedule_items[i].get();
        if (si->schedule_type() == OATS::ScheduleType::HOUR_HEADER && si->planned_start() == hour_start) {
            header = i;
            break;
        }
    }
    if (header < 0 || head < 0) {
        log_warn(QString("HOUR_JUMP_NO_HEADER hour=%1 items=%2").arg(hour_str).arg(n));
        return true;
    }

    // First playable item after the header, in broadcast order
    OATS::ScheduleItem* top = nullptr;
    for (int k = 1; k < n; ++k) {
        const int idx = (header + k) % n;
        if (idx == head)
            break;
        auto si = m_schedule_items[idx].get();
        if (si->schedule_type() == OATS::ScheduleType::HOUR_HEADER)
            break;   // the new hour has nothing playable
        if (si->audio() == nullptr ||
            si->item_status() == OATS::ItemStatus::PLAYED || si->item_status() == OATS::ItemStatus::PLAYING ||
            si->item_status() == OATS::ItemStatus::ERROR_01 || si->transition_type() == OATS::TransitionType::SKIP)
            continue;
        if (verify_playable(si)) {
            top = si;
            break;
        }
    }
    if (top == nullptr) {
        log_warn(QString("HOUR_JUMP_NO_ITEM hour=%1").arg(hour_str));
        return true;
    }

    OATS::OutputPanel* other = (on_air == m_outputA) ? m_outputB : m_outputA;

    // A fade-out still running on the other output: end it so the top of the hour can be cued
    if (other->panel_status() == OATS::PanelStatus::PLAYING || other->panel_status() == OATS::PanelStatus::PAUSED)
        stop_audio(other);

    if (!(other->panel_status() == OATS::PanelStatus::CUED && other->schedule_item() == top)) {
        top->set_play_channel(other->panel_name() == "A" ? ChannelA : ChannelB);
        if (top->schedule_type() == OATS::ScheduleType::COMM)
            cue_commercial_item(top, other);
        else
            cue_schedule_item(top, other);
    }

    if (!(other->panel_status() == OATS::PanelStatus::CUED && other->schedule_item() == top))
        return retry(QString("cue_failed out=%1 status=%2 to_sched_id=%3")
                         .arg(other->panel_name()).arg(static_cast<int>(other->panel_status())).arg(top->id()));

    // Items of the previous hour that will not be played
    int skipped = 0;
    for (int k = 1, cur = index_of(current->schedule_ref()); cur >= 0 && k < n; ++k) {
        auto si = m_schedule_items[(cur + k) % n].get();
        if (si == top)
            break;
        if (si->schedule_type() != OATS::ScheduleType::HOUR_HEADER &&
            (si->item_status() == OATS::ItemStatus::WAITING || si->item_status() == OATS::ItemStatus::CUED))
            ++skipped;
    }

    const bool is_break = current->schedule_type() == OATS::ScheduleType::COMM;

    log_info(QString("HOUR_JUMP hour=%1 out=%2 from_sched_id=%3 from_planned=%4 to_out=%5 to_sched_id=%6 to_planned=%7 skipped=%8 action=%9")
                 .arg(hour_str).arg(on_air->panel_name())
                 .arg(current->id()).arg(current->planned_start().toString("HH:mm:ss"))
                 .arg(other->panel_name())
                 .arg(top->id()).arg(top->planned_start().toString("HH:mm:ss"))
                 .arg(skipped)
                 .arg(is_break ? "AFTER_BREAK" : "FADE"));

    if (!is_break) {
        fade_audio(on_air);
        play_audio(other);
        if (other->panel_status() != OATS::PanelStatus::PLAYING)
            log_error(QString("HOUR_JUMP_PLAY_FAILED out=%1 to_sched_id=%2").arg(other->panel_name()).arg(top->id()));
    }

    go_to_current_hour();
    return true;
}

// Checks before cueing `si` on `op`. An output that is still on air (e.g. fading out after a
// MIX) must not get a new item: the item playing there would never be stopped and would stay
// green with status PLAYING. stop_audio() cues the output once it has stopped.
// A different item already cued there goes back to WAITING instead of staying CUED.
bool MainWindow::can_cue_on(OATS::ScheduleItem* si, OATS::OutputPanel* op)
{
    if (si == nullptr || op == nullptr)
        return false;

    if (op->panel_name() == "C")
        return true;   // jingle output keeps its own behaviour

    if (op->panel_status() == OATS::PanelStatus::PLAYING || op->panel_status() == OATS::PanelStatus::PAUSED) {
        if (op->schedule_item() != si && m_cue_deferred_logged_id != si->id()) {
            m_cue_deferred_logged_id = si->id();   // once per item: it is retried every tick
            log_info(QString("CUE_DEFERRED out=%1 sched_id=%2 (output still on air)")
                         .arg(op->panel_name()).arg(si->id()));
        }
        return false;
    }

    auto previous = op->schedule_item();
    if (op->panel_status() == OATS::PanelStatus::CUED && previous != nullptr && previous != si &&
        previous->item_status() == OATS::ItemStatus::CUED) {
        previous->set_item_status(OATS::ItemStatus::WAITING);
        previous->notify();
    }

    return true;
}

// Expected start times of the rest of the loaded schedule, from the moment `playing`
// really started on `op`: each item starts when the one before it ends (breaks count
// their spots). Only the displayed time changes; the scheduler's plan (planned_start)
// is kept, and is what is written back to the database.
void MainWindow::retime_from(OATS::ScheduleItem* playing, OATS::OutputPanel* op)
{
    if (playing == nullptr || playing->audio() == nullptr)
        return;

    const int n = static_cast<int>(m_schedule_items.size());
    const int head = head_index();
    const int start_idx = index_of(playing->schedule_ref());
    if (n == 0 || head < 0 || start_idx < 0)
        return;

    const long long elapsed_ms = (op != nullptr && op->start_tick_stamp() > 0)
                                     ? std::max(0LL, m_audio_tool.get_tick_count() - op->start_tick_stamp()) : 0;
    const QDateTime started = QDateTime::currentDateTime().addMSecs(-elapsed_ms);

    playing->set_schedule_time(started.time());

    QDateTime next_start = started.addMSecs(static_cast<qint64>(playing->audio()->playable_duration()));
    int retimed = 0;

    for (int k = 1; k < n; ++k) {
        const int idx = (start_idx + k) % n;
        if (idx == head)
            break;

        auto si = m_schedule_items[idx].get();
        if (si->audio() == nullptr || si->schedule_type() == OATS::ScheduleType::HOUR_HEADER)
            continue;
        if (si->item_status() == OATS::ItemStatus::PLAYED || si->item_status() == OATS::ItemStatus::ERROR_01)
            continue;

        si->set_schedule_time(next_start.time());
        next_start = next_start.addMSecs(static_cast<qint64>(si->audio()->playable_duration()));
        ++retimed;
    }

    const qint64 drift_s = playing->planned_start().isValid() ? playing->planned_start().secsTo(started) : 0;
    log_info(QString("SCHEDULE_RETIMED from_sched_id=%1 started=%2 drift_s=%3 items=%4")
                 .arg(playing->id()).arg(started.toString("HH:mm:ss")).arg(drift_s).arg(retimed));

    display_schedule();   // repaint the visible rows with the new times
}

OATS::ScheduleItem* MainWindow::blank_item()
{
    if (m_blank_item == nullptr) {
        m_blank_item = std::make_unique<OATS::ScheduleItem>();
        auto audio = std::make_shared<AUDIO::Audio>();
        audio->set_title("");
        audio->set_duration(0);
        m_blank_item->set_audio(std::move(audio));
        m_blank_item->set_schedule_type("SONG");
        m_blank_item->set_schedule_ref(-2);
        m_blank_item->set_transition_type(OATS::TransitionType::SKIP);
        m_blank_item->set_play_channel("X");
    }
    return m_blank_item.get();
}

// Re-point prev/next links of the item at `index` and of its neighbours.
// Safe for any index (out-of-range is ignored).
void MainWindow::relink_item(int index)
{
    auto si = schedule_item(index);
    if (si == nullptr)
        return;

    auto prev = schedule_item(index-1);
    auto next = schedule_item(index+1);

    si->set_prev_item(prev != nullptr ? prev : si);
    si->set_next_item(next != nullptr ? next : si);

    if (prev != nullptr)
        prev->set_next_item(si);
    if (next != nullptr)
        next->set_prev_item(si);
}

// True if a raw pointer elsewhere (outputs, current/cued item) refers to `si`.
bool MainWindow::is_referenced(const OATS::ScheduleItem* si) const
{
    if (si == nullptr)
        return false;

    if (m_current_playing_item.item == si || m_current_cued_item.item == si)
        return true;

    for (auto const& op : m_output_panels) {
        if (op->schedule_item() == si)
            return true;
    }

    return false;
}

void MainWindow::log_info(const QString info)
{
    OATS::PlayoutLog::info("oats", info);
}

void MainWindow::log_warn(const QString warning)
{
    OATS::PlayoutLog::warn("oats", warning);
}

void MainWindow::log_error(const QString error)
{
    OATS::PlayoutLog::error("oats", error);
}

// One line a minute so a silent log still proves OATS is alive, and so slow leaks or
// growing lists show up over days.
void MainWindow::heartbeat()
{
    auto status = [](OATS::OutputPanel* op) -> QString {
        if (op == nullptr)
            return "NONE";
        switch (op->panel_status()) {
        case OATS::PanelStatus::PLAYING: return "PLAYING";
        case OATS::PanelStatus::CUED:    return "CUED";
        case OATS::PanelStatus::PAUSED:  return "PAUSED";
        case OATS::PanelStatus::STOP:    return "STOP";
        case OATS::PanelStatus::PLAYED:  return "PLAYED";
        default:                         return "WAITING";
        }
    };

    QString process;
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        process += QString(" ws_mb=%1 priv_mb=%2").arg(pmc.WorkingSetSize / (1024 * 1024))
                                                  .arg(pmc.PrivateUsage / (1024 * 1024));
    }
    DWORD handles = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &handles))
        process += QString(" handles=%1").arg(handles);
    process += QString(" gdi=%1 user=%2").arg(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS))
                                          .arg(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS));
#endif

    OATS::PlayoutLog::info("oats.health",
        QString("HEARTBEAT uptime_s=%1%2 sched_items=%3 comm_breaks=%4 loaded_until=%5 "
                "out_A=%6 out_B=%7 out_C=%8 operator_stopped=%9 lag_max_ms=%10")
            .arg((QDateTime::currentMSecsSinceEpoch() - m_started_ms) / 1000)
            .arg(process)
            .arg(m_schedule_items.size())
            .arg(m_comm_breaks.size())
            .arg(m_loaded_until.toString("yyyy-MM-dd HH:mm"))
            .arg(status(m_outputA), status(m_outputB), status(m_outputC))
            .arg(m_operator_stopped ? "yes" : "no")
            .arg(m_lag_max_ms));

    m_lag_max_ms = 0;
}


