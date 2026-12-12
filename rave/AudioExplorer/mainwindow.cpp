#include <filesystem>
#include <algorithm>
#include <format>
#include <string>

#include <QDebug>
#include <QStandardItemModel>
#include <QMessageBox>
#include <QFileDialog>
#include <QJsonObject>
#include <QJsonDocument>
#include <QFile>
#include <QFileInfo>
#include <QModelIndex>

#include "mainwindow.h"
#include "./ui_mainwindow.h"
#include "datatoolbar.h"
#include "artistform.h"
//#include "audioform.h"
#include "foldernameform.h"
#include "trashcanform.h"
#include "setupform.h"
#include "bookedaudiocheckerform.h"

#include "../audio/audiolibrary.h"
#include "../audio/audiolibitem.h"
#include "../audio/artisttypeitem.h"
#include "../audio/genretypeitem.h"
#include "../audio/audiotool.h"
#include "../audio/genreform.h"
#include "../audio/audioconverter.h"
#include "../audio/mp3oggconverter.h"
#include "../audio/oggtooggconverter.h"
#include "../audio/mtstomp3converter.h"
#include "../audio/audiowaveformgenerator.h"
#include "../audio/audiofileinfo.h"

#include "../audio/editor/audiowaveform.h"
#include "../audio/editor/audioplayer.h"
#include "../audio/audiometer.h"
#include "../audio/audioform.h"

#include "../framework/baseentity.h"
#include "../framework/treeviewmodel.h"
#include "../framework/ravenexception.h"
#include "../framework/choicefield.h"
#include "../framework/letterfilterwidget.h"
#include "../framework/relationmapper.h"
#include "../framework/ravensetup.h"
#include "../framework/audio_store.h"

namespace fs = std::filesystem;

MainWindow::MainWindow(QApplication* qapp, const StationInfo& si,
                       const ConnInfo& ci, QWidget *parent)
    :QMainWindow(parent)
    ,ui(new Ui::MainWindow)
    ,m_qapp{qapp}
    ,m_letter_filter_widget{nullptr}
    ,m_cut_folder_id{-1}
    ,m_playing_audio{nullptr}
{
    log_info("Start mainwindow...");

    ui->setupUi(this);

    m_audio_player = std::make_shared<AUDIO::AudioPlayer>();
    m_audio_meter = std::make_unique<AUDIO::AudioMeter>(m_audio_player);

    // Menubar
    connect(ui->actTrashCan, &QAction::triggered, this, &MainWindow::open_trash_can);
    connect(ui->actSettings, &QAction::triggered, this, &MainWindow::open_settings);
    connect(ui->actExit, &QAction::triggered, this, &MainWindow::close);

    m_artist_toolbar = new DataToolBar();
    ui->hlArtist->addWidget(m_artist_toolbar);

    // Audio Tab
    connect(ui->btnSearchAudio, &QPushButton::clicked, this, &MainWindow::search_audio);
    connect(ui->edtSearchAudio, &QLineEdit::returnPressed, this, &MainWindow::search_audio);

    // Artist Data toolbar
    connect(m_artist_toolbar->add_button(), &QPushButton::clicked, this, &MainWindow::add_artist);
    connect(m_artist_toolbar->edit_button(), &QPushButton::clicked, this, &MainWindow::edit_artist);
    connect(m_artist_toolbar->delete_button(), &QPushButton::clicked, this, &MainWindow::delete_artist);
    connect(ui->btnSearchArtist, &QPushButton::clicked, this, &MainWindow::search_artist);
    connect(ui->edtSearchArtist, &QLineEdit::returnPressed, this, &MainWindow::search_artist);

    // Genre Data toolbar
    m_genre_toolbar = new DataToolBar();
    ui->hlGenre->addWidget(m_genre_toolbar);
    connect(m_genre_toolbar->add_button(), &QPushButton::clicked, this, &MainWindow::add_genre);
    connect(m_genre_toolbar->edit_button(), &QPushButton::clicked, this, &MainWindow::edit_genre);
    connect(m_genre_toolbar->delete_button(), &QPushButton::clicked, this, &MainWindow::delete_genre);

    // Operation buttons
    connect(ui->btnImport, &QPushButton::clicked, this, &MainWindow::import_audio);
    connect(ui->btnAudioProp, &QPushButton::clicked, this, &MainWindow::audio_properties);
    connect(ui->btnPlay, &QPushButton::clicked, this, &MainWindow::play_btn_clicked);

    // connect(ui->btnCueEdit, &QPushButton::clicked, this, &MainWindow::cue_edit);
    connect(ui->btnEditor, &QPushButton::clicked, this, &MainWindow::audio_editor);
    connect(ui->btnCut, &QPushButton::clicked, this, &MainWindow::cut_audio);
    connect(ui->btnPaste, &QPushButton::clicked, this, &MainWindow::paste_audio);
    connect(ui->btnDelete, &QPushButton::clicked, this, &MainWindow::delete_audio);

    style_ui();

    track_toolbar_icons();

    log_info("Create 1 audio data model...");

    m_audio_edm = std::make_unique<EntityDataModel>(std::make_shared<AUDIO::Audio>());

    log_info("Create 2 audio data model...");

    m_audio_entity_data_model = std::make_unique<EntityDataModel>(std::make_shared<AUDIO::Audio>());

    log_info("Create genre data model...");

    m_genre_entity_data_model = std::make_unique<EntityDataModel>(std::make_shared<AUDIO::Genre>());

    log_info("Setup audio folders...");
    setup_audio_folders();


    m_tracks_model = new QStandardItemModel(this);
    create_track_view_headers();
    set_track_view_column_width();

    m_audio_lib_item = std::make_unique<AUDIO::AudioLibItem>(m_tracks_model);

    ui->tvTracks->horizontalHeader()->setStretchLastSection(true);
    ui->tvTracks->setModel(m_tracks_model);
    ui->tvTracks->verticalHeader()->setVisible(false);

    connect(ui->tvTracks, &QTableView::doubleClicked, this, &MainWindow::track_double_clicked);
    ui->tvTracks->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->tvTracks, &QTableView::customContextMenuRequested, this, &MainWindow::track_context_menu);

    m_artist_model = new QStandardItemModel(this);
    m_artist_type_item = std::make_unique<AUDIO::ArtistTypeItem>(m_artist_model);
    ui->tvArtists->setModel(m_artist_model);
    connect(ui->tvArtists, &QTableView::clicked, this, &MainWindow::artist_selected);

    setup_artists_view();

    log_info("Fetch artist...");

    fetch_artist();

    log_info("Attach genre model to treeview...");

    m_genre_model = new QStandardItemModel(this);
    ui->tvGenre->setModel(m_genre_model);
    m_genre_type_item = std::make_unique<AUDIO::GenreTypeItem>(m_genre_model);
    ui->tvGenre->horizontalHeader()->setStretchLastSection(true);
    connect(ui->tvGenre, &QTableView::clicked, this, &MainWindow::genre_selected);

    setup_genre_view();

    log_info("Fetch genre...");
    fetch_genre();

    show_letter_filter();

    show_audio_meter();

    log_info("Create setup data model...");

    m_setup_edm = std::make_unique<EntityDataModel>(std::make_shared<RavenSetup>());

    log_info("Fetch setup data...");
    m_setup_edm->all();

    log_info("Setup data fetched.");

    //m_setup = dynamic_cast<RavenSetup*>(m_setup_edm->firstEntity().get());
    if (m_setup_edm->count() > 0)
        m_setup = dynamic_pointer_cast<RavenSetup>(m_setup_edm->firstEntity());

    // Fetch audio stores
    populate_audio_stores(m_audio_stores);

    log_info("Initialize editor processor...");

    m_editor_process = std::make_unique<QProcess>(this);

    // set taskbar
    std::string uname = std::format("Username: {}       ", ci.username);
    std::string station = std::format("Station: {}      ", si.station_name.toStdString());
    std::string db_ip = std::format("Host: {}      ", si.ip_address.toStdString());

    QLabel* station_label = new QLabel( QString::fromStdString(station));
    station_label->setStyleSheet("font-weight: bold; color: red");

    QStatusBar* sb = new QStatusBar(this);
    sb->addWidget(new QLabel(QString::fromStdString(uname)));

    sb->addWidget(station_label);
    sb->addWidget(new QLabel(QString::fromStdString(db_ip)));
    setStatusBar(sb);

    QString title = QString("Raven- Audio Explorer: %1").arg(si.station_name);

    ui->tabWidget->setCurrentIndex(0);
    setWindowTitle(title);

    m_playing_audio = new QLabel("");
    ui->hlPlayItem->addWidget(m_playing_audio);

    log_info("Main window created successfully.");

}

