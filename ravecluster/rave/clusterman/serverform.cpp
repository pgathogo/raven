#include <QDebug>

#include "serverform.h"
#include "ui_serverform.h"

#include "../../../rave/framework/ui_baseentitydetaildlg.h"
#include "../../../rave/framework/baseentitydetaildlg.h"
#include "../../../rave/framework/choicefield.h"
#include "../../../rave/framework/ravenexception.h"
#include "../../../rave/utils/tools.h"

#include "../security/authentication.h"
#include "../security/structs.h"
#include "dbconnections.h"
#include "secretbox.h"

#include "server.h"

ServerForm::ServerForm(ClusterManager::Server* server, QDialog* parent)
    :BaseEntityDetailDlg(parent)
    ,ui(new Ui::ServerForm)
    ,m_server{server}
{
    ui->setupUi(bui->baseContainer);
    populateFormWidgets();

    connect(ui->cbServerType, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ServerForm::server_type_changed);

    connect(ui->btnTestConn, &QPushButton::clicked, this, &ServerForm::test_connection);

    ui->edtServerName->setFocusPolicy(Qt::StrongFocus);
    ui->edtServerName->setFocus();

    ui->edtAdmin->setDisabled(true);
    ui->edtPassword->setDisabled(true);
    ui->btnTestConn->setDisabled(true);
    server_type_changed(ui->cbServerType->currentIndex());

    setTitle(server->server_name()->value());

}

ServerForm::~ServerForm()
{
    delete ui;
}

ActionResult ServerForm::saveRecord()
{
    populateEntityFields();

    // Encrypt the admin password (AES-256-GCM, see secretbox.h).
    const std::string typed = ui->edtPassword->text().toStdString();
    if (m_password_unreadable && typed.empty()) {
        // The stored password could not be decrypted on this PC and the user
        // did not type a new one: keep the stored value as it is.
    } else {
        try {
            m_server->db_admin_password()->setValue(ClusterManager::Secrets::encrypt(typed));
        } catch (ClusterManager::Secrets::SecretError& se) {
            return std::make_tuple(ActionResultType::arERROR,
                                   std::string("Password not saved: ") + se.what());
        }
    }

    ActionResult ar = m_server->validate();
    return ar;
}

std::string ServerForm::windowTitle()
{
    return "Server";
}

void ServerForm::populateEntityFields()
{
    m_server->server_name()->setValue(ui->edtServerName->text().toStdString());
    m_server->server_ip()->setValue(ui->edtIPAddress->text().toStdString());
    m_server->port_no()->setValue(ui->sbPort->value());

    setChoiceField(m_server->server_type(), ui->cbServerType);

    m_server->db_admin()->setValue(ui->edtAdmin->text().toStdString());

}

void ServerForm::populateFormWidgets()
{
    ui->edtServerName->setText(m_server->server_name()->to_qstring());
    ui->edtIPAddress->setText(m_server->server_ip()->to_qstring());
    ui->sbPort->setValue(m_server->port_no()->value());
    ui->edtAdmin->setText(m_server->db_admin()->to_qstring());

    m_password_unreadable = false;
    try {
        std::string password = ClusterManager::Secrets::decrypt(m_server->db_admin_password()->value());
        ui->edtPassword->setText(QString::fromStdString(password));
    } catch (ClusterManager::Secrets::SecretError& se) {
        // Leave the field empty; saving without typing a password keeps the
        // stored one (see saveRecord).
        m_password_unreadable = true;
        ui->edtPassword->clear();
        ui->edtPassword->setPlaceholderText("Stored password can't be read on this PC");
        ui->edtPassword->setToolTip(QString::fromStdString(se.what()));
    }

    populateChoiceCombo(ui->cbServerType, m_server->server_type());

}

void ServerForm::populateChoiceCombo(QComboBox* cbox, const ChoiceField<std::string>* cf)
{
    for (const auto& c : cf->choices())
        cbox->addItem(stoq(std::get<1>(c)), stoq(std::get<0>(c)));

    setChoiceFieldDefault(cbox, cf->value());
}

void ServerForm::setChoiceFieldDefault(QComboBox *cbox, const std::string val)
{
    cbox->setCurrentIndex( cbox->findData(QVariant(stoq(val))) );
}

void ServerForm::server_type_changed(int i)
{
    m_server->server_type()->setValue(
                ui->cbServerType->itemData(i).toString().toStdString());

    auto srv_type = [](QString type){
        return ( type == "DBS") ? false : true;
    };

    QString type = ui->cbServerType->currentData().toString();

    ui->edtAdmin->setDisabled(srv_type(type));
    ui->edtPassword->setDisabled(srv_type(type));
    ui->btnTestConn->setDisabled(srv_type(type));
}

void ServerForm::test_connection()
{
    ConnInfo ci;

    ci.db_name = "postgres";
    ci.host = ui->edtIPAddress->text().toStdString();
    ci.port = ui->sbPort->value();
    ci.username = ui->edtAdmin->text().toStdString();
    ci.password = ui->edtPassword->text().toStdString();

    try{
        ClusterManager::DbConnections::test_connection(ci);
        showMessage("Connection test successfull");
    }catch(PostgresException& pe){
        QString err_msg = QString::fromStdString(pe.errorMessage());
        QString msg = QString("Error connecting to database server! \n %1 ").arg(err_msg);
        showMessage(msg.toStdString(), QMessageBox::Critical);

    }

}
