#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QLabel>
#include <QComboBox>

#include <QPushButton>
#include <QTableWidget>

#include "stationform.h"
#include "ui_stationform.h"

#include "../../../rave/framework/ui_baseentitydetaildlg.h"
#include "../../../rave/framework/baseentitydetaildlg.h"
#include "../framework/ravensetup.h"
#include "../framework/audio_store.h"
#include "../security/authentication.h"

#include "station.h"
#include "clustercontroller.h"

StationForm::StationForm(ClusterManager::Station* station, QDialog* parent)
    :BaseEntityDetailDlg(parent)
    ,ui(new Ui::StationForm)
    ,m_station{station}
{
    ui->setupUi(bui->baseContainer);
    setTitle(windowTitle());

    setup_audio_store_widgets();

    populateFormWidgets();

    ui->edtStation->setFocusPolicy(Qt::StrongFocus);
    ui->edtStation->setFocus();

    setMinimumSize(600, 350);
}

StationForm::~StationForm()
{
    delete ui;
}

ActionResult StationForm::saveRecord()
{

    populateEntityFields();

    // Save AudioPath and Comm Audio Path to the remote server

    save_station_setup(); // TODO:: Handle the return value


    ActionResult ar = m_station->validate();
    return ar;
}

std::string StationForm::windowTitle()
{
    return "Station";
}

void StationForm::populateEntityFields()
{
    m_station->station_name()->setValue(ui->edtStation->text().toStdString());
    m_station->db_name()->setValue(ui->edtDBName->text().toStdString());
    m_station->station_code()->setValue(ui->edtStationCode->text().toStdString());

    m_station->set_audio_folder(ui->edtAudioPath->text().toStdString());
    m_station->set_comm_audio_folder(ui->edtCommAudioPath->text().toStdString());
}

void StationForm::populateFormWidgets()
{
    ui->edtStation->setText(stoq(m_station->station_name()->value()));
    ui->edtDBName->setText(stoq(m_station->db_name()->value()));
    ui->edtStationCode->setText(stoq(m_station->station_code()->value()));

    ClusterManager::ClusterController cc;
    auto setup = cc.fetch_setup_for_station(m_station);

    auto audio_stores = cc.fetch_audio_stores(m_station);

    qDebug() << " -----------------------------  ";
    qDebug() << "Size: " << audio_stores.size() ;
    qDebug() << " ----------------------------- ";


    Authentication auth;
    auth.connect_to_cluster_server();

    if (setup == nullptr)
        return;

    ui->edtAudioPath->setText(setup->audio_folder()->to_qstring());
    ui->edtCommAudioPath->setText(setup->comm_audio_folder()->to_qstring());

}

void StationForm::save_station_setup()
{
    ClusterManager::ClusterController cc;
    cc.save_station_setup(m_station);
}

void StationForm::setup_audio_store_widgets()
{
    QLabel* lbl_store_name = new QLabel("Store Name");
    m_edt_store_name = new QLineEdit();

    QLabel* lbl_store_path = new QLabel("Store Path");
    m_edt_store_path = new QLineEdit();

    QLabel* lbl_store_type = new QLabel("Store Type");
    m_cb_store_type = new QComboBox();

    auto* gridForm = new QGridLayout;
    gridForm->addWidget(lbl_store_name, 0, 0);
    gridForm->addWidget(lbl_store_path, 0, 1);
    gridForm->addWidget(lbl_store_type, 0, 2);

    gridForm->addWidget(m_edt_store_name, 1, 0);
    gridForm->addWidget(m_edt_store_path, 1, 1);
    gridForm->addWidget(m_cb_store_type, 1, 2);

    populate_cbox();

    auto* btnAddStore = new QPushButton("Add");
    gridForm->addWidget(btnAddStore, 1, 3);

    make_store_table();

    auto vl_main = new QVBoxLayout;

    vl_main->addLayout(gridForm);
    vl_main->addWidget(m_tw_audio_stores);

    ui->tabAS->setLayout(vl_main);
}


void StationForm::make_store_table()
{
   m_tw_audio_stores = new QTableWidget();
   m_tw_audio_stores->setColumnCount(3);
   QStringList header;
   header << "Store Name" << "Store Path" << "Store Type";
   m_tw_audio_stores->setHorizontalHeaderLabels(header);

   m_tw_audio_stores->setColumnWidth(0, 150);
   m_tw_audio_stores->setColumnWidth(1, 250);
   m_tw_audio_stores->setColumnWidth(2, 200);
   //m_tw_audio_stores->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
   //m_tw_audio_stores->setSelectionBehavior(QAbstractItemView::SelectRows);

}
void StationForm::populate_cbox()
{
    m_cb_store_type->addItem("SONG", "Song");
    m_cb_store_type->addItem("COMM", "Commercial");
    m_cb_store_type->addItem("JING", "Jingle");
    m_cb_store_type->addItem("DROP", "Drop");
    m_cb_store_type->addItem("NBITE", "News Bite");
}