MainWindow::~MainWindow()
{
    delete ui;
    delete m_artist_toolbar;
    delete m_genre_toolbar;
    delete m_tracks_model;
    delete m_artist_model;
    delete m_genre_model;
    delete m_folder_model;
}

void MainWindow::style_ui()
{
    ui->btnPlay->setStyleSheet(
        "QToolButton:checked {"
        "    background-color: #689f38;"
        "    color: white;" // Optional: change text/icon color for contrast
        "}"
        );

    QString tree_style (R"(
            QTreeView::item:selected:active {
             background-color: #dce775;
             color: #121A14;
             font-weight: bold;
             }
            QTreeView::item:selected:!active {
             background-color: #dce775;
             color: #121A14;
             font-weight: bold;
             }
            )"
        );

    QString table_style (R"(
            QTableView::item:selected:active {
             background-color: #dce775;
             color: #121A14;
             font-weight: bold;
             }
            QTableView::item:selected:!active {
             background-color: #dce775;
             color: #121A14;
             font-weight: bold;
             }
            )"
        );

    ui->tvFolders->setStyleSheet(tree_style);
    ui->tvTracks->setStyleSheet(table_style);
}

void MainWindow::attach_folder_model()
{
    m_custom_treeview = new CustomTreeView;
    m_custom_treeview->setModel(m_folder_model);

    ui->hl_audio->addWidget(m_custom_treeview);

    ui->tvFolders->viewport()->installEventFilter(this);

    m_folder_model->rebuild_tree();
    ui->tvFolders->setModel(m_folder_model);
    m_folder_model->setHorizontalHeaderItem(0, new QStandardItem("Audio Library"));
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{

    if (watched == ui->tvFolders->viewport() && event->type() == QEvent::MouseButtonPress) {
        qDebug() << "Mouse Press...";
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
        QModelIndex index = ui->tvFolders->indexAt(mouseEvent->pos());

        qDebug() << "Clicked Index: " << index;


        if (!index.isValid()) {
            ui->tvFolders->clearSelection();
            ui->tvFolders->setCurrentIndex(QModelIndex());
        }
    }

    return QMainWindow::eventFilter(watched, event);

}

void MainWindow::setup_audio_folders()
{
    try{
        AudioLibrary audio_lib;
        auto tree_data = audio_lib.read_data_from_db();
        m_folder_model = new FRAMEWORK::TreeViewModel(tree_data, this);
        ui->tvFolders->setModel(m_folder_model);
        ui->tvFolders->setIconSize(QSize(25, 25));
        m_folders = tree_data;

        m_folder_model->setHorizontalHeaderItem(0, new QStandardItem("Audio Library"));
        //attach_folder_model();

        connect(ui->tvFolders, &QTreeView::clicked, this, &MainWindow::folder_clicked);

        ui->tvFolders->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(ui->tvFolders, &QTreeView::customContextMenuRequested, this, &MainWindow::folder_context_menu);

        connect_toolbutton_signals();

    }catch(DatabaseException& de){
        qDebug() << QString::fromStdString(de.errorMessage());
    }
}

void MainWindow::setup_artists_view()
{
    create_artist_view_headers();
    set_artist_view_columns_width();
}


void MainWindow::create_track_view_headers()
{
    m_tracks_model->setHorizontalHeaderItem(0, new QStandardItem("Track Title"));
    m_tracks_model->setHorizontalHeaderItem(1, new QStandardItem("Artist"));
    m_tracks_model->setHorizontalHeaderItem(2, new QStandardItem("Duration"));
    m_tracks_model->setHorizontalHeaderItem(3, new QStandardItem("Audio Type"));
    m_tracks_model->setHorizontalHeaderItem(4, new QStandardItem("Audio File"));
    m_tracks_model->setHorizontalHeaderItem(5, new QStandardItem("Folder"));
    m_tracks_model->setHorizontalHeaderItem(6, new QStandardItem("File Extension"));
}

void MainWindow::create_artist_view_headers()
{
    m_artist_model->setHorizontalHeaderItem(0, new QStandardItem("First Name"));
    m_artist_model->setHorizontalHeaderItem(1, new QStandardItem("Surname"));
    m_artist_model->setHorizontalHeaderItem(2, new QStandardItem("Fullname"));
    m_artist_model->setHorizontalHeaderItem(3, new QStandardItem("Artist Type"));
}

void MainWindow::set_artist_view_columns_width()
{
    enum Column{FirstName, Surname, FullName, ArtistType};

    ui->tvArtists->setColumnWidth(Column::FirstName, 200);
    ui->tvArtists->setColumnWidth(Column::Surname, 200);
    ui->tvArtists->setColumnWidth(Column::FullName, 350);
    ui->tvArtists->setColumnWidth(Column::ArtistType, 100);
}

void MainWindow::set_track_view()
{
    m_tracks_model->clear();
    m_audio_lib_item->clear();

    create_track_view_headers();
    set_track_view_column_width();
}

void MainWindow::set_track_view_column_width()
{
    enum Column{Title, Artist, Duration, AudioType, AudioFile, Folder, FileExt};
    ui->tvTracks->setColumnWidth(Column::Title, 300);
    ui->tvTracks->setColumnWidth(Column::Artist, 250);
    ui->tvTracks->setColumnWidth(Column::Duration, 100);
    ui->tvTracks->setColumnWidth(Column::AudioType, 150);
    ui->tvTracks->setColumnWidth(Column::AudioFile, 250);
    ui->tvTracks->setColumnWidth(Column::Folder, 250);
    ui->tvTracks->setColumnWidth(Column::FileExt, 150);
}

void MainWindow::folder_clicked(const QModelIndex& index)
{
    int folder_id = selected_folder_id();

    fetch_audio_for_folder(folder_id);

}

void MainWindow::fetch_audio_for_folder(int folder_id)
{
    auto audio = std::make_unique<AUDIO::Audio>();
    auto folder_filter = std::make_tuple(audio->folder()->qualified_column_name<AUDIO::Audio>(),"=", folder_id);
    //fetch_folder_audio(folder_filter);

    fetch_filtered_audio(folder_filter);

}

void MainWindow::track_toolbar_icons()
{
    QSize btn_icon_size(50, 50);

    ui->btnImport->setIconSize(btn_icon_size);
    ui->btnImport->setIcon(QIcon(":/images/media/icons/import_audio_02.bmp"));
    ui->btnImport->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    ui->btnAudioProp->setIconSize(btn_icon_size);
    ui->btnAudioProp->setIcon(QIcon(":/images/media/icons/audio_prop_sm.png"));
    ui->btnAudioProp->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    ui->btnPlay->setIconSize(btn_icon_size);
    ui->btnPlay->setIcon(QIcon(":/images/media/icons/listen02_sm.bmp"));
    ui->btnPlay->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    // ui->btnCueEdit->setIconSize(btn_icon_size);
    // ui->btnCueEdit->setIcon(QIcon(":/images/media/icons/cue_edit_02.bmp"));
    // ui->btnCueEdit->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    ui->btnEditor->setIconSize(btn_icon_size);
    ui->btnEditor->setIcon(QIcon(":/images/media/icons/audacity02.bmp"));
    ui->btnEditor->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    ui->btnCut->setIconSize(btn_icon_size);
    ui->btnCut->setIcon(QIcon(":/images/media/icons/cut_document02.bmp"));
    ui->btnCut->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    ui->btnPaste->setIconSize(btn_icon_size);
    ui->btnPaste->setIcon(QIcon(":/images/media/icons/paste02.bmp"));
    ui->btnPaste->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    ui->btnDelete->setIconSize(btn_icon_size);
    ui->btnDelete->setIcon(QIcon(":/images/media/icons/delete02.bmp"));
    ui->btnDelete->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    ui->btnSearchAudio->setIconSize(QSize(30,30));
    ui->btnSearchAudio->setIcon(QIcon(":/images/media/icons/search_audio.bmp"));
    ui->btnSearchAudio->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);



}

