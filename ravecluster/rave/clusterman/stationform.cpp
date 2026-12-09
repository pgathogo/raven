#include <algorithm>

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QLabel>
#include <QComboBox>
#include <QHeaderView>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>

#include "stationform.h"
#include "ui_stationform.h"

#include "../../../rave/framework/ui_baseentitydetaildlg.h"
#include "../../../rave/framework/baseentitydetaildlg.h"
#include "../framework/ravenexception.h"

#include "station.h"
#include "clustercontroller.h"

namespace {
    enum StoreColumn { ColName = 0, ColPath = 1, ColType = 2 };
    constexpr int IdRole = Qt::UserRole;        // on the name cell: rave_audiostore.id (0 = new)
    constexpr int TypeRole = Qt::UserRole;      // on the type cell: store_type code
}

StationForm::StationForm(ClusterManager::Station* station, QDialog* parent)
    :BaseEntityDetailDlg(parent)
    ,ui(new Ui::StationForm)
    ,m_station{station}
{
    ui->setupUi(bui->baseContainer);
    setTitle(windowTitle());

    setup_audio_store_widgets();

    // rave_setup.audio_path / comm_audio_path are varchar(255)
    ui->edtAudioPath->setMaxLength(255);
    ui->edtCommAudioPath->setMaxLength(255);
    m_edt_store_name->setMaxLength(255);
    m_edt_store_path->setMaxLength(300);

    populateFormWidgets();

    ui->edtStation->setFocusPolicy(Qt::StrongFocus);
    ui->edtStation->setFocus();

    setMinimumSize(650, 400);
}

StationForm::~StationForm()
{
    delete ui;
}

ActionResult StationForm::saveRecord()
{
    populateEntityFields();

    ActionResult ar = m_station->validate();
    if (std::get<0>(ar) != ActionResultType::arSUCCESS)
        return ar;

    // Audio paths and audio stores live in the station database. They are
    // written first, in one transaction; the caller then saves the station
    // record itself to the cluster database.
    return save_station_db_details();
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

    load_station_db_details();
}

/* ---------------- Station database (rave_setup, rave_audiostore) ---------------- */

void StationForm::load_station_db_details()
{
    m_station_db.reset();
    m_deleted_store_ids.clear();
    m_tw_audio_stores->setRowCount(0);

    if (m_station->id() <= 0) {
        set_station_db_available(false,
            "Save the station first, then open it again to set audio paths and audio stores.");
        return;
    }

    ClusterManager::ClusterController cc;
    try {
        ConnInfo ci = cc.station_conn_info(*m_station);
        m_setup_paths = cc.fetch_station_setup(ci);
        auto stores = cc.fetch_station_audio_stores(ci);

        m_station_db = ci;

        ui->edtAudioPath->setText(stoq(m_setup_paths.audio_path));
        ui->edtCommAudioPath->setText(stoq(m_setup_paths.comm_audio_path));

        for (auto const& store : stores)
            add_store_row(store);

        set_station_db_available(true);

    } catch (DatabaseException& de) {
        set_station_db_available(false,
            QString("Station database is not available: %1").arg(stoq(de.errorMessage())));
    }
}

void StationForm::set_station_db_available(bool available, const QString& reason)
{
    ui->edtAudioPath->setEnabled(available);
    ui->edtCommAudioPath->setEnabled(available);

    m_edt_store_name->setEnabled(available);
    m_edt_store_path->setEnabled(available);
    m_cb_store_type->setEnabled(available);
    m_btn_add_store->setEnabled(available);
    m_tw_audio_stores->setEnabled(available);

    m_lbl_station_db->setText(reason);
    m_lbl_station_db->setVisible(!available);

    if (available)
        ui->edtAudioPath->setToolTip({});
    else
        ui->edtAudioPath->setToolTip(reason);

    update_store_buttons();
}

