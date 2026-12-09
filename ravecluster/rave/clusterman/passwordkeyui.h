#ifndef CLUSTERMAN_PASSWORDKEYUI_H
#define CLUSTERMAN_PASSWORDKEYUI_H

/*
 * Dialogs around the Cluster Manager password key (see secretbox.h):
 * export, import, and the start-up check that migrates old passwords.
 */

#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QString>
#include <QWidget>

#include "clustercontroller.h"
#include "secretbox.h"
#include "../framework/ravenexception.h"

namespace ClusterManager::PasswordKeyUi
{
    inline std::wstring to_path(const QString& file)
    {
        return QDir::toNativeSeparators(file).toStdWString();
    }

    inline void export_key(QWidget* parent)
    {
        try {
            if (!Secrets::KeyStore::instance().has_key()) {
                QMessageBox::information(parent, "Export Password Key",
                    "This PC has no password key yet. One is created the first time a "
                    "server password is saved.");
                return;
            }

            QString file = QFileDialog::getSaveFileName(parent, "Export Password Key",
                                                        "cluster-password-key.cmkey",
                                                        "Cluster Manager key (*.cmkey)");
            if (file.isEmpty())
                return;

            bool ok = false;
            QString pass1 = QInputDialog::getText(parent, "Export Password Key",
                "Passphrase to protect the key file (at least 12 characters):",
                QLineEdit::Password, {}, &ok);
            if (!ok)
                return;
            QString pass2 = QInputDialog::getText(parent, "Export Password Key",
                "Type the passphrase again:", QLineEdit::Password, {}, &ok);
            if (!ok)
                return;
            if (pass1 != pass2) {
                QMessageBox::warning(parent, "Export Password Key", "The passphrases do not match.");
                return;
            }

            std::string passphrase = pass1.toStdString();
            Secrets::KeyStore::instance().export_key(to_path(file), passphrase);
            Secrets::detail::wipe(passphrase);

            QMessageBox::information(parent, "Export Password Key",
                QString("Key %1 exported to\n%2\n\nImport it on every other PC that runs "
                        "Cluster Manager, then delete the file. Send the passphrase separately.")
                    .arg(QString::fromStdString(Secrets::KeyStore::instance().key_id()), file));

        } catch (Secrets::SecretError& se) {
            QMessageBox::critical(parent, "Export Password Key", se.what());
        } catch (std::exception& e) {
            QMessageBox::critical(parent, "Export Password Key", e.what());
        }
    }

    // Returns true when a key was imported.
    inline bool import_key(QWidget* parent)
    {
        QString file = QFileDialog::getOpenFileName(parent, "Import Password Key", {},
                                                    "Cluster Manager key (*.cmkey)");
        if (file.isEmpty())
            return false;

        bool ok = false;
        QString pass = QInputDialog::getText(parent, "Import Password Key",
                                             "Passphrase for the key file:",
                                             QLineEdit::Password, {}, &ok);
        if (!ok)
            return false;

        std::string passphrase = pass.toStdString();
        try {
            bool replace = false;
            for (;;) {
                try {
                    Secrets::KeyStore::instance().import_key(to_path(file), passphrase, replace);
                    break;
                } catch (Secrets::SecretError& se) {
                    if (replace || std::string(se.what()).find("already has a different") == std::string::npos)
                        throw;
                    auto answer = QMessageBox::warning(parent, "Import Password Key",
                        "This PC already has a different password key. Passwords saved with the "
                        "current key will no longer be readable here.\n\nReplace it?",
                        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                    if (answer != QMessageBox::Yes) {
                        Secrets::detail::wipe(passphrase);
                        return false;
                    }
                    replace = true;
                }
            }
        } catch (Secrets::SecretError& se) {
            Secrets::detail::wipe(passphrase);
            QMessageBox::critical(parent, "Import Password Key", se.what());
            return false;
        } catch (std::exception& e) {
            Secrets::detail::wipe(passphrase);
            QMessageBox::critical(parent, "Import Password Key", e.what());
            return false;
        }
        Secrets::detail::wipe(passphrase);

        QMessageBox::information(parent, "Import Password Key",
            QString("Key %1 imported.").arg(QString::fromStdString(Secrets::KeyStore::instance().key_id())));
        return true;
    }

    // Run once after login. Makes sure this PC can read the stored server
    // passwords and moves any old character-shift passwords to AES-256-GCM.
    inline void check_and_migrate(QWidget* parent, ClusterController& cc)
    {
        try {
            for (int attempt = 0; attempt < 2; ++attempt) {
                ServerPasswordStatus status = cc.server_password_status();

                std::string local_id;
                try {
                    local_id = Secrets::KeyStore::instance().key_id();
                } catch (Secrets::MissingKeyError&) {
                    local_id.clear();   // key file of another Windows user
                }

                const bool key_missing = !status.key_ids.empty() &&
                                         (local_id.empty() || status.key_ids.count(local_id) == 0);
                if (key_missing) {
                    QMessageBox box(QMessageBox::Warning, "Server Passwords",
                        "The server passwords in the cluster database are encrypted with a key "
                        "that is not on this PC, so station databases can't be reached.\n\n"
                        "Export the key on a PC where Cluster Manager works "
                        "(right-click the tree root > Export Password Key), then import it here.",
                        QMessageBox::NoButton, parent);
                    auto* import_btn = box.addButton("Import Key...", QMessageBox::AcceptRole);
                    box.addButton("Later", QMessageBox::RejectRole);
                    box.exec();
                    if (box.clickedButton() == import_btn && import_key(parent))
                        continue;   // check again with the new key
                    return;
                }

                if (status.key_ids.size() > 1) {
                    QMessageBox::warning(parent, "Server Passwords",
                        "Server passwords in the cluster database use more than one key. Servers "
                        "saved with another key can't be reached from this PC until their "
                        "passwords are typed in again.");
                }

                if (status.legacy_count > 0) {
                    const bool new_key = local_id.empty();
                    int migrated = cc.migrate_server_passwords();
                    QString msg = QString("%1 server password(s) were re-encrypted with AES-256.").arg(migrated);
                    if (new_key)
                        msg += "\n\nA new password key was created on this PC. If Cluster Manager runs on "
                               "other PCs, export the key (right-click the tree root > Export Password Key) "
                               "and import it there.";
                    QMessageBox::information(parent, "Server Passwords", msg);
                }
                return;
            }
        } catch (Secrets::SecretError& se) {
            QMessageBox::warning(parent, "Server Passwords",
                QString("Server passwords were not migrated: %1").arg(se.what()));
        } catch (DatabaseException& de) {
            QMessageBox::warning(parent, "Server Passwords",
                QString("Server passwords were not migrated: %1")
                    .arg(QString::fromStdString(de.errorMessage())));
        } catch (std::exception& e) {
            QMessageBox::warning(parent, "Server Passwords",
                QString("Server passwords were not migrated: %1").arg(e.what()));
        }
    }
}

#endif // CLUSTERMAN_PASSWORDKEYUI_H