void MainWindow::track_context_menu(const QPoint& pos)
{
    if (ui->tvTracks->selectionModel()->selectedRows().size() == 0)
        return;

    QMenu context_menu("Context Menu", ui->tvTracks);

    QAction actPlay("Play audio", ui->tvTracks);
    connect(&actPlay, &QAction::triggered, this, &MainWindow::play_btn_clicked);

    QAction actStop("Stop play", ui->tvTracks);
    connect(&actPlay, &QAction::triggered, this, &MainWindow::stop_play);

    // QAction actCueEdit("Cue edit...", ui->tvTracks);
    // connect(&actCueEdit, &QAction::triggered, this, &MainWindow::cue_edit);

    QAction actEditor("Audio editor...", ui->tvTracks);
    connect(&actEditor, &QAction::triggered, this, &MainWindow::audio_editor);

    QAction actCutAudio("Cut audio", ui->tvTracks);
    connect(&actCutAudio, &QAction::triggered, this, &MainWindow::cut_audio);

    QAction actPasteAudio("Paste Audio", ui->tvTracks);
    connect(&actPasteAudio, &QAction::triggered, this, &MainWindow::paste_audio);

    QAction actProp("Audio properties...", ui->tvTracks);
    connect(&actProp, &QAction::triggered, this, &MainWindow::audio_properties);

    context_menu.addAction(&actPlay);
    context_menu.addAction(&actStop);
    context_menu.addSeparator();
    // context_menu.addAction(&actCueEdit);
    context_menu.addAction(&actEditor);
    context_menu.addSeparator();
    context_menu.addAction(&actCutAudio);
    context_menu.addAction(&actPasteAudio);
    context_menu.addSeparator();
    context_menu.addAction(&actProp);

    context_menu.exec(ui->tvTracks->mapToGlobal(pos));
}

void MainWindow::folder_context_menu(const QPoint& pos)
{
    QMenu context_menu("Context Menu", ui->tvFolders);

    QAction actNew("New Folder", ui->tvFolders);
    connect(&actNew, &QAction::triggered, this, &MainWindow::create_new_folder);
    actNew.setIcon(QIcon(":/images/media/icons/add.png"));

    QAction actRename("Rename Folder", ui->tvFolders);
    connect(&actRename, &QAction::triggered, this, &MainWindow::rename_folder);
    actRename.setIcon(QIcon(":/images/media/icons/edit.png"));

    QAction actCut("Cut Folder", ui->tvFolders);
    connect(&actCut, &QAction::triggered, this, &MainWindow::cut_folder);
    actCut.setIcon(QIcon(":/images/media/icons/cut.png"));

    QAction actPaste("Paste Folder", ui->tvFolders);
    connect(&actPaste, &QAction::triggered, this, &MainWindow::paste_folder);
    actPaste.setIcon(QIcon(":/images/media/icons/paste.png"));

    QAction actDelete("Delete Folder", ui->tvFolders);
    connect(&actDelete, &QAction::triggered, this, &MainWindow::delete_folder);
    actDelete.setIcon(QIcon(":/images/media/icons/delete.png"));

    context_menu.addAction(&actNew);
    context_menu.addAction(&actRename);
    context_menu.addSeparator();
    context_menu.addAction(&actCut);
    context_menu.addAction(&actPaste);
    context_menu.addSeparator();
    context_menu.addAction(&actDelete);
    context_menu.exec(ui->tvFolders->mapToGlobal(pos));

}

void MainWindow::connect_toolbutton_signals()
{
    connect(ui->tbNew, &QToolButton::clicked, this, &MainWindow::create_new_folder);
    ui->tbNew->setIconSize(QSize(40,40));
    ui->tbNew->setIcon(QIcon(":/images/media/icons/new_folder2_sm.bmp"));
    ui->tbNew->setToolTip("New Folder");


    connect(ui->tbRename, &QToolButton::clicked, this, &MainWindow::rename_folder);
    ui->tbRename->setIconSize(QSize(40,40));
    ui->tbRename->setIcon(QIcon(":/images/media/icons/edit_folder2_sm.bmp"));
    ui->tbRename->setToolTip("Rename Selected Folder");

    connect(ui->tbCut, &QToolButton::clicked, this, &MainWindow::cut_folder);
    ui->tbCut->setIconSize(QSize(40,40));
    ui->tbCut->setIcon(QIcon(":/images/media/icons/cut.png"));
    ui->tbCut->setToolTip("Cut Selected Folder");

    connect(ui->tbPaste, &QToolButton::clicked, this, &MainWindow::paste_folder);
    ui->tbPaste->setIconSize(QSize(40,40));
    ui->tbPaste->setIcon(QIcon(":/images/media/icons/paste_folder_sm.bmp"));
    ui->tbPaste->setToolTip("Paste Cut Folder");

    connect(ui->tbDelete, &QToolButton::clicked, this, &MainWindow::delete_folder);
    ui->tbDelete->setIconSize(QSize(40,40));
    ui->tbDelete->setIcon(QIcon(":/images/media/icons/delete_folder_sm.bmp"));
    ui->tbDelete->setToolTip("Delete Selected Folder");
}


int MainWindow::selected_folder_id()
{
   auto selected_indexes = ui->tvFolders->selectionModel()->selectedIndexes();
    int id = 0;
    if (selected_indexes.size() > 0 ){
        auto selected_index = selected_indexes[0];
        id = selected_index.data(Qt::UserRole).toInt();
    }
    return id;
}

int MainWindow::selected_folder_row()
{
   auto selected_indexes = ui->tvFolders->selectionModel()->selectedIndexes();
    int row = 0;
    if (selected_indexes.size() > 0 ){
        auto selected_index = selected_indexes[0];
        row = selected_index.row();
    }
    return row;

}