ActionResult StationForm::save_station_db_details()
{
    if (!m_station_db.has_value())
        return std::make_tuple(ActionResultType::arSUCCESS, std::string{});

    ClusterManager::StationSetupPaths paths = m_setup_paths;
    paths.audio_path = ui->edtAudioPath->text().trimmed().toStdString();
    paths.comm_audio_path = ui->edtCommAudioPath->text().trimmed().toStdString();

    auto added = new_stores();

    ClusterManager::ClusterController cc;
    try {
        cc.save_station_details(*m_station_db, paths, added, m_deleted_store_ids);
    } catch (DatabaseException& de) {
        return std::make_tuple(ActionResultType::arERROR,
                               "Station database was not updated: " + de.errorMessage());
    }

    m_setup_paths = paths;
    m_deleted_store_ids.clear();
    return std::make_tuple(ActionResultType::arSUCCESS, std::string{});
}

/* ---------------- Audio store tab ---------------- */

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
    gridForm->setColumnStretch(1, 1);

    populate_cbox();

    m_btn_add_store = new QPushButton("Add");
    gridForm->addWidget(m_btn_add_store, 1, 3);

    make_store_table();

    m_btn_delete_store = new QPushButton("Delete");
    auto* hl_buttons = new QHBoxLayout;
    hl_buttons->addStretch();
    hl_buttons->addWidget(m_btn_delete_store);

    m_lbl_station_db = new QLabel();
    m_lbl_station_db->setWordWrap(true);
    m_lbl_station_db->setStyleSheet("color: #a33;");
    m_lbl_station_db->setVisible(false);

    auto vl_main = new QVBoxLayout;
    vl_main->addWidget(m_lbl_station_db);
    vl_main->addLayout(gridForm);
    vl_main->addWidget(m_tw_audio_stores);
    vl_main->addLayout(hl_buttons);

    ui->tabAS->setLayout(vl_main);

    connect(m_btn_add_store, &QPushButton::clicked, this, &StationForm::add_audio_store);
    connect(m_edt_store_path, &QLineEdit::returnPressed, this, &StationForm::add_audio_store);
    connect(m_btn_delete_store, &QPushButton::clicked, this, &StationForm::delete_audio_store);
    connect(m_tw_audio_stores, &QTableWidget::itemSelectionChanged, this, &StationForm::update_store_buttons);
}

void StationForm::make_store_table()
{
    m_tw_audio_stores = new QTableWidget();
    m_tw_audio_stores->setColumnCount(3);
    QStringList header;
    header << "Store Name" << "Store Path" << "Store Type";
    m_tw_audio_stores->setHorizontalHeaderLabels(header);

    m_tw_audio_stores->setColumnWidth(ColName, 150);
    m_tw_audio_stores->setColumnWidth(ColPath, 250);
    m_tw_audio_stores->horizontalHeader()->setSectionResizeMode(ColPath, QHeaderView::Stretch);
    m_tw_audio_stores->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tw_audio_stores->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tw_audio_stores->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tw_audio_stores->verticalHeader()->setVisible(false);
}

void StationForm::populate_cbox()
{
    // Text shown to the user, data = code stored in rave_audiostore.store_type
    m_cb_store_type->addItem("Song", "SONG");
    m_cb_store_type->addItem("Commercial", "COMM");
    m_cb_store_type->addItem("Jingle", "JING");
    m_cb_store_type->addItem("Drop", "DROP");
    m_cb_store_type->addItem("News Bite", "NBITE");
}

QString StationForm::store_type_label(const std::string& code) const
{
    int index = m_cb_store_type->findData(stoq(code));
    return (index >= 0) ? m_cb_store_type->itemText(index) : stoq(code);
}

void StationForm::add_store_row(const ClusterManager::StationAudioStore& store)
{
    int row = m_tw_audio_stores->rowCount();
    m_tw_audio_stores->insertRow(row);

    auto* name_item = new QTableWidgetItem(stoq(store.store_name));
    name_item->setData(IdRole, QVariant::fromValue<qlonglong>(store.id));

    auto* path_item = new QTableWidgetItem(stoq(store.store_path));
    path_item->setToolTip(stoq(store.store_path));

    auto* type_item = new QTableWidgetItem(store_type_label(store.store_type));
    type_item->setData(TypeRole, stoq(store.store_type));

    if (store.id == 0) {
        // Not saved yet: show it in italics until the form is saved.
        QFont font = name_item->font();
        font.setItalic(true);
        name_item->setFont(font);
        path_item->setFont(font);
        type_item->setFont(font);
    }

    m_tw_audio_stores->setItem(row, ColName, name_item);
    m_tw_audio_stores->setItem(row, ColPath, path_item);
    m_tw_audio_stores->setItem(row, ColType, type_item);
}

