#ifndef STATIONFORM_H
#define STATIONFORM_H

#include <optional>
#include <vector>

#include <QDialog>

#include "../../../framework/baseentitydetaildlg.h"
#include "../security/structs.h"
#include "clustercontroller.h"

class QTableWidget;
class QLineEdit;
class QComboBox;
class QLabel;
class QPushButton;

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

private slots:
    void add_audio_store();
    void delete_audio_store();
    void update_store_buttons();

private:
    void setup_audio_store_widgets();
    void make_store_table();
    void populate_cbox();

    void load_station_db_details();
    void set_station_db_available(bool available, const QString& reason = {});
    void add_store_row(const ClusterManager::StationAudioStore& store);
    QString store_type_label(const std::string& code) const;
    std::vector<ClusterManager::StationAudioStore> new_stores() const;
    ActionResult save_station_db_details();

    Ui::StationForm *ui;
    ClusterManager::Station* m_station;

    // Station database the form was loaded from. Saved back to the same
    // database even if the user edits the "Database Name" field.
    std::optional<ConnInfo> m_station_db;
    ClusterManager::StationSetupPaths m_setup_paths;
    std::vector<long long> m_deleted_store_ids;

    QTableWidget* m_tw_audio_stores{nullptr};
    QLineEdit* m_edt_store_name{nullptr};
    QLineEdit* m_edt_store_path{nullptr};
    QComboBox* m_cb_store_type{nullptr};
    QPushButton* m_btn_add_store{nullptr};
    QPushButton* m_btn_delete_store{nullptr};
    QLabel* m_lbl_station_db{nullptr};
};

#endif // STATIONFORM_H