void MainWindow::create_new_folder()
{
    auto folder_name_form = std::make_unique<FolderNameForm>("",this);

    if (folder_name_form->exec() > 0)
    {
        std::string folder_name = folder_name_form->folder_name().toStdString();

        int id;
        int parent_id = selected_folder_id();
        try{
            id = create_folder_to_db(folder_name, parent_id);
        }catch(DatabaseException& de){
            qDebug() << QString::fromStdString(de.errorMessage());
        }

        ui->tvFolders->setModel(nullptr);

        FRAMEWORK::NodeData* nd = new FRAMEWORK::NodeData();
        nd->id = id;
        nd->parent_id = parent_id;
        nd->name = folder_name;
        m_folders.push_back(nd);

        delete m_folder_model;
        m_folder_model = new FRAMEWORK::TreeViewModel(m_folders, this);
        ui->tvFolders->setModel(m_folder_model);
        m_folder_model->setHorizontalHeaderItem(0, new QStandardItem("Audio Library"));

        auto current_row = selected_folder_row();
        QModelIndex index = m_folder_model->index(current_row, 0, QModelIndex());

        ui->tvFolders->setCurrentIndex(index);
        ui->tvFolders->expand(index);
    }
}

int MainWindow::create_folder_to_db(const std::string& folder_name, int parent_id)
{
    std::stringstream sql;
    sql << "Insert into rave_folder (folder_name, parent) Values ('"+folder_name+"'"
        << ","+std::to_string(parent_id)+") RETURNING id";

    EntityDataModel edm;
    return edm.insert_returning_id(sql.str());
}

void MainWindow::rename_folder()
{
    int folder_id = ui->tvFolders->selectionModel()->currentIndex().data(Qt::UserRole).toInt();
    QString folder_name =  m_folder_model->itemFromIndex(ui->tvFolders->currentIndex())->text();
    auto folder_name_form = std::make_unique<FolderNameForm>(folder_name, this);

    if (folder_name_form->exec() > 0){
        QString new_name = folder_name_form->folder_name();
        try{
            update_folder_name_db(folder_id, new_name.toStdString());
            QStandardItem* item = m_folder_model->itemFromIndex(ui->tvFolders->currentIndex());
            item->setText(new_name);
        } catch(DatabaseException& de) {
            showMessage(de.errorMessage());
        }
    }
}

void MainWindow::cut_folder()
{
    m_cut_folder_id = ui->tvFolders->selectionModel()->currentIndex().data(Qt::UserRole).toInt();
}

void MainWindow::paste_folder()
{
    int new_parent_id = ui->tvFolders->selectionModel()->currentIndex().data(Qt::UserRole).toInt();

    try{
        update_folder_parent(m_cut_folder_id, new_parent_id);
        update_folder_view(new_parent_id);
    } catch (DatabaseException& de) {
        showMessage(de.errorMessage());
    }
}


void MainWindow::update_folder_view(int new_parent_id)
{
    for (auto folder : m_folders){
        if (folder->id == m_cut_folder_id){
            folder->parent_id = new_parent_id;
            break;
        }
    }

    auto current_row = ui->tvFolders->selectionModel()->currentIndex().row();
    ui->tvFolders->setModel(nullptr);
    delete m_folder_model;

//    m_folder_model = new TreeViewModel(m_folders, this);
    ui->tvFolders->setModel(m_folder_model);
    m_folder_model->setHorizontalHeaderItem(0, new QStandardItem("Audio Library"));

    QModelIndex index = m_folder_model->index(current_row, 0, QModelIndex());
    ui->tvFolders->setCurrentIndex(index);
    ui->tvFolders->expand(index);

}

void MainWindow::update_folder_name_db(int folder_id, std::string new_name)
{
    std::stringstream sql;
    sql << "Update rave_folder set folder_name = '"+new_name+"'"
        << " Where id = "+std::to_string(folder_id);
    EntityDataModel edm;
    edm.executeRawSQL(sql.str());
}

void MainWindow::update_folder_parent(int folder_id, int new_parent_id)
{
    std::stringstream sql;
    sql << "Update rave_folder set parent = "+std::to_string(new_parent_id)
        << " Where id = "+std::to_string(folder_id);
    EntityDataModel edm;
    edm.executeRawSQL(sql.str());
}


void MainWindow::delete_folder()
{
    // if folder is empty, delete.
    int folder_id = ui->tvFolders->selectionModel()->currentIndex().data(Qt::UserRole).toInt();

    if (!is_folder_empty(folder_id)){
        showMessage("Cannot delete a folder with content!");
        return;
    }

    try{
        delete_folder_db(folder_id);
        auto mod_index = ui->tvFolders->selectionModel()->currentIndex();
        ui->tvFolders->model()->removeRow(mod_index.row(), mod_index.parent());
    }catch(DatabaseException& de) {
        showMessage("DB Error: "+de.errorMessage());
    }
}

bool MainWindow::is_folder_empty(int folder_id)
{
    auto audio = std::make_unique<AUDIO::Audio>();
    std::string column_name = audio->folder()->dbColumnName();
    std::unique_ptr<EntityDataModel> edm = std::make_unique<EntityDataModel>(std::move(audio));
    auto audio_filter = std::make_tuple(column_name, " = ", folder_id);
    auto filter = edm->prepareFilter(audio_filter);

    edm->search(filter);

    return (edm->count() == 0) ? true : false;

}

void MainWindow::delete_folder_db(int folder_id)
{
    std::stringstream sql;
    sql << "Delete from rave_folder where id = "+std::to_string(folder_id);


    EntityDataModel edm;
    edm.executeRawSQL(sql.str());
}


void MainWindow::artist_selected(const QModelIndex& index)
{
    auto first_name_column = ui->tvArtists->model()->index(index.row(), ArtistColumn::FirstName);
    auto artist_id = first_name_column.data(Qt::UserRole).toInt();
    auto audio = std::make_unique<AUDIO::Audio>();
    //std::string filter_str = make_selection(m_artist_entity_data_model.get(), audio->artist()->dbColumnName(), artist_id);
    std::string filter_str = make_selection(m_artist_manager.model().get(), audio->artist()->dbColumnName(), artist_id);
    fetch_audio(filter_str);
}

void MainWindow::genre_selected(const QModelIndex& index)
{
    auto genre_column = ui->tvGenre->model()->index(index.row(), GenreColumn::GenreName);
    auto genre_id = genre_column.data(Qt::UserRole).toInt();
    auto audio = std::make_unique<AUDIO::Audio>();
    std::string filter_str = make_selection(m_genre_entity_data_model.get(), audio->genre()->dbColumnName(), genre_id);
    fetch_audio(filter_str);
}

std::string MainWindow::make_selection(EntityDataModel* edm, std::string column_name, int id)
{
    auto filter = std::make_tuple(column_name, " = ", id);
    std::string filter_str = edm->prepareFilter(filter);
    return filter_str;
}
void MainWindow::fetch_audio(const std::string filter)
{
    m_audio_entity_data_model->clearEntities();
    m_audio_entity_data_model->search(filter);
    show_audio_data();
}