void StationForm::add_audio_store()
{
    if (!m_station_db.has_value())
        return;

    const QString name = m_edt_store_name->text().trimmed();
    const QString path = m_edt_store_path->text().trimmed();
    const QString type = m_cb_store_type->currentData().toString();

    if (name.isEmpty()) {
        QMessageBox::warning(this, "Audio Store", "Enter a store name.");
        m_edt_store_name->setFocus();
        return;
    }
    if (path.isEmpty()) {
        QMessageBox::warning(this, "Audio Store", "Enter a store path.");
        m_edt_store_path->setFocus();
        return;
    }
    if (name.size() > 255 || path.size() > 300) {
        QMessageBox::warning(this, "Audio Store",
                             "The store name is limited to 255 characters and the path to 300.");
        return;
    }

    for (int row = 0; row < m_tw_audio_stores->rowCount(); ++row) {
        const QString row_path = m_tw_audio_stores->item(row, ColPath)->text();
        const QString row_type = m_tw_audio_stores->item(row, ColType)->data(TypeRole).toString();
        if (row_path.compare(path, Qt::CaseInsensitive) == 0 && row_type == type) {
            QMessageBox::warning(this, "Audio Store",
                                 "This path is already listed for this store type.");
            return;
        }
    }

    ClusterManager::StationAudioStore store;
    store.store_name = name.toStdString();
    store.store_path = path.toStdString();
    store.store_type = type.toStdString();
    add_store_row(store);

    m_edt_store_name->clear();
    m_edt_store_path->clear();
    m_edt_store_name->setFocus();
}

void StationForm::delete_audio_store()
{
    auto selected = m_tw_audio_stores->selectionModel()->selectedRows();
    if (selected.isEmpty())
        return;

    QString question = (selected.size() == 1)
        ? QString("Delete audio store \"%1\"?")
              .arg(m_tw_audio_stores->item(selected.first().row(), ColName)->text())
        : QString("Delete %1 audio stores?").arg(selected.size());
    question += "\n\nThe change is written to the station database when you save the station.";

    if (QMessageBox::question(this, "Delete Audio Store", question) != QMessageBox::Yes)
        return;

    // Remove from the bottom up so row numbers stay valid.
    std::vector<int> rows;
    for (auto const& index : selected)
        rows.push_back(index.row());
    std::sort(rows.rbegin(), rows.rend());

    for (int row : rows) {
        long long id = m_tw_audio_stores->item(row, ColName)->data(IdRole).toLongLong();
        if (id > 0)
            m_deleted_store_ids.push_back(id);
        m_tw_audio_stores->removeRow(row);
    }

    update_store_buttons();
}

void StationForm::update_store_buttons()
{
    if (m_btn_delete_store == nullptr)
        return;

    bool has_selection = m_tw_audio_stores->selectionModel() != nullptr &&
                         !m_tw_audio_stores->selectionModel()->selectedRows().isEmpty();
    m_btn_delete_store->setEnabled(m_station_db.has_value() && has_selection);
}

std::vector<ClusterManager::StationAudioStore> StationForm::new_stores() const
{
    std::vector<ClusterManager::StationAudioStore> stores;
    for (int row = 0; row < m_tw_audio_stores->rowCount(); ++row) {
        if (m_tw_audio_stores->item(row, ColName)->data(IdRole).toLongLong() != 0)
            continue;

        ClusterManager::StationAudioStore store;
        store.store_name = m_tw_audio_stores->item(row, ColName)->text().toStdString();
        store.store_path = m_tw_audio_stores->item(row, ColPath)->text().toStdString();
        store.store_type = m_tw_audio_stores->item(row, ColType)->data(TypeRole).toString().toStdString();
        stores.push_back(std::move(store));
    }
    return stores;
}
