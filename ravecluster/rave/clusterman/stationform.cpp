#include "stationform.h"
#include "ui_stationform.h"

#include "../../../rave/framework/ui_baseentitydetaildlg.h"
#include "../../../rave/framework/baseentitydetaildlg.h"
#include "../framework/ravensetup.h"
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
    populateFormWidgets();

    ui->edtStation->setFocusPolicy(Qt::StrongFocus);
    ui->edtStation->setFocus();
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