void MainWindow::fetch_folder_audio(FRAMEWORK::RelationMapper* r_mapper)
{
    m_audio_entity_data_model->clearEntities();

    auto audio = dynamic_cast<AUDIO::Audio*>(m_audio_entity_data_model->get_entity().get());


    try{

        m_audio_entity_data_model->readRaw(r_mapper->query());

    } catch(DatabaseException& de) {
        showMessage(de.errorMessage()); // write to log file
    }

    r_mapper->map_data();


    for (auto const& [record_id, record] : r_mapper->mapped_entities())
    {

        auto audio_uPtr = std::make_unique<AUDIO::Audio>();

        bool audio_is_constructed = false;

        for (auto const& [table_name, entities] : record)
        {

            for (auto const& entity : entities)
            {

                if (audio_uPtr->tableName() == entity->tableName() &&
                    !audio_is_constructed){
                    if (entity->id() > -1 ){
                        auto audio_ptr = dynamic_cast<AUDIO::Audio*>(entity.get());
                        *audio_uPtr.get() = *audio_ptr;
                        audio_is_constructed = true;
                        break;
                    }
                }

                auto const& artist = audio_uPtr->artist()->data_model_entity();
                if (artist == nullptr){
                    continue;
                }

                if (artist->tableName() == entity->tableName()){
                    auto artist_ptr = dynamic_cast<AUDIO::Artist*>(entity.get());

                    auto artist_uptr = std::make_unique<AUDIO::Artist>();
                    *artist_uptr.get() = *artist_ptr;
                    audio->artist()->set_fk_entity(std::move(artist_uptr));
                }

                auto const& folder = audio_uPtr->folder()->data_model_entity();
                if (folder == nullptr){
                    continue;
                }

                if (folder->tableName() == entity->tableName()){
                    auto folder_ptr = dynamic_cast<AUDIO::Folder*>(entity.get());
                    auto folder_uptr = std::make_unique<AUDIO::Folder>();

                    *folder_uptr.get() = *folder_ptr;
                    audio->folder()->set_fk_entity(std::move(folder_uptr));
                }

            }

        }

        if (audio_uPtr->audio_type()->value() != ""){
            m_audio_entity_data_model->add_entity(std::move(audio_uPtr));
        }

    }
    show_audio_data();

}

void MainWindow::show_audio_data()
{
    set_track_view();

    for(auto& [name, entity] : m_audio_entity_data_model->modelEntities())
    {
        AUDIO::Audio* audio = dynamic_cast<AUDIO::Audio*>(entity.get());

        if (audio->audio_type()->displayName() == "Song")
            m_audio_lib_item->create_row_item<AUDIO::SongAudioLibItem>(audio);

        if (audio->audio_type()->displayName() == "Jingle")
            m_audio_lib_item->create_row_item<AUDIO::JingleAudioLibItem>(audio);

        if (audio->audio_type()->displayName() == "Commercial")
            m_audio_lib_item->create_row_item<AUDIO::CommercialAudioLibItem>(audio);
    }

}

//*-------

void MainWindow::fetch_artist(const std::string filter)
{
    m_artist_manager.fetch_data(filter);
    show_artist_data();
}

void MainWindow::show_artist_data()
{
    m_artist_model->clear();
    setup_artists_view();

    for(auto& [name, entity] : m_artist_manager.model()->modelEntities())
    {
        AUDIO::Artist* artist = dynamic_cast<AUDIO::Artist*>(entity.get());

        if (artist->artist_type()->displayName() == "Female")
            m_artist_type_item->create_row_item<AUDIO::FemaleArtistTypeItem>(artist);

        if (artist->artist_type()->displayName() == "Male")
            m_artist_type_item->create_row_item<AUDIO::MaleArtistTypeItem>(artist);

        if (artist->artist_type()->displayName() == "Group")
            m_artist_type_item->create_row_item<AUDIO::GroupArtistTypeItem>(artist);
    }

}

void MainWindow::add_artist()
{
    std::unique_ptr<AUDIO::Artist> artist = std::make_unique<AUDIO::Artist>();
    std::unique_ptr<ArtistForm> art_form = std::make_unique<ArtistForm>(artist.get());
    if (art_form->exec() > 0){
        m_artist_manager.create(std::move(artist));
        show_artist_data();
    }
}

void MainWindow::edit_artist()
{
    auto search_value = get_search_value(ui->tvArtists, ArtistColumn::FullName);
    auto artist = m_artist_manager.find_artist(search_value);
    if (artist == nullptr)
        return;

    std::unique_ptr<ArtistForm> dlg = std::make_unique<ArtistForm>(artist);
    if(dlg->exec() > 0){
        try{
            update_table_view_record(ui->tvArtists, artist->tableViewValues());
            m_artist_manager.update(artist);
            }
            catch(DatabaseException& de){
                showMessage(de.errorMessage());
            }
        }else{
            dlg = nullptr;
        }

}

void MainWindow::delete_artist()
{
    std::string search_value = get_search_value(ui->tvArtists, ArtistColumn::FullName);
    AUDIO::Artist* artist = m_artist_manager.find_artist(search_value);
    if (artist == nullptr)
        return;

    if (m_artist_manager.artist_has_audio(artist)){
        showMessage("Arist is attached to existing audio!");
        return;
     }

    try{
        m_artist_manager.delete_artist(artist);
        remove_tv_selected_row(ui->tvArtists);
    }catch (DatabaseException& de) {
        showMessage("Error deleting!: "+de.errorMessage());
    }

}


//*-------

void MainWindow::setup_genre_view()
{
    create_genre_view_headers();
    set_genre_view_columns_width();
}

void MainWindow::add_genre()
{
    std::unique_ptr<AUDIO::Genre> genre = std::make_unique<AUDIO::Genre>();
    std::unique_ptr<GenreForm> gen_form = std::make_unique<GenreForm>(genre.get());
    if (gen_form->exec() > 0){
        m_genre_entity_data_model->createEntity(std::move(genre));
        show_genre_data();
    }
}

void MainWindow::edit_genre()
{
    auto search_value = get_search_value(ui->tvGenre, GenreColumn::GenreName);
    if (search_value.empty())
        return;

    std::shared_ptr<BaseEntity> be = m_genre_entity_data_model->findEntityByName(search_value);
    if (be == nullptr)
        return;

    std::unique_ptr<GenreForm> dlg(nullptr);
    AUDIO::Genre* entity = dynamic_cast<AUDIO::Genre*>(be.get());
    dlg = std::make_unique<GenreForm>(entity);
    if(dlg->exec() > 0){
        try{
            update_table_view_record(ui->tvGenre, entity->tableViewValues());
            m_genre_entity_data_model->updateEntity(*entity);
            m_genre_entity_data_model->all();
            }
            catch(DatabaseException& de){
                showMessage(de.errorMessage());
            }
        }else{
            dlg = nullptr;
        }
}


void MainWindow::delete_genre()
{
    delete_entity(m_genre_entity_data_model.get(), ui->tvGenre, GenreColumn::GenreName);
}



void MainWindow::create_genre_view_headers()
{
    m_genre_model->setHorizontalHeaderItem(0, new QStandardItem("Genre Name"));
}

void MainWindow::set_genre_view_columns_width()
{
    enum Column{GenreName};
    ui->tvGenre->setColumnWidth(Column::GenreName, 200);
}

void MainWindow::fetch_genre(const std::string filter)
{
    if (filter.empty()){
        m_genre_entity_data_model->all();
    }else{
        m_genre_entity_data_model->search(filter);
    }

    show_genre_data();
}

void MainWindow::show_genre_data()
{
    m_genre_model->clear();
    setup_genre_view();

    for(auto& [name, entity] : m_genre_entity_data_model->modelEntities()){
        AUDIO::Genre* genre = dynamic_cast<AUDIO::Genre*>(entity.get());
        m_genre_type_item->create_row_item<AUDIO::GeneralGenreTypeItem>(genre);
    }
}

void MainWindow::delete_entity(EntityDataModel* edm, QTableView* tv, int col)
{
    if (selected_row_id(tv) < 0)
        return;

    std::shared_ptr<BaseEntity> entity = find_selected_entity(edm, tv, col);

    if (okay_to_delete(entity)){

        entity->setDBAction(DBAction::dbaDELETE);

        try{
            edm->deleteEntity(*entity);
            remove_tv_selected_row(tv);
        } catch (DatabaseException& de){
            showMessage(de.errorMessage());
        }
    }
}

