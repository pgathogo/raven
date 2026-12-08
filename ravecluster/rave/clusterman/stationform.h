#ifndef STATIONFORM_H
#define STATIONFORM_H

#include <QDialog>

#include "../../../framework/baseentitydetaildlg.h"

class QTableWidget;
class QLineEdit;
class QComboBox;

namespace Ui {
class StationForm;
}

namespace ClusterManager {
  class Station;
}

class StationForm : public BaseEntityDetailDlg
{
    Q_OBJECT

public:
    explicit StationForm(ClusterManager::Station* station, QDialog* parent = nullptr);
    ~StationForm();

    ActionResult saveRecord() override;
    std::string windowTitle() override;

    void populateEntityFields() override;
    void populateFormWidgets() override;

private:
    void save_station_setup();
    void setup_audio_store_widgets();
    void make_store_table();
    void populate_cbox();

    Ui::StationForm *ui;
    ClusterManager::Station* m_station;

    QTableWidget* m_tw_audio_stores;

    QLineEdit* m_edt_store_name;
    QLineEdit* m_edt_store_path;
    QComboBox* m_cb_store_type;

};

#endif // STATIONFORM_H