bool MainWindow::okay_to_delete(const std::shared_ptr<BaseEntity> entity)
{
    QMessageBox::StandardButton result_btn = QMessageBox::Yes;
    result_btn = QMessageBox::question(this, "Audio Explorer",
                          tr("Are you sure you want to delete?"),
                          QMessageBox::No | QMessageBox::Yes,
                          QMessageBox::No);

    return (result_btn == QMessageBox::Yes) ? true : false;
}

void MainWindow::remove_tv_selected_row(QTableView* tv)
{
    tv->model()->removeRow(selected_row_id(tv));
}

void MainWindow::track_double_clicked(const QModelIndex& /*index*/)
{
    audio_properties();
}

std::string MainWindow::get_search_value(const QTableView* tv, int col)
{
    qDebug() << "get_search_value";

    auto mod_index = tv->selectionModel()->currentIndex();

    // qDebug() << "Current Index: " << mod_index ;

    // QItemSelectionModel* select = tv->selectionModel();
    //QModelIndex mod_index = select->
    // if (mod_index.isValid())
    //     return "";

    //qDebug() << "Model Index: " << mod_index;

   //auto col_value = tv->model()->data(mod_index, col).toString();

    QVariant data = tv->selectionModel()->model()->data(mod_index, Qt::UserRole);

    //std::string search_value = col_value.toStdString();
    QString search_value = data.toString();

    qDebug() << "Search Value: " << search_value;

    return search_value.toStdString();
}

std::shared_ptr<BaseEntity> MainWindow::find_selected_entity(EntityDataModel* edm, QTableView* tv, int col)
{
    std::string search_value = get_search_value(tv, col);
    std::shared_ptr<BaseEntity> entity = edm->findEntityByName(search_value);
    return entity;
}

void MainWindow::update_table_view_record(QTableView* tv,
        const std::vector<std::string> values)
{
    int col = 0;
    for (auto value : values){
        QVariant qvalue(QString::fromStdString(value));
        QModelIndex model_index = tv->model()->index(selected_row_id(tv), col);
        QAbstractItemModel* model = tv->model();
        model->setData(model_index, qvalue);
        ++col;
    }
}

int MainWindow::selected_row_id(QTableView* tv)
{
    if (tv->selectionModel()->selectedRows().size() > 0)
        return tv->selectionModel()->selectedRows()[0].row();
    return -1;
}

void MainWindow::search_audio()
{
    if (ui->edtSearchAudio->text().isEmpty())
        return;
    auto audio = std::make_unique<AUDIO::Audio>();
    auto filter =  std::make_tuple(audio->title()->qualified_column_name<AUDIO::Audio>(),
                                   "like",
                                   ui->edtSearchAudio->text().toStdString());
    fetch_filtered_audio(filter);
}

void MainWindow::search_artist()
{
    if (ui->edtSearchArtist->text().isEmpty()){
        fetch_artist();
        return;
    }

    std::string search_value = ui->edtSearchArtist->text().toStdString();
    auto artist = std::make_unique<AUDIO::Artist>();
    auto artist_filter = std::make_tuple(artist->fullName()->dbColumnName(), "IGNORE-CASE", search_value);
    std::string filter_str = m_artist_manager.model()->prepareFilter(artist_filter);


    fetch_artist(filter_str);
}


void MainWindow::import_audio()
{
    int folder_id = selected_folder_id();

    if (folder_id == 0){
        showMessage("Please select folder for import");
        return;
    }

    auto audio_filepath = QFileDialog::getOpenFileName(this,
                                                       tr("Import Audio"), QDir::currentPath(),
                                                       tr("MP3 Files (*.mp3);; OGG Files (*.ogg);; MTS Files (.*mts);; Wave Files (*.wav)"));
    if (audio_filepath.isEmpty())
        return;

    auto new_audio = std::make_shared<AUDIO::Audio>(audio_filepath.toStdString());
    new_audio->set_folder(folder_id);
    new_audio->set_file_path(m_setup->audio_folder()->value());
    new_audio->set_play_count(0);

    auto* audio_form = new AUDIO::AudioForm(new_audio);
    if (audio_form->exec())
    {
        log_info(QString("Creating audio %1").arg(new_audio->source_filepath()->to_qstring()));

        int audio_id = create_audio_file(new_audio);

        if (audio_id == -1) {
            log_error("Failed to create audio - audio import aborted!");
            return;
        }

        fetch_audio_for_folder(folder_id);

        log_info(QString("Audio saved - ID: %1").arg(audio_id));

    }

}

void MainWindow::populate_audio_stores(std::vector<std::string>& audio_stores)
{
    auto edm_stores = std::make_unique<EntityDataModel>(
        std::make_unique<AudioStore>());

    edm_stores->all();
    auto provider = edm_stores->getDBManager()->provider();
    if (provider->cacheSize() == 0)
        return;

    provider->cache()->first();

    std::string store_path;

    do {
        auto it_begin = provider->cache()->currentElement()->begin();
        auto it_end = provider->cache()->currentElement()->end();

        for (; it_begin != it_end; ++it_begin) {
            std::string field_name = (*it_begin).first;
            std::string field_value = (*it_begin).second;

            if (field_name == "store_path") {
                if (!field_value.empty()) {
                    store_path = field_value;
                    std::cout << store_path << '\n';
                }

            }
        }

        audio_stores.push_back(store_path);

        provider->cache()->next();

    } while (!provider->cache()->isLast());

}


void MainWindow::rollback_import_process(ImportResult&  import_result)
{
    for (auto& file : import_result.temp_files){
        //delete_temp_file(file);
    }
   // delete_audio_record_from_db(audio_id)
   m_audio_converter->remove_ogg_file();
   m_wave_gen->remove_wave_file();
}


int MainWindow::write_audio_to_db(std::unique_ptr<AUDIO::Audio> audio)
{
    int id = -1;

    try{

        id = m_audio_edm->createEntity(std::move(audio));
    } catch (DatabaseException& de) {
        showMessage(de.errorMessage());
        return id;
    }

    return id;
}

FileOperationResult MainWindow::copy_new_audio_to_library(int audio_id, const QString ogg_filename)
{
    AUDIO::AudioTool at;
    auto audio_filename = at.make_audio_filename(audio_id);

    auto new_audio_file = m_setup->audio_folder()->value()+audio_filename+".ogg";

    //auto src_audio_path = fs::path(m_audio_converter->ogg_filename().toStdString());
    auto src_audio_path = fs::path(ogg_filename.toStdString());

    auto dst_audio_path = fs::path(new_audio_file);

    try{
        fs::copy(src_audio_path, dst_audio_path);
    } catch (fs::filesystem_error& fe) {
        qDebug() << "Failed to copy new audio file to dest";
        return std::make_tuple(false, new_audio_file);
    }

    return std::make_tuple(true, new_audio_file);
}

FileOperationResult MainWindow::copy_wave_file_to_library(int audio_id, const QString wave_file)
{
    AUDIO::AudioTool at;
    auto audio_filename = at.make_audio_filename(audio_id);

    auto new_audio_wave_file = m_setup->audio_folder()->value()+audio_filename+".png";
    //auto src_wave_path(m_wave_gen->wave_filename().toStdString());
    auto src_wave_path(wave_file.toStdString());
    auto dst_wave_path(new_audio_wave_file);

    try{
        fs::copy(src_wave_path, dst_wave_path);
    } catch (fs::filesystem_error& fe) {
        qDebug() << "Failed to copy new wave file to dest";
        return std::make_tuple(false, new_audio_wave_file);
    }

    return std::make_tuple(true, new_audio_wave_file);
}

FileOperationResult MainWindow::create_adf_file(int audio_id, AudioFile af)
{
    dbgln("create_adf_file:: "+QString::number(audio_id));

    AUDIO::AudioTool at;
    auto audio_filename = at.make_audio_filename(audio_id);

    dbgln("create_adf_file:: "+QString::fromStdString(audio_filename));

    auto adf_filename = m_setup->audio_folder()->value()+audio_filename+".adf";
    af.set_adf_file(adf_filename);
    af.set_audio_lib_path(m_setup->audio_folder()->value());
    af.set_ogg_short_filename(audio_filename+".ogg");

    AUDIO::ADFRepository adf_repo;
    return std::make_tuple(adf_repo.write(af), adf_filename);
}

void MainWindow::audio_properties()
{
    auto search_value = get_search_value(ui->tvTracks, TrackColumns::Title);

    if (search_value.empty())
        return;

    std::shared_ptr<BaseEntity> be = m_audio_entity_data_model->find_entity_by_id(std::stoi(search_value)); //  findEntityByName(search_value);
    if (be == nullptr)
        return;


    //AUDIO::Audio* audio = dynamic_cast<AUDIO::Audio*>(be.get());
    std::shared_ptr<AUDIO::Audio> audio = dynamic_pointer_cast<AUDIO::Audio>(be);

    // if(!audio->audio_lib_path()->value().empty())
    //     audio->set_file_path(audio->audio_lib_path()->value());


    std::unique_ptr<AUDIO::AudioForm> audio_form = std::make_unique<AUDIO::AudioForm>(audio);
    if (audio_form->exec() > 0){
        try{
                update_table_view_record(ui->tvTracks, audio->tableViewValues());

        // std::unique_ptr<AUDIO::AudioForm> audio_form = std::make_unique<AUDIO::AudioForm>(audio);

                m_audio_entity_data_model->updateEntity(*audio);
                //m_audio_entity_data_model->all();
            }
            catch(DatabaseException& de){
                showMessage(de.errorMessage());
            }
    }


}


void MainWindow::play_btn_clicked()
{
    // if (selected_row_id(ui->tvTracks) < 0)
    //     return;

    if (!ui->btnPlay->isChecked()){
        stop_play();
        ui->btnPlay->setText("Play");
        ui->btnPlay->setChecked(false);
    } else {
        if (play_audio()){
            ui->btnPlay->setText("Stop");
            ui->btnPlay->setChecked(true);
        }
    }
}

bool MainWindow::play_audio()
{
    auto audio = get_selected_audio();
    if (audio == nullptr)
        return false;

    QFileInfo fi(audio->full_audio_filename());
    QString abs_path = fi.absolutePath()+"/";

    abs_path = abs_path.replace("/", "\\") ;
    std::string path_str = abs_path.toStdString();

    // Check if the path to the audio is in the audio stores
    if (std::find(m_audio_stores.begin(), m_audio_stores.end(), path_str) == m_audio_stores.end()) {
        return false;
    }

    if (!audio_file_exists(audio->full_audio_filename()))
        return false;

    AudioFile af(audio->full_audio_filename().toStdString());

    m_audio_player->set_audio_file(af);

    m_playing_audio->setText(audio->title()->to_qstring());

    connect(m_audio_player.get(), &AUDIO::AudioPlayer::end_of_play, this, &MainWindow::end_of_play);
    m_audio_player->play_audio(audio->full_audio_filename());

    return true;

}

bool MainWindow::audio_file_exists(const QString& audio_file)
{
    if (QFile::exists(audio_file))
        return true;

    std::string msg = std::format("Audio file `{}` does not exists!",
                                  audio_file.toStdString());
    showMessage(msg);
    return false;
}

void MainWindow::stop_play()
{
    if (m_audio_player != nullptr)
        m_audio_player->stop_play();

    m_playing_audio->setText("");
}

void MainWindow::end_of_play()
{
    qDebug() << "Play ended ...";
    ui->btnPlay->setChecked(false);
    ui->btnPlay->setText("Play");
    m_playing_audio->setText("");
}

AUDIO::Audio* MainWindow::get_selected_audio()
{
    AUDIO::Audio* audio = nullptr;

    auto selected_indexes = ui->tvTracks->selectionModel()->selectedIndexes();
    if (selected_indexes.size() == 0)
        return audio;

    auto selected_index = selected_indexes[0];
    int audio_id = selected_index.data(Qt::UserRole).toInt();


    /*
    auto mod_index = ui->tvTracks->currentIndex();
    auto first_col = ui->tvTracks->model()->index(mod_index.row(), 0);
    auto audio_id = first_col.data(Qt::UserRole).toInt();
    if (audio_id == 0)
        return nullptr;
    */

    audio = m_audio_lib_item->find_audio_by_id(audio_id);

    return audio;
}


void MainWindow::cue_edit()
{
    auto audio = get_selected_audio();

    if (audio == nullptr)
        return;

    if (!audio_file_exists(audio->full_audio_filename()))
        return;

    QFileInfo fi(audio->full_audio_filename());

    AudioFile aud_file(audio->full_audio_filename().toStdString());

    aud_file.set_id(audio->id());
    aud_file.set_audio_title(audio->title()->value());
    aud_file.set_short_desc("");
    aud_file.set_artist_name(audio->artist_fullname());
    aud_file.set_audio_path(audio->file_path()->value());
    aud_file.set_audio_type(audio->audio_type()->displayName());

    aud_file.set_duration(audio->duration()->value());

    aud_file.set_ogg_filename(fi.fileName().toStdString());
    aud_file.set_ogg_short_filename(audio->full_audio_filename().toStdString());
    aud_file.set_audio_lib_path(audio->audio_lib_path()->value());

    AUDIO::AudioTool at;
    auto wf = at.make_audio_filename(aud_file.id())+".png";
    auto wave_filename = QString::fromStdString(aud_file.audio_path()+wf);

    aud_file.set_wave_filename(wave_filename.toStdString());

    audio->set_audio_file(aud_file);

    aud_file.set_marker(audio->cue_marker());

    if (!fs::exists(aud_file.wave_file())){
        auto wave_gen = std::make_unique<AUDIO::AudioWaveFormGenerator>(QString::fromStdString(aud_file.audio_file()));
        wave_gen->generate();
    }


    auto wave_form = std::make_unique<AUDIO::AudioWaveForm>(aud_file,
                                 AUDIO::FormMode::Edit);


    if (wave_form->exec()) {

        audio->set_audio_file(aud_file);

        auto cm = wave_form->cue_marker();

        audio->set_cue_marker(cm);
        audio->set_duration(aud_file.duration());

        EntityDataModel edm;
        edm.updateEntity(*audio);
    }

}


void MainWindow::audio_editor()
{
    auto audio = get_selected_audio();
    if (audio == nullptr)
        return;

    QString editor = m_setup->editor_filepath()->to_qstring();
    if (!QFile::exists(editor)) {
        showMessage("Audio editor missing! Editing aborted.");
        return;
    }

    if (!audio_file_exists(audio->full_audio_filename()))
        return;

    QStringList args;
    args << audio->full_audio_filename();

    m_editor_process->start(editor, args);
}

void MainWindow::cut_audio()
{
    if (selected_row_id(ui->tvTracks) < 0)
        return;

    m_cut_audios.clear();

    QItemSelectionModel* selection = ui->tvTracks->selectionModel();
    QModelIndexList rows = selection->selectedRows(0);

    for (auto model_index : rows){
        int audio_id = model_index.data(Qt::UserRole).toInt();
        m_cut_audios.push_back(audio_id);
    }

}

void MainWindow::paste_audio()
{
    if (ui->tvFolders->selectionModel()->selectedRows().size() == 0){
        showMessage("Please select a folder to paste audio");
        return;
    }

    if (m_cut_audios.size() == 0){
        showMessage("No audio to paste!");
        return;
    }

    try{
        move_audio_to_current_folder();
        m_cut_audios.clear();
    } catch (DatabaseException& de) {
        showMessage(de.errorMessage());
    }

}

void MainWindow::delete_audio()
{

    QModelIndexList selected_rows = ui->tvTracks->selectionModel()->selectedRows(0);
    if (selected_rows.count() == 0)
        return;

    std::map<int, std::tuple<std::string, bool>> selected_audios;
    std::map<int, QModelIndex> selected_indexes;

    for (auto model_index : selected_rows){
        int audio_id = model_index.data(Qt::UserRole).toInt();
        selected_audios[audio_id] = std::make_tuple(model_index.data().toString().toStdString(), true);
        selected_indexes[audio_id] = model_index;
    }

    auto bacf = std::make_unique<BookedAudioCheckerForm>(selected_audios);
    if (bacf->exec() == 0){
        return;
    }

    std::string ids;
    for (auto [id, data] : selected_audios){
        auto [title, ok_del] = data;
        if (ok_del){
            if (!ids.empty())
                ids += ",";
            ids += std::to_string(id);
        }
    }

    auto select_model = ui->tvTracks->selectionModel();

    for (auto [id, data] : selected_audios){
        auto [title, ok_del] = data;
        if (!ok_del){
            select_model->select(selected_indexes[id], QItemSelectionModel::Deselect);
        }
    }

    QModelIndexList rows = ui->tvTracks->selectionModel()->selectedRows(0);

    int row_count = rows.count();
    try{
        for (int i=row_count; i > 0; i--){
            auto text = rows.at(i-1).data().toString();
            std::shared_ptr<BaseEntity> audio = m_audio_entity_data_model->findEntityByName(text.toStdString());
            audio->setDBAction(DBAction::dbaDELETE);

            delete_audio_from_db(ids);
            m_audio_entity_data_model->deleteFromModel();

            ui->tvTracks->model()->removeRow(rows.at(i-1).row(), rows.at(i-1).parent());
        }
    } catch (DatabaseException& de) {
        showMessage(de.errorMessage());
    }

}

void MainWindow::delete_audio_from_db(const std::string ids)
{
    // Remove audio file from database

    std::stringstream sql;

    sql << "Update rave_audio set deleted = true "
        << " Where id in ("+ids+")";

    EntityDataModel edm;
    edm.executeRawSQL(sql.str());
}

void MainWindow::move_audio_to_current_folder()
{
    std::stringstream sql;
    int folder_id = ui->tvFolders->selectionModel()->currentIndex().data(Qt::UserRole).toInt();

    std::string ids;
    for (int id : m_cut_audios){
        if (!ids.empty())
            ids += ", ";
        ids += std::to_string(id);
    }

    sql << "Update rave_audio set folder_id="+std::to_string(folder_id)
        << " Where id in ("+ids+")";

    EntityDataModel edm;
    edm.executeRawSQL(sql.str());

    auto audio = std::make_unique<AUDIO::Audio>();
    auto folder_filter = std::make_tuple(audio->folder()->qualified_column_name<AUDIO::Audio>(),"=", folder_id);
    //fetch_folder_audio(folder_filter);
    fetch_filtered_audio(folder_filter);
}

void MainWindow::show_letter_filter()
{
    m_letter_filter_widget = std::make_unique<LetterFilterWidget>(this);
    ui->hlayLetterFilter->addWidget(m_letter_filter_widget.get());
    connect(m_letter_filter_widget->get_tabwidget(), &QTabWidget::currentChanged, this, &MainWindow::filter_audio_by_letter);
}

void MainWindow::show_audio_meter()
{
    ui->hlayLetterFilter->addWidget(m_audio_meter.get());
}

void MainWindow::filter_audio_by_letter(int index)
{
    QString tab_text = m_letter_filter_widget->get_tabwidget()->tabText(index);

    auto search = std::make_tuple("title", tab_text.toStdString());
    m_audio_entity_data_model->starts_with_view(search);

    show_audio_data();
}

void MainWindow::open_trash_can()
{
    auto trash_can = std::make_unique<TrashCanForm>(this);
    trash_can->exec();
}

void MainWindow::open_settings()
{
    EntityDataModel edm(std::make_shared<RavenSetup>());
    edm.all();

    if (edm.count() > 0)
    {
        std::shared_ptr<BaseEntity> be = edm.firstEntity();
        RavenSetup* rs = dynamic_cast<RavenSetup*>(be.get());

        auto sform = std::make_unique<AUDIOEXP::SetupForm>(rs);
        if (sform->exec() > 0){
            edm.updateEntity(*rs);
            edm.all();
        }
    }

}

int MainWindow::create_audio_file(std::shared_ptr<AUDIO::Audio> audio)
{
    QString src_filepath = QString::fromStdString(audio->source_filepath()->value());
    std::string filepath = audio->file_path()->value();

    // Create Audio record in the database - get ID
    //auto edm = std::make_unique<EntityDataModel>();
    //int audio_id = edm->createEntityDB(*audio);

    int audio_id = m_audio_edm->createEntity(std::move(audio)); // TODO: What happens if this fails????

    log_info(QString("Create entity result - Audio ID: %1").arg(QString::number(audio_id)));

    if (audio_id == -1 )
        return audio_id;

    AUDIO::AudioTool at;
    auto ogg_filename = at.make_audio_filename(audio_id);
    filepath = filepath + ogg_filename+".ogg";
    auto dest_filepath = QString::fromStdString(filepath);

    log_info(QString("Converting audio `%1` to `%2`")
         .arg(src_filepath)
         .arg(dest_filepath));

    // Get extension of the source file to know the converter to call
    QFileInfo fi(src_filepath);
    QString ext = fi.suffix().toLower();

    // Call Mp3 converter
    bool success = false;

    if (ext == "mp3")
    {
       try {
        auto audio_converter = std::make_unique<AUDIO::Mp3ToOggConverter>();
        success = audio_converter->convert(src_filepath, dest_filepath);
      } catch (AudioImportException& aie) {
         log_error(QString("Error converting Mp3 to OGG:  %1").arg(QString::fromStdString(aie.errorMessage())));
      }
    }

    if (ext == "ogg") {
        auto audio_converter = std::make_unique<AUDIO::OggToOggConverter>();
        success = audio_converter->convert(src_filepath, dest_filepath);
    }

    if (!success) {
        log_info(QString("Failed to convert audio file: %1").arg(src_filepath));

        // Audio conversion failed - Delete from the database!
        log_info(QString("Deleting audio ID: %1").arg(QString::number(audio_id)));
        auto audio_edm = std::make_unique<EntityDataModel>(
            std::make_shared<AUDIO::Audio>() );
        audio_edm->deleteEntityByValue(std::make_tuple("id", audio_id));

        log_info(QString("Saving aborted!"));

        return -1;
    }

    log_info(QString("Conversion completed successfully..."));

    auto msg = QString("Audio file created: %1").arg(dest_filepath);
    log_info(msg);

    return audio_id;
}

