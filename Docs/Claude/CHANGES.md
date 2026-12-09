# Cluster Manager connection and StationForm changes

Branch `clusterman-claude-refactor`, folder `ravecluster/rave/clusterman`. Diffs are against the files as they were before my edits, with line endings normalised. Each hunk has a short note above it.

| File | What changed |
| --- | --- |
| `dbconnections.h` | **New.** The clusterman-only connection layer (full file at the end) |
| `clustercontroller.h` | New station DB structs and API; old station-setup functions removed |
| `clustercontroller.cpp` | Station/admin DB work moved to `DbConnections`; bug fixes |
| `stationform.h/.cpp` | Audio store load/add/delete, one-transaction save |
| `clustermanagerdlg.cpp` | Reconnect workaround removed from `edit_station` |
| `serverform.cpp`, `useraccessform.cpp` | Non-leaking connection test |
| `CMakeLists.txt` | New header listed |

## clustercontroller.h

Swaps the unused `Setup` struct for `StationSetupPaths` and `StationAudioStore`. Declares the new station DB API (`station_conn_info`, `fetch_station_setup`, `fetch_station_audio_stores`, `save_station_details`) in place of `fetch_setup_for_station`, `fetch_audio_stores`, `save_station_setup` and `get_server_from_station`.

```diff
@@ -12,14 +12,21 @@
 class User;
 }
 
-class RavenSetup;
-class AudioStore;
-
 namespace ClusterManager {
 
-struct Setup {
-    QString audio_lib_path;
-    QString comm_audio_lib_path;
+// Audio paths held in the station database's rave_setup table.
+struct StationSetupPaths {
+    long long setup_id{-1};
+    std::string audio_path;
+    std::string comm_audio_path;
+};
+
+// One row of the station database's rave_audiostore table.
+struct StationAudioStore {
+    long long id{0};          // 0 = not saved yet
+    std::string store_name;
+    std::string store_path;
+    std::string store_type;   // SONG, COMM, JING, DROP, NBITE
 };
 
 class Server;
```

```diff
@@ -60,17 +67,31 @@
         void alter_password_cluster_server(std::string, std::string);
         std::vector<int> stations_attached_to_user(std::string);
 
-        std::shared_ptr<RavenSetup> fetch_setup_for_station(ClusterManager::Station*);
-        std::vector<std::shared_ptr<AudioStore>> fetch_audio_stores(ClusterManager::Station*);
+        // ---- Station database (setup + audio stores) ----
+        // Resolves the connection details of a station's database: the
+        // first reachable DB server ('DBS') in the station's cluster, using
+        // that server's admin account. Throws PostgresException when no DB
+        // server is configured or none can be reached.
+        ConnInfo station_conn_info(const ClusterManager::Station&);
+
+        // Throw PostgresException if the station database cannot be used.
+        StationSetupPaths fetch_station_setup(const ConnInfo&);
+        std::vector<StationAudioStore> fetch_station_audio_stores(const ConnInfo&);
+
+        // Saves audio paths, inserts new stores and deletes removed stores
+        // in one transaction on the station database. New stores get their
+        // id filled in. Throws PostgresException on failure (nothing saved).
+        void save_station_details(const ConnInfo&,
+                                  const StationSetupPaths&,
+                                  std::vector<StationAudioStore>& new_stores,
+                                  const std::vector<long long>& deleted_store_ids);
 
-        bool save_station_setup(ClusterManager::Station*);
         bool cluster_server_authentication();
     private:
         void fetch_table_sequences(EntityDataModel&, std::vector<std::string>&);
         void alter_user_password(const ClusterManager::Server*, const std::string,
                                  const std::string);
-        std::shared_ptr<ClusterManager::Server> get_server_from_station(ClusterManager::Station*);
-        ConnInfo get_server_conn_info(std::shared_ptr<ClusterManager::Server>);
+        ConnInfo get_server_conn_info(const ClusterManager::Server&);
 
     };
 
```

## clustercontroller.cpp

**1.** Includes: adds `QDebug` and the new `dbconnections.h`; drops the unused `ravensetup.h` / `audio_store.h`.

```diff
@@ -1,15 +1,16 @@
 #include <tuple>
 #include <format>
 
+#include <QDebug>
+
 #include "clustercontroller.h"
 #include "station.h"
 #include "server.h"
 #include "useraccess.h"
+#include "dbconnections.h"
 
 #include "../framework/choicefield.h"
 #include "../framework/ravenexception.h"
-#include "../framework/ravensetup.h"
-#include "../framework/audio_store.h"
 
 #include "../security/authentication.h"
 #include "../security/user.h"
```

**2.** `alter_password()`: an empty column used to `break` out of the field loop and skip the rest of the server record. Now `continue`.

```diff
@@ -157,7 +158,7 @@
                 std::string value = (*itb).second;
 
                 if (value.empty())
-                    break;
+                    continue;
 
                 if (field == "server_ip"){
                     server->set_server_ip(value);
```

**3.** `alter_user_password()` runs `ALTER USER` on its own registry connection instead of `EntityDataModel(auth)`, which used to swap the shared connection. The old `get_server_from_station`, `fetch_setup_for_station` and `fetch_audio_stores` are replaced by `station_conn_info()` (first reachable DBS server in the station's cluster), `fetch_station_setup()` and `fetch_station_audio_stores()`, all with plain parameterised SQL.

```diff
@@ -222,94 +223,107 @@
         ci.db_name = "postgres";
 
         try{
-            // TODO: Wrap connection test with authentication procedure
-            Authentication::test_connection(ci);
-            Authentication auth(ci);
-            EntityDataModel edm(auth);
-            edm.executeRawSQL(sql);
+            // Own connection to the server's admin database. The framework's
+            // cluster connection is left untouched.
+            auto& db = DbConnections::instance().get(ci);
+            db.exec(sql);
         }catch(DatabaseException& de){
-            std::cout << de.errorMessage() << '\n';
+            qDebug() << "alter_user_password:" << stoq(de.errorMessage());
         }
 
     }
 
-    std::shared_ptr<ClusterManager::Server> ClusterController::get_server_from_station(ClusterManager::Station* station)
+    ConnInfo ClusterController::station_conn_info(const ClusterManager::Station& station)
     {
-        // Get connection info for station_id
-        Authentication cluster_auth;
-        EntityDataModel edm(std::make_shared<ClusterManager::Server>(), cluster_auth);
-
-        auto cluster_filter = std::make_tuple("cluster_id", "=", station->cluster()->value());
-        auto svrtype_filter = std::make_tuple("server_type", "=", "'DBS'");
-        std::string filter = edm.prepareFilter(cluster_filter, svrtype_filter);
+        const std::string db_name = station.db_name()->value();
+        if (db_name.empty())
+            throw PostgresException("CONNECT", "The station has no database name.");
 
-        edm.search(filter);
-        if (edm.modelEntities().size() == 0)
-            return nullptr;
+        DbConnections::ensure_cluster_connection();
 
-        auto const& [name, entity] =  edm.modelEntities()[0];
-        auto server = dynamic_pointer_cast<ClusterManager::Server>(entity);
+        auto db_servers = servers(station.cluster()->value(), "DBS");
+        if (db_servers.empty())
+            throw PostgresException("CONNECT", "No database server is set up for this station's cluster.");
 
-        return server;
+        std::string last_error;
+        for (auto const& server : db_servers)
+        {
+            ConnInfo ci = get_server_conn_info(*server);
+            ci.db_name = db_name;
+            try {
+                DbConnections::instance().get(ci);   // opens, or reuses, the connection
+                return ci;
+            } catch (DatabaseException& de) {
+                last_error = de.errorMessage();
+            }
+        }
 
+        throw PostgresException("CONNECT",
+                                std::format("Cannot reach the station database `{}`. {}", db_name, last_error));
     }
 
-    std::shared_ptr<RavenSetup> ClusterController::fetch_setup_for_station(ClusterManager::Station* station)
+    StationSetupPaths ClusterController::fetch_station_setup(const ConnInfo& ci)
     {
-        auto server = get_server_from_station(station);
-        ConnInfo ci = get_server_conn_info(server);
-        ci.db_name = station->db_name()->value(); // TODO:: How to include 'db_name' when making conninfo above
+        auto& db = DbConnections::instance().get(ci);
+        auto rows = db.query("SELECT id, audio_path, comm_audio_path FROM rave_setup ORDER BY id LIMIT 1");
 
-        std::shared_ptr<RavenSetup> setup = std::make_shared<RavenSetup>();
+        StationSetupPaths paths;
+        if (rows.empty())
+            return paths;
 
-        try {
-            Authentication auth(ci);
-            EntityDataModel setup_edm(std::make_shared<RavenSetup>(), auth);
-            setup_edm.all();
-
-             if (setup_edm.modelEntities().size() == 0)
-                return nullptr;
-
-            auto const& [setup_name, setup_entity] = setup_edm.modelEntities()[0];
+        paths.setup_id = std::stoll(rows[0]["id"]);
+        paths.audio_path = rows[0]["audio_path"];
+        paths.comm_audio_path = rows[0]["comm_audio_path"];
+        return paths;
+    }
 
-            auto client_setup = dynamic_pointer_cast<RavenSetup>(setup_entity);
+    std::vector<StationAudioStore> ClusterController::fetch_station_audio_stores(const ConnInfo& ci)
+    {
+        auto& db = DbConnections::instance().get(ci);
+        auto rows = db.query("SELECT id, store_name, store_path, store_type "
+                             "FROM rave_audiostore ORDER BY store_type, store_name");
 
-            setup->set_audio_folder(client_setup->audio_folder()->value());
-            setup->set_comm_audio_folder(client_setup->comm_audio_folder()->value());
-        } catch (DatabaseException& de) {
-            std::cout << de.errorMessage() << '\n';
+        std::vector<StationAudioStore> stores;
+        stores.reserve(rows.size());
+        for (auto& row : rows)
+        {
+            StationAudioStore store;
+            store.id = std::stoll(row["id"]);
+            store.store_name = row["store_name"];
+            store.store_path = row["store_path"];
+            store.store_type = row["store_type"];
+            stores.push_back(std::move(store));
         }
-
-        return setup;
-
+        return stores;
     }
 
-    std::vector<std::shared_ptr<AudioStore>> ClusterController::fetch_audio_stores(ClusterManager::Station* station)
+    void ClusterController::save_station_details(const ConnInfo& ci,
+                                                 const StationSetupPaths& paths,
+                                                 std::vector<StationAudioStore>& new_stores,
+                                                 const std::vector<long long>& deleted_store_ids)
     {
-        auto server = get_server_from_station(station);
-        ConnInfo ci = get_server_conn_info(server);
-        ci.db_name = station->db_name()->value(); // TODO:: How to include 'db_name' when making conninfo above
-
-        std::vector<std::shared_ptr<AudioStore>> audio_stores;
+        auto& db = DbConnections::instance().get(ci);
 
-        Authentication auth(ci);
-        EntityDataModel audio_store_edm(std::make_shared<AudioStore>(), auth);
+        PgTransaction tx(db);   // rolls back on any exception below
 
-        try {
-            audio_store_edm.all();
-        } catch (DatabaseException& de) {
-            std::cout << de.errorMessage() << '\n';
+        if (paths.setup_id > 0) {
+            db.exec("UPDATE rave_setup SET audio_path = $1, comm_audio_path = $2 WHERE id = $3",
+                    {paths.audio_path, paths.comm_audio_path, std::to_string(paths.setup_id)});
+        } else if (!paths.audio_path.empty() || !paths.comm_audio_path.empty()) {
+            throw PostgresException("SAVE",
+                    "The station database has no rave_setup record, so the audio paths cannot be saved.");
         }
 
-        for (auto const& [name, entity] : audio_store_edm.modelEntities()) {
-            auto audio_store = dynamic_pointer_cast<AudioStore>(entity);
+        for (long long id : deleted_store_ids)
+            db.exec("DELETE FROM rave_audiostore WHERE id = $1", {std::to_string(id)});
 
-            audio_stores.push_back(audio_store);
-
-        }
-
-        return audio_stores;
+        for (auto& store : new_stores)
+            store.id = db.insert_returning_id(
+                "INSERT INTO rave_audiostore (store_name, store_path, store_type) "
+                "VALUES ($1, $2, $3) RETURNING id",
+                {store.store_name, store.store_path, store.store_type});
 
+        tx.commit();
     }
 
     bool ClusterController::cluster_server_authentication()
```

**4.** `save_station_setup()` is replaced by `save_station_details()`: one transaction that updates `rave_setup` by id, deletes removed stores and inserts new ones. `get_server_conn_info()` now takes a `const Server&`.

```diff
@@ -330,48 +344,17 @@
        }
     }
 
-    ConnInfo ClusterController::get_server_conn_info(std::shared_ptr<ClusterManager::Server> server)
+    ConnInfo ClusterController::get_server_conn_info(const ClusterManager::Server& server)
     {
         ConnInfo ci;
-        ci.username = server->db_admin()->value();
-        ci.password = decrypt_str(server->db_admin_password()->value());
-        ci.host = server->server_ip()->value();
-        ci.port = server->port_no()->value();
+        ci.username = server.db_admin()->value();
+        ci.password = decrypt_str(server.db_admin_password()->value());
+        ci.host = server.server_ip()->value();
+        ci.port = server.port_no()->value();
 
         return ci;
     }
 
-    bool ClusterController::save_station_setup(ClusterManager::Station* station)
-    {
-        auto server = get_server_from_station(station);
-
-        qDebug() << "Server Name: "  << server->server_name()->to_qstring();
-        qDebug() << "IP Address : "  << server->server_ip()->to_qstring();
-        qDebug() << "Port       : "  << server->port_no()->value();
-
-
-
-        ConnInfo ci = get_server_conn_info(server);
-        ci.db_name = station->db_name()->value();
-
-        Authentication auth(ci);
-
-        std::string sql = std::format("UPDATE rave_setup set audio_path = '{}', comm_audio_path = '{}'",
-                                      station->audio_folder()->value(),
-                                      station->comm_audio_folder()->value());
-        EntityDataModel setup_edm(std::make_shared<RavenSetup>(), auth);
-
-        try {
-            setup_edm.executeRawSQL(sql);
-        }catch(DatabaseException& de){
-            std::cout << de.errorMessage() << '\n';
-            return false;
-        }
-
-        return true;
-
-    }
-
     bool ClusterController::grant_user_table_access(std::string username)
     {
         std::string sql = std::format("Select id, username, station_id from rave_useraccess where username = '{}'", username);
```

**5.** `table_access()`: removed debug output and added a null check on the station.

```diff
@@ -414,10 +397,9 @@
 
     bool ClusterController::table_access(std::string username, int station_id)
     {
-
-        qDebug() << "Station ID: "<< station_id;
-
         auto stn = station(station_id);
+        if (stn == nullptr)
+            return false;
 
         std::string db_name = stn->db_name()->value();
 
```

**6.** `table_access()`: grants now run on a registry connection to the station DB. The passwords are no longer printed to stdout, and the function now returns a value (it used to fall off the end).

```diff
@@ -425,60 +407,38 @@
 
         auto act_svrs = active_servers_by_db(std::move(db_servers), db_name);
 
-
         if (act_svrs.size() == 0)
             return false;
 
         for (auto& server : act_svrs)
         {
-            ConnInfo ci;
+            ConnInfo ci = get_server_conn_info(*server);
             ci.db_name = db_name;
-            ci.host = server->server_ip()->value();
-            ci.port = server->port_no()->value();
-            ci.username = server->db_admin()->value();
-            ci.password = decrypt_str(server->db_admin_password()->value());
-
-            // TODO:: Add logging
-            std::cout << "DB Name: "<< ci.db_name << '\n';
-            std::cout << "Host: "<< ci.host << '\n';
-            std::cout << "Port: "<< ci.port << '\n';
-            std::cout << "Username: "<< ci.username << '\n';
-            std::cout << "Password: "<< ci.password << '\n';
-
-            Authentication auth(ci);
-            EntityDataModel grant_edm(auth);
-
 
-            std::string grant_table_stmt = grant_table_privileges_stmt(username);
             try{
-                grant_edm.executeRawSQL(grant_table_stmt);
-                std::string msg = std::format("Table privileges granted on host `{}`", ci.host);
-                std::cout<< msg << '\n';
-            } catch(DatabaseException& de){
-                qDebug() << "Error creating user: \n"
-                         << stoq(de.errorMessage());
-            }
+                auto& db = DbConnections::instance().get(ci);
 
+                db.exec(grant_table_privileges_stmt(username));
+                qDebug() << stoq(std::format("Table privileges granted on `{}`", describe(ci)));
+
+                db.exec(grant_sequence_privileges_stmt(username));
+                qDebug() << stoq(std::format("Sequence privileges granted on `{}`", describe(ci)));
 
-            std::string grant_seq_stmt = grant_sequence_privileges_stmt(username);
-            try{
-                grant_edm.executeRawSQL(grant_seq_stmt);
-                std::string msg = std::format("Sequence privileges granted on host `{}`", ci.host);
-                std::cout<< msg << '\n';
             } catch(DatabaseException& de){
-                qDebug() << "Error creating user: \n"
+                qDebug() << "Error granting privileges: \n"
                          << stoq(de.errorMessage());
             }
-
-
         }
 
+        return true;
     }
 
 
     bool ClusterController::grant_user_station_access(std::string username, int station_id)
     {
         auto stn = station(station_id);
+        if (stn == nullptr)
+            return false;
 
         std::string db_name = stn->db_name()->value();
 
```

**7.** `grant_user_station_access()`: same as above. The old `connect_to_station()` silently reused the cluster connection, so `CREATE USER` and the grants ran on the wrong database.

```diff
@@ -491,28 +451,21 @@
 
         for (auto& server : act_svrs)
         {
-            ConnInfo ci;
+            ConnInfo ci = get_server_conn_info(*server);
             ci.db_name = db_name;
-            ci.host = server->server_ip()->value();
-            ci.port = server->port_no()->value();
-            ci.username = server->db_admin()->value();
-            ci.password = decrypt_str(server->db_admin_password()->value());
-
-            // TODO:: Add logging
-            std::cout << "DB Name: "<< ci.db_name << '\n';
-            std::cout << "Host: "<< ci.host << '\n';
-            std::cout << "Port: "<< ci.port << '\n';
-            std::cout << "Username: "<< ci.username << '\n';
-            std::cout << "Password: "<< ci.password << '\n';
-
-            Authentication auth(ci);
-            auth.connect_to_station(ci);
-
-
-            //break;
-
-            //EntityDataModel edm(auth);
 
+            // Station database connection of its own. Previously
+            // Authentication::connect_to_station() reused the framework's
+            // existing connection, so these statements ran on the cluster
+            // database instead of the station database.
+            PgConnection* db = nullptr;
+            try{
+                db = &DbConnections::instance().get(ci);
+            } catch(DatabaseException& de){
+                qDebug() << "Cannot connect to station database: \n"
+                         << stoq(de.errorMessage());
+                continue;
+            }
 
             auto user = std::make_unique<SECURITY::User>();
 
```

**8.** `grant_user_station_access()`: create user, sequence grants and table grants use the station connection.

```diff
@@ -520,33 +473,23 @@
             user->set_rol_password("abc123");
 
             // TODO: Build a better abstraction for making create statements
-            /* --------------------------------------------------------- */
-
-            //EntityDataModel user_edm(auth);
             std::string create_stmt = user->make_create_user_stmt();
-            std::cout << create_stmt << '\n';
 
             qDebug() << "<< Creating user in station... >>";
 
             try{
-                //user_edm.executeRawSQL(create_stmt);
-                auth.dbManager()->executeRawSQL(create_stmt);
-                std::string msg = std::format("User created in the station `{}`", ci.host);
-                qDebug() << stoq(msg);
+                db->exec(create_stmt);
+                qDebug() << stoq(std::format("User created on `{}`", describe(ci)));
             } catch(DatabaseException& de){
                 qDebug() << "Error creating user: \n"
                          << stoq(de.errorMessage());
             }
-              //  -- Sequence privileges ---
 
             qDebug() << "<< Granting privileges to sequences... >>";
 
-            //EntityDataModel seq_edm(auth);
-            std::string seq_priv = grant_sequence_privileges_stmt(username);
             try{
-                auth.dbManager()->executeRawSQL(seq_priv);
-                std::string seq_msg = std::format("Sequence privileges granted to user `{}`", username);
-                qDebug() << stoq(seq_msg);
+                db->exec(grant_sequence_privileges_stmt(username));
+                qDebug() << stoq(std::format("Sequence privileges granted to user `{}`", username));
             }catch(DatabaseException& de){
                 qDebug() << "Error granting sequence privileges: \n"
                          << stoq(de.errorMessage());
```

**9.** `grant_user_station_access()`: table grants, plus the missing `return true`.

```diff
@@ -554,25 +497,16 @@
 
             qDebug() << "<< Granting privileges to database tables... >>";
 
-              // Grant table privileges
-            //EntityDataModel tab_edm(auth);
-
-            std::string user_priv = grant_table_privileges_stmt(username);
-
             try{
-                auth.dbManager()->executeRawSQL(user_priv);
-                std::string priv_msg = std::format("Table privileges granted to user `{}`", username);
-
-                qDebug() << stoq(priv_msg);
-
+                db->exec(grant_table_privileges_stmt(username));
+                qDebug() << stoq(std::format("Table privileges granted to user `{}`", username));
             } catch (DatabaseException& de) {
                 qDebug() << "Error granting privileges: \n"
                          << stoq(de.errorMessage());
             }
-
-            /* ---------------------------------------------------------- */
-
         }
+
+        return true;
     }
 
 
```

**10.** `active_servers_by_db()` uses `DbConnections::test_connection`, which closes its test connection (the old one leaked one per server).

```diff
@@ -580,25 +514,20 @@
     {
         ClusterServers active_svrs;
 
-        ConnInfo ci;
-
         for(auto& server : servers)
         {
+            ConnInfo ci = get_server_conn_info(*server);
             ci.db_name = db_name;
-            ci.host = server->server_ip()->value();
-            ci.port = server->port_no()->value();
-            ci.username = server->db_admin()->value();
-            ci.password = decrypt_str(server->db_admin_password()->value());
 
             try{
-                Authentication::test_connection(ci);
+                DbConnections::test_connection(ci);   // closes the test connection
                 active_svrs.push_back(std::move(server));
-            } catch(PostgresException& pa) {
+            } catch(DatabaseException&) {
                 qDebug() << "active_servers_by_db:: Server *NOT* available";
             }
         }
 
-        return std::move(active_svrs);
+        return active_svrs;
     }
 
     std::unique_ptr<ClusterManager::Station> ClusterController::station(int station_id)
```

**11.** `fetch_table_sequences()`: guard against an empty result. The `do/while` loop used to read element 0 of an empty cache and crash.

```diff
@@ -634,6 +563,9 @@
 
        edm.readRaw(sql.str());
 
+       if (edm.getDBManager()->provider()->cacheSize() == 0)
+           return;
+
        auto cache = edm.getDBManager()->provider()->cache();
        cache->first();
        do{
```

**12.** `create_user()`: added the missing `return true`.

```diff
@@ -653,6 +585,7 @@
        EntityDataModel edm;
        std::string create_stmt = user->make_create_user_stmt();
        edm.executeRawSQL(create_stmt);
+       return true;
     }
 
     std::string ClusterController::grant_table_privileges_stmt(std::string username)
```

**13.** `grant_table_privileges_stmt_v2()`: same empty-result guard.

```diff
@@ -684,6 +617,9 @@
         std::string grant_stmts{""};
 
         cluster_edm.readRaw(sql.str());
+        if (cluster_edm.getDBManager()->provider()->cacheSize() == 0)
+            return grant_stmts;
+
         auto cache = cluster_edm.getDBManager()->provider()->cache();
         cache->first();
         do{
```

**14.** `flag_password_for_reset()`: runs as the cluster admin on its own connection (parameterised UPDATE, then INSERT if no row) instead of swapping the shared connection.

```diff
@@ -724,33 +660,21 @@
 
     void ClusterController::flag_password_for_reset(std::string username)
     {
-        Authentication auth1;
-        ConnInfo ci = auth1.cluster_server_conninfo();
-        ci.username = "postgres";
-
-        std::cout<< "^^" << '\n';
-        std::cout << ci;
-        std::cout<< "^^" << '\n';
+        // Runs as the cluster admin account on a separate connection, so the
+        // logged-in user's cluster connection is not replaced.
+        Authentication auth;
+        ConnInfo ci = auth.cluster_server_conninfo();
 
         try {
-            Authentication::test_connection(ci);
-            Authentication auth(ci);
-            EntityDataModel sel_edm(auth);
-
-            std::string sql = std::format("Select * from rave_userconfig where username = '{}'", username);
-            int count = sel_edm.readRaw(sql);
-
-            if (count > 0){
-               std::string upd_sql = std::format("Update rave_userconfig set reset_password = 1 where username = '{}' ", username);
-               EntityDataModel upd_edm;
-               upd_edm.executeRawSQL(upd_sql);
-            } else {
-               std::string ins_sql = std::format("Insert into rave_userconfig (username, reset_password) Values ('{}', 1)", username);
-               EntityDataModel ins_edm;
-               ins_edm.executeRawSQL(ins_sql);
-            }
+            auto& db = DbConnections::instance().get(ci);
+
+            int updated = db.exec("UPDATE rave_userconfig SET reset_password = 1 WHERE username = $1",
+                                  {username});
+            if (updated == 0)
+                db.exec("INSERT INTO rave_userconfig (username, reset_password) VALUES ($1, 1)",
+                        {username});
         } catch (DatabaseException& de) {
-            std::cout << de.errorMessage() << '\n';
+            qDebug() << "flag_password_for_reset:" << stoq(de.errorMessage());
         }
     }
 
```

**15.** `stations_attached_to_user()`: same empty-result guard.

```diff
@@ -780,6 +704,9 @@
         std::string filter = edm->prepareFilter(user_filter);
         edm->search(filter);
 
+        if (edm->getDBManager()->provider()->cacheSize() == 0)
+            return station_ids;
+
         auto cache = edm->getDBManager()->provider()->cache();
         cache->first();
 
```

## stationform.h

Adds slots for add/delete, the remembered station connection (`m_station_db`), the loaded setup row, pending deletes, and the new widgets (Delete button, status label).

```diff
@@ -1,13 +1,20 @@
 #ifndef STATIONFORM_H
 #define STATIONFORM_H
 
+#include <optional>
+#include <vector>
+
 #include <QDialog>
 
 #include "../../../framework/baseentitydetaildlg.h"
+#include "../security/structs.h"
+#include "clustercontroller.h"
 
 class QTableWidget;
 class QLineEdit;
 class QComboBox;
+class QLabel;
+class QPushButton;
 
 namespace Ui {
 class StationForm;
```

```diff
@@ -31,21 +38,39 @@
     void populateEntityFields() override;
     void populateFormWidgets() override;
 
+private slots:
+    void add_audio_store();
+    void delete_audio_store();
+    void update_store_buttons();
+
 private:
-    void save_station_setup();
     void setup_audio_store_widgets();
     void make_store_table();
     void populate_cbox();
 
+    void load_station_db_details();
+    void set_station_db_available(bool available, const QString& reason = {});
+    void add_store_row(const ClusterManager::StationAudioStore& store);
+    QString store_type_label(const std::string& code) const;
+    std::vector<ClusterManager::StationAudioStore> new_stores() const;
+    ActionResult save_station_db_details();
+
     Ui::StationForm *ui;
     ClusterManager::Station* m_station;
 
-    QTableWidget* m_tw_audio_stores;
-
-    QLineEdit* m_edt_store_name;
-    QLineEdit* m_edt_store_path;
-    QComboBox* m_cb_store_type;
-
+    // Station database the form was loaded from. Saved back to the same
+    // database even if the user edits the "Database Name" field.
+    std::optional<ConnInfo> m_station_db;
+    ClusterManager::StationSetupPaths m_setup_paths;
+    std::vector<long long> m_deleted_store_ids;
+
+    QTableWidget* m_tw_audio_stores{nullptr};
+    QLineEdit* m_edt_store_name{nullptr};
+    QLineEdit* m_edt_store_path{nullptr};
+    QComboBox* m_cb_store_type{nullptr};
+    QPushButton* m_btn_add_store{nullptr};
+    QPushButton* m_btn_delete_store{nullptr};
+    QLabel* m_lbl_station_db{nullptr};
 };
 
 #endif // STATIONFORM_H
```

## stationform.cpp

Most of this file is new. In order: the constructor sets field length limits; `saveRecord()` validates first, then saves to the station DB; `populateFormWidgets()` loads through `load_station_db_details()` (no more `connect_to_cluster_server()` call); the store tab gains Delete, a status label and signal wiring; the combo text and code are swapped the right way round; and the new helpers handle add (with validation and duplicate check), delete (with confirmation, multi-select) and collecting unsaved rows.

```diff
@@ -1,10 +1,13 @@
+#include <algorithm>
+
 #include <QHBoxLayout>
 #include <QVBoxLayout>
 #include <QGridLayout>
 #include <QLineEdit>
 #include <QLabel>
 #include <QComboBox>
-
+#include <QHeaderView>
+#include <QMessageBox>
 #include <QPushButton>
 #include <QTableWidget>
 
```

```diff
@@ -13,13 +16,17 @@
 
 #include "../../../rave/framework/ui_baseentitydetaildlg.h"
 #include "../../../rave/framework/baseentitydetaildlg.h"
-#include "../framework/ravensetup.h"
-#include "../framework/audio_store.h"
-#include "../security/authentication.h"
+#include "../framework/ravenexception.h"
 
 #include "station.h"
 #include "clustercontroller.h"
 
+namespace {
+    enum StoreColumn { ColName = 0, ColPath = 1, ColType = 2 };
+    constexpr int IdRole = Qt::UserRole;        // on the name cell: rave_audiostore.id (0 = new)
+    constexpr int TypeRole = Qt::UserRole;      // on the type cell: store_type code
+}
+
 StationForm::StationForm(ClusterManager::Station* station, QDialog* parent)
     :BaseEntityDetailDlg(parent)
     ,ui(new Ui::StationForm)
```

```diff
@@ -30,12 +37,18 @@
 
     setup_audio_store_widgets();
 
+    // rave_setup.audio_path / comm_audio_path are varchar(255)
+    ui->edtAudioPath->setMaxLength(255);
+    ui->edtCommAudioPath->setMaxLength(255);
+    m_edt_store_name->setMaxLength(255);
+    m_edt_store_path->setMaxLength(300);
+
     populateFormWidgets();
 
     ui->edtStation->setFocusPolicy(Qt::StrongFocus);
     ui->edtStation->setFocus();
 
-    setMinimumSize(600, 350);
+    setMinimumSize(650, 400);
 }
 
 StationForm::~StationForm()
```

```diff
@@ -45,16 +58,16 @@
 
 ActionResult StationForm::saveRecord()
 {
-
     populateEntityFields();
 
-    // Save AudioPath and Comm Audio Path to the remote server
-
-    save_station_setup(); // TODO:: Handle the return value
-
-
     ActionResult ar = m_station->validate();
-    return ar;
+    if (std::get<0>(ar) != ActionResultType::arSUCCESS)
+        return ar;
+
+    // Audio paths and audio stores live in the station database. They are
+    // written first, in one transaction; the caller then saves the station
+    // record itself to the cluster database.
+    return save_station_db_details();
 }
 
 std::string StationForm::windowTitle()
```

```diff
@@ -78,33 +91,93 @@
     ui->edtDBName->setText(stoq(m_station->db_name()->value()));
     ui->edtStationCode->setText(stoq(m_station->station_code()->value()));
 
+    load_station_db_details();
+}
+
+/* ---------------- Station database (rave_setup, rave_audiostore) ---------------- */
+
+void StationForm::load_station_db_details()
+{
+    m_station_db.reset();
+    m_deleted_store_ids.clear();
+    m_tw_audio_stores->setRowCount(0);
+
+    if (m_station->id() <= 0) {
+        set_station_db_available(false,
+            "Save the station first, then open it again to set audio paths and audio stores.");
+        return;
+    }
+
     ClusterManager::ClusterController cc;
-    auto setup = cc.fetch_setup_for_station(m_station);
+    try {
+        ConnInfo ci = cc.station_conn_info(*m_station);
+        m_setup_paths = cc.fetch_station_setup(ci);
+        auto stores = cc.fetch_station_audio_stores(ci);
 
-    auto audio_stores = cc.fetch_audio_stores(m_station);
+        m_station_db = ci;
 
-    qDebug() << " -----------------------------  ";
-    qDebug() << "Size: " << audio_stores.size() ;
-    qDebug() << " ----------------------------- ";
+        ui->edtAudioPath->setText(stoq(m_setup_paths.audio_path));
+        ui->edtCommAudioPath->setText(stoq(m_setup_paths.comm_audio_path));
 
+        for (auto const& store : stores)
+            add_store_row(store);
 
-    Authentication auth;
-    auth.connect_to_cluster_server();
+        set_station_db_available(true);
 
-    if (setup == nullptr)
-        return;
+    } catch (DatabaseException& de) {
+        set_station_db_available(false,
+            QString("Station database is not available: %1").arg(stoq(de.errorMessage())));
+    }
+}
+
+void StationForm::set_station_db_available(bool available, const QString& reason)
+{
+    ui->edtAudioPath->setEnabled(available);
+    ui->edtCommAudioPath->setEnabled(available);
 
-    ui->edtAudioPath->setText(setup->audio_folder()->to_qstring());
-    ui->edtCommAudioPath->setText(setup->comm_audio_folder()->to_qstring());
+    m_edt_store_name->setEnabled(available);
+    m_edt_store_path->setEnabled(available);
+    m_cb_store_type->setEnabled(available);
+    m_btn_add_store->setEnabled(available);
+    m_tw_audio_stores->setEnabled(available);
+
+    m_lbl_station_db->setText(reason);
+    m_lbl_station_db->setVisible(!available);
+
+    if (available)
+        ui->edtAudioPath->setToolTip({});
+    else
+        ui->edtAudioPath->setToolTip(reason);
 
+    update_store_buttons();
 }
 
-void StationForm::save_station_setup()
+ActionResult StationForm::save_station_db_details()
 {
+    if (!m_station_db.has_value())
+        return std::make_tuple(ActionResultType::arSUCCESS, std::string{});
+
+    ClusterManager::StationSetupPaths paths = m_setup_paths;
+    paths.audio_path = ui->edtAudioPath->text().trimmed().toStdString();
+    paths.comm_audio_path = ui->edtCommAudioPath->text().trimmed().toStdString();
+
+    auto added = new_stores();
+
     ClusterManager::ClusterController cc;
-    cc.save_station_setup(m_station);
+    try {
+        cc.save_station_details(*m_station_db, paths, added, m_deleted_store_ids);
+    } catch (DatabaseException& de) {
+        return std::make_tuple(ActionResultType::arERROR,
+                               "Station database was not updated: " + de.errorMessage());
+    }
+
+    m_setup_paths = paths;
+    m_deleted_store_ids.clear();
+    return std::make_tuple(ActionResultType::arSUCCESS, std::string{});
 }
 
+/* ---------------- Audio store tab ---------------- */
+
 void StationForm::setup_audio_store_widgets()
 {
     QLabel* lbl_store_name = new QLabel("Store Name");
```

```diff
@@ -124,43 +197,199 @@
     gridForm->addWidget(m_edt_store_name, 1, 0);
     gridForm->addWidget(m_edt_store_path, 1, 1);
     gridForm->addWidget(m_cb_store_type, 1, 2);
+    gridForm->setColumnStretch(1, 1);
 
     populate_cbox();
 
-    auto* btnAddStore = new QPushButton("Add");
-    gridForm->addWidget(btnAddStore, 1, 3);
+    m_btn_add_store = new QPushButton("Add");
+    gridForm->addWidget(m_btn_add_store, 1, 3);
 
     make_store_table();
 
-    auto vl_main = new QVBoxLayout;
+    m_btn_delete_store = new QPushButton("Delete");
+    auto* hl_buttons = new QHBoxLayout;
+    hl_buttons->addStretch();
+    hl_buttons->addWidget(m_btn_delete_store);
+
+    m_lbl_station_db = new QLabel();
+    m_lbl_station_db->setWordWrap(true);
+    m_lbl_station_db->setStyleSheet("color: #a33;");
+    m_lbl_station_db->setVisible(false);
 
+    auto vl_main = new QVBoxLayout;
+    vl_main->addWidget(m_lbl_station_db);
     vl_main->addLayout(gridForm);
     vl_main->addWidget(m_tw_audio_stores);
+    vl_main->addLayout(hl_buttons);
 
     ui->tabAS->setLayout(vl_main);
-}
 
+    connect(m_btn_add_store, &QPushButton::clicked, this, &StationForm::add_audio_store);
+    connect(m_edt_store_path, &QLineEdit::returnPressed, this, &StationForm::add_audio_store);
+    connect(m_btn_delete_store, &QPushButton::clicked, this, &StationForm::delete_audio_store);
+    connect(m_tw_audio_stores, &QTableWidget::itemSelectionChanged, this, &StationForm::update_store_buttons);
+}
 
 void StationForm::make_store_table()
 {
-   m_tw_audio_stores = new QTableWidget();
-   m_tw_audio_stores->setColumnCount(3);
-   QStringList header;
-   header << "Store Name" << "Store Path" << "Store Type";
-   m_tw_audio_stores->setHorizontalHeaderLabels(header);
-
-   m_tw_audio_stores->setColumnWidth(0, 150);
-   m_tw_audio_stores->setColumnWidth(1, 250);
-   m_tw_audio_stores->setColumnWidth(2, 200);
-   //m_tw_audio_stores->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
-   //m_tw_audio_stores->setSelectionBehavior(QAbstractItemView::SelectRows);
-
+    m_tw_audio_stores = new QTableWidget();
+    m_tw_audio_stores->setColumnCount(3);
+    QStringList header;
+    header << "Store Name" << "Store Path" << "Store Type";
+    m_tw_audio_stores->setHorizontalHeaderLabels(header);
+
+    m_tw_audio_stores->setColumnWidth(ColName, 150);
+    m_tw_audio_stores->setColumnWidth(ColPath, 250);
+    m_tw_audio_stores->horizontalHeader()->setSectionResizeMode(ColPath, QHeaderView::Stretch);
+    m_tw_audio_stores->setSelectionBehavior(QAbstractItemView::SelectRows);
+    m_tw_audio_stores->setSelectionMode(QAbstractItemView::ExtendedSelection);
+    m_tw_audio_stores->setEditTriggers(QAbstractItemView::NoEditTriggers);
+    m_tw_audio_stores->verticalHeader()->setVisible(false);
 }
+
 void StationForm::populate_cbox()
 {
-    m_cb_store_type->addItem("SONG", "Song");
-    m_cb_store_type->addItem("COMM", "Commercial");
-    m_cb_store_type->addItem("JING", "Jingle");
-    m_cb_store_type->addItem("DROP", "Drop");
-    m_cb_store_type->addItem("NBITE", "News Bite");
-}
\ No newline at end of file
+    // Text shown to the user, data = code stored in rave_audiostore.store_type
+    m_cb_store_type->addItem("Song", "SONG");
+    m_cb_store_type->addItem("Commercial", "COMM");
+    m_cb_store_type->addItem("Jingle", "JING");
+    m_cb_store_type->addItem("Drop", "DROP");
+    m_cb_store_type->addItem("News Bite", "NBITE");
+}
+
+QString StationForm::store_type_label(const std::string& code) const
+{
+    int index = m_cb_store_type->findData(stoq(code));
+    return (index >= 0) ? m_cb_store_type->itemText(index) : stoq(code);
+}
+
+void StationForm::add_store_row(const ClusterManager::StationAudioStore& store)
+{
+    int row = m_tw_audio_stores->rowCount();
+    m_tw_audio_stores->insertRow(row);
+
+    auto* name_item = new QTableWidgetItem(stoq(store.store_name));
+    name_item->setData(IdRole, QVariant::fromValue<qlonglong>(store.id));
+
+    auto* path_item = new QTableWidgetItem(stoq(store.store_path));
+    path_item->setToolTip(stoq(store.store_path));
+
+    auto* type_item = new QTableWidgetItem(store_type_label(store.store_type));
+    type_item->setData(TypeRole, stoq(store.store_type));
+
+    if (store.id == 0) {
+        // Not saved yet: show it in italics until the form is saved.
+        QFont font = name_item->font();
+        font.setItalic(true);
+        name_item->setFont(font);
+        path_item->setFont(font);
+        type_item->setFont(font);
+    }
+
+    m_tw_audio_stores->setItem(row, ColName, name_item);
+    m_tw_audio_stores->setItem(row, ColPath, path_item);
+    m_tw_audio_stores->setItem(row, ColType, type_item);
+}
+
+void StationForm::add_audio_store()
+{
+    if (!m_station_db.has_value())
+        return;
+
+    const QString name = m_edt_store_name->text().trimmed();
+    const QString path = m_edt_store_path->text().trimmed();
+    const QString type = m_cb_store_type->currentData().toString();
+
+    if (name.isEmpty()) {
+        QMessageBox::warning(this, "Audio Store", "Enter a store name.");
+        m_edt_store_name->setFocus();
+        return;
+    }
+    if (path.isEmpty()) {
+        QMessageBox::warning(this, "Audio Store", "Enter a store path.");
+        m_edt_store_path->setFocus();
+        return;
+    }
+    if (name.size() > 255 || path.size() > 300) {
+        QMessageBox::warning(this, "Audio Store",
+                             "The store name is limited to 255 characters and the path to 300.");
+        return;
+    }
+
+    for (int row = 0; row < m_tw_audio_stores->rowCount(); ++row) {
+        const QString row_path = m_tw_audio_stores->item(row, ColPath)->text();
+        const QString row_type = m_tw_audio_stores->item(row, ColType)->data(TypeRole).toString();
+        if (row_path.compare(path, Qt::CaseInsensitive) == 0 && row_type == type) {
+            QMessageBox::warning(this, "Audio Store",
+                                 "This path is already listed for this store type.");
+            return;
+        }
+    }
+
+    ClusterManager::StationAudioStore store;
+    store.store_name = name.toStdString();
+    store.store_path = path.toStdString();
+    store.store_type = type.toStdString();
+    add_store_row(store);
+
+    m_edt_store_name->clear();
+    m_edt_store_path->clear();
+    m_edt_store_name->setFocus();
+}
+
+void StationForm::delete_audio_store()
+{
+    auto selected = m_tw_audio_stores->selectionModel()->selectedRows();
+    if (selected.isEmpty())
+        return;
+
+    QString question = (selected.size() == 1)
+        ? QString("Delete audio store \"%1\"?")
+              .arg(m_tw_audio_stores->item(selected.first().row(), ColName)->text())
+        : QString("Delete %1 audio stores?").arg(selected.size());
+    question += "\n\nThe change is written to the station database when you save the station.";
+
+    if (QMessageBox::question(this, "Delete Audio Store", question) != QMessageBox::Yes)
+        return;
+
+    // Remove from the bottom up so row numbers stay valid.
+    std::vector<int> rows;
+    for (auto const& index : selected)
+        rows.push_back(index.row());
+    std::sort(rows.rbegin(), rows.rend());
+
+    for (int row : rows) {
+        long long id = m_tw_audio_stores->item(row, ColName)->data(IdRole).toLongLong();
+        if (id > 0)
+            m_deleted_store_ids.push_back(id);
+        m_tw_audio_stores->removeRow(row);
+    }
+
+    update_store_buttons();
+}
+
+void StationForm::update_store_buttons()
+{
+    if (m_btn_delete_store == nullptr)
+        return;
+
+    bool has_selection = m_tw_audio_stores->selectionModel() != nullptr &&
+                         !m_tw_audio_stores->selectionModel()->selectedRows().isEmpty();
+    m_btn_delete_store->setEnabled(m_station_db.has_value() && has_selection);
+}
+
+std::vector<ClusterManager::StationAudioStore> StationForm::new_stores() const
+{
+    std::vector<ClusterManager::StationAudioStore> stores;
+    for (int row = 0; row < m_tw_audio_stores->rowCount(); ++row) {
+        if (m_tw_audio_stores->item(row, ColName)->data(IdRole).toLongLong() != 0)
+            continue;
+
+        ClusterManager::StationAudioStore store;
+        store.store_name = m_tw_audio_stores->item(row, ColName)->text().toStdString();
+        store.store_path = m_tw_audio_stores->item(row, ColPath)->text().toStdString();
+        store.store_type = m_tw_audio_stores->item(row, ColType)->data(TypeRole).toString().toStdString();
+        stores.push_back(std::move(store));
+    }
+    return stores;
+}
```

## clustermanagerdlg.cpp

**1.** Includes `dbconnections.h`.

```diff
@@ -40,6 +40,7 @@
 
 #include "clusterform.h"
 #include "stationform.h"
+#include "dbconnections.h"
 #include "serverform.h"
 #include "storagediskform.h"
 #include "audiofolderform.h"
```

**2.** `new_station()`: health-checks the cluster connection before inserting the station.

```diff
@@ -590,6 +591,8 @@
                     stoq(station->station_name()->value());
         station_item.node_icon_file = "station05_sm.bmp";
 
+        ClusterManager::DbConnections::ensure_cluster_connection();
+
         EntityDataModel edm;
         station->set_cluster(cluster_id);
         int id = edm.createEntityDB(*station);
```

**3.** `edit_station()`: removed the `Authentication cauth` reconnect workaround and the AAA/BBB/CCC debug lines. The shared connection is always the cluster DB now, so a plain `EntityDataModel` is correct.

```diff
@@ -672,15 +675,14 @@
 
     if (sform->exec()){
 
-        qDebug() << "AAA";
+        // The framework connection is always the cluster database now (station
+        // databases use their own connections), so there is nothing to switch
+        // back. Just make sure the connection survived while the form was open.
+        ClusterManager::DbConnections::ensure_cluster_connection();
 
-        Authentication cauth;
-        EntityDataModel edm(std::make_shared<ClusterManager::Station>(), cauth);
-        qDebug() << "BBB";
+        EntityDataModel edm;
         edm.updateEntity(*station);
 
-        qDebug() << "CCC";
-
         station_node->setText(0, stoq(station->station_name()->value()));
     }
 
```

## serverform.cpp

**1.** Include.

```diff
@@ -11,6 +11,7 @@
 
 #include "../security/authentication.h"
 #include "../security/structs.h"
+#include "dbconnections.h"
 
 #include "server.h"
 
```

**2.** "Test connection" button uses the non-leaking test.

```diff
@@ -125,7 +126,7 @@
     ci.password = ui->edtPassword->text().toStdString();
 
     try{
-        Authentication::test_connection(ci);
+        ClusterManager::DbConnections::test_connection(ci);
         showMessage("Connection test successfull");
     }catch(PostgresException& pe){
         QString err_msg = QString::fromStdString(pe.errorMessage());
```

## useraccessform.cpp

**1.** Include.

```diff
@@ -7,6 +7,7 @@
 #include "station.h"
 #include "server.h"
 #include "clustercontroller.h"
+#include "dbconnections.h"
 #include "../security/authentication.h"
 #include "../security/user.h"
 
```

**2.** DB server probe uses the non-leaking test.

```diff
@@ -360,7 +361,7 @@
 
 
         try{
-            Authentication::test_connection(ci);
+            ClusterManager::DbConnections::test_connection(ci);
             std::cout << "DB server found." << '\n';
             break;
         }catch(PostgresException& pe) {
```

## CMakeLists.txt

**1.** Adds the new header to the source list (so it shows in Qt Creator). No link changes.

```diff
@@ -85,6 +85,7 @@
         useraccess.cpp
         clustercontroller.h
         clustercontroller.cpp
+        dbconnections.h
 
         ${NETWORK_DIR}/clientsocket.h
         ${NETWORK_DIR}/clientsocket.cpp
```

## dbconnections.h (new file)

```cpp
#ifndef CLUSTERMAN_DBCONNECTIONS_H
#define CLUSTERMAN_DBCONNECTIONS_H

/*
 * Cluster Manager database connections (clusterman-only layer)
 * -----------------------------------------------------------
 *
 * Why this exists
 *   The shared framework keeps ONE process-wide libpq connection
 *   (PostgresConnector::instance). Every EntityDataModel built with an
 *   Authentication object calls connect_to_server(), which nullifies that
 *   singleton and opens a new one. So opening a station database silently
 *   re-points every later default EntityDataModel at the station database,
 *   and the old connection is leaked (never PQfinish'ed).
 *
 * The rule from now on
 *   1. The framework singleton is the CLUSTER database connection, full stop.
 *      It is opened once at login. Cluster Manager code keeps using the
 *      default EntityDataModel for cluster tables and never swaps it.
 *   2. Every other database (station databases, the "postgres" admin
 *      database on a DB server) goes through DbConnections below. Each
 *      connection is owned here, keyed by its connection string, opened
 *      lazily, reused, and reconnected automatically if it drops.
 *   3. Queries are parameterised (PQexecParams) so values are never pasted
 *      into SQL.
 *
 * This file is header-only on purpose: security/loginform.cpp (shared with
 * the station apps) includes clustercontroller.h, so keeping the layer in a
 * header means no other project's build files need to change.
 *
 * All of this is meant to be used from the GUI thread only.
 */

#include <map>
#include <memory>
#include <string>
#include <vector>
#include <format>

#include <libpq-fe.h>

#include "../security/structs.h"
#include "../security/authentication.h"
#include "../framework/databaseconnector.h"
#include "../framework/ravenexception.h"

namespace ClusterManager
{
    using DbRow = std::map<std::string, std::string>;
    using DbRows = std::vector<DbRow>;
    using DbParams = std::vector<std::string>;

    // Quote a value for a libpq connection string ('...' with \ and ' escaped).
    inline std::string conninfo_quote(const std::string& value)
    {
        std::string out{"'"};
        for (char c : value) {
            if (c == '\\' || c == '\'')
                out += '\\';
            out += c;
        }
        out += '\'';
        return out;
    }

    inline std::string make_conninfo(const ConnInfo& ci, int connect_timeout_secs = 5)
    {
        std::string s;
        if (!ci.host.empty())
            s += "host=" + conninfo_quote(ci.host) + " ";
        if (ci.port > 0)
            s += "port=" + std::to_string(ci.port) + " ";
        s += "dbname=" + conninfo_quote(ci.db_name) + " ";
        s += "user=" + conninfo_quote(ci.username) + " ";
        s += "password=" + conninfo_quote(ci.password) + " ";
        s += "connect_timeout=" + std::to_string(connect_timeout_secs);
        return s;
    }

    // Human readable description of a connection, without the password.
    inline std::string describe(const ConnInfo& ci)
    {
        return std::format("{}@{}:{}/{}", ci.username, ci.host, ci.port, ci.db_name);
    }

    /* ------------------------------------------------------------------ */

    class PgConnection
    {
    public:
        PgConnection(std::string conninfo, std::string label)
            : m_conninfo{std::move(conninfo)}
            , m_label{std::move(label)}
        {
            connect();
        }

        ~PgConnection()
        {
            if (m_conn != nullptr)
                PQfinish(m_conn);
        }

        PgConnection(const PgConnection&) = delete;
        PgConnection& operator=(const PgConnection&) = delete;

        const std::string& label() const { return m_label; }

        bool is_ok() const
        {
            return m_conn != nullptr && PQstatus(m_conn) == CONNECTION_OK;
        }

        // SELECT ... -> rows as column-name/value maps (NULL -> "").
        DbRows query(const std::string& sql, const DbParams& params = {})
        {
            PGresult* res = run(sql, params, PGRES_TUPLES_OK);

            DbRows rows;
            const int nrows = PQntuples(res);
            const int ncols = PQnfields(res);
            rows.reserve(nrows);
            for (int r = 0; r < nrows; ++r) {
                DbRow row;
                for (int c = 0; c < ncols; ++c) {
                    row[PQfname(res, c)] = PQgetisnull(res, r, c) ? std::string{}
                                                                   : std::string{PQgetvalue(res, r, c)};
                }
                rows.push_back(std::move(row));
            }
            PQclear(res);
            return rows;
        }

        // INSERT/UPDATE/DELETE/DDL -> number of affected rows.
        int exec(const std::string& sql, const DbParams& params = {})
        {
            PGresult* res = run(sql, params, PGRES_COMMAND_OK);
            const char* affected = PQcmdTuples(res);
            int count = (affected != nullptr && *affected != '\0') ? std::stoi(affected) : 0;
            PQclear(res);
            return count;
        }

        // INSERT ... RETURNING id -> the id.
        long long insert_returning_id(const std::string& sql, const DbParams& params = {})
        {
            PGresult* res = run(sql, params, PGRES_TUPLES_OK);
            long long id = -1;
            if (PQntuples(res) > 0 && !PQgetisnull(res, 0, 0))
                id = std::stoll(PQgetvalue(res, 0, 0));
            PQclear(res);
            return id;
        }

        void begin()
        {
            exec("BEGIN");
            m_in_tx = true;
        }

        void commit()
        {
            exec("COMMIT");
            m_in_tx = false;
        }

        void rollback() noexcept
        {
            if (m_conn != nullptr) {
                PGresult* res = PQexec(m_conn, "ROLLBACK");
                PQclear(res);
            }
            m_in_tx = false;
        }

    private:
        void connect()
        {
            if (m_conn != nullptr) {
                PQfinish(m_conn);
                m_conn = nullptr;
            }

            m_conn = PQconnectdb(m_conninfo.c_str());
            if (PQstatus(m_conn) != CONNECTION_OK) {
                std::string err = std::format("Cannot connect to {} - {}", m_label, PQerrorMessage(m_conn));
                PQfinish(m_conn);
                m_conn = nullptr;
                throw PostgresException("CONNECT", err);
            }
        }

        void ensure_connected()
        {
            if (m_conn == nullptr) {
                connect();
                return;
            }
            if (PQstatus(m_conn) != CONNECTION_OK) {
                PQreset(m_conn);
                if (PQstatus(m_conn) != CONNECTION_OK)
                    connect();  // throws if the server is really gone
            }
        }

        // Runs one statement. If the connection turned out to be dead and we
        // are not inside a transaction, reconnect once and retry.
        PGresult* run(const std::string& sql, const DbParams& params, ExecStatusType expected)
        {
            for (int attempt = 0; attempt < 2; ++attempt) {
                ensure_connected();

                std::vector<const char*> values;
                values.reserve(params.size());
                for (const auto& p : params)
                    values.push_back(p.c_str());

                PGresult* res = params.empty()
                    ? PQexec(m_conn, sql.c_str())
                    : PQexecParams(m_conn, sql.c_str(), static_cast<int>(values.size()),
                                   nullptr, values.data(), nullptr, nullptr, 0);

                if (res != nullptr && PQresultStatus(res) == expected)
                    return res;

                std::string err = (res != nullptr) ? PQresultErrorMessage(res) : PQerrorMessage(m_conn);
                PQclear(res);

                bool connection_lost = PQstatus(m_conn) != CONNECTION_OK;
                if (connection_lost && !m_in_tx && attempt == 0)
                    continue;  // reconnect and retry once

                if (connection_lost)
                    m_in_tx = false;  // the server rolled the transaction back

                throw PostgresException("QUERY", std::format("{}: {}", m_label, err));
            }
            throw PostgresException("QUERY", m_label + ": connection lost");
        }

        PGconn* m_conn{nullptr};
        std::string m_conninfo;
        std::string m_label;
        bool m_in_tx{false};
    };

    /* ------------------------------------------------------------------ */

    // RAII transaction: rolls back unless commit() was called.
    class PgTransaction
    {
    public:
        explicit PgTransaction(PgConnection& conn) : m_conn{conn} { m_conn.begin(); }
        ~PgTransaction() { if (!m_done) m_conn.rollback(); }
        void commit() { m_conn.commit(); m_done = true; }

        PgTransaction(const PgTransaction&) = delete;
        PgTransaction& operator=(const PgTransaction&) = delete;
    private:
        PgConnection& m_conn;
        bool m_done{false};
    };

    /* ------------------------------------------------------------------ */

    class DbConnections
    {
    public:
        static DbConnections& instance()
        {
            static DbConnections registry;
            return registry;
        }

        // Returns an open connection for these details, reusing an existing
        // one when the details are identical. Throws PostgresException if the
        // server cannot be reached.
        PgConnection& get(const ConnInfo& ci)
        {
            const std::string key = make_conninfo(ci);
            auto it = m_conns.find(key);
            if (it != m_conns.end())
                return *it->second;

            auto conn = std::make_unique<PgConnection>(key, describe(ci));
            auto& ref = *conn;
            m_conns.emplace(key, std::move(conn));
            return ref;
        }

        // Drop every cached connection to this host/port/database.
        void close(const ConnInfo& ci)
        {
            const std::string label = describe(ci);
            for (auto it = m_conns.begin(); it != m_conns.end();) {
                if (it->second->label() == label)
                    it = m_conns.erase(it);
                else
                    ++it;
            }
        }

        void close_all() { m_conns.clear(); }

        // Opens and closes a throw-away connection. Unlike
        // Authentication::test_connection it does not leak the connection.
        static void test_connection(const ConnInfo& ci)
        {
            const std::string conninfo = make_conninfo(ci);
            PGconn* conn = PQconnectdb(conninfo.c_str());
            const bool ok = PQstatus(conn) == CONNECTION_OK;
            std::string err = ok ? std::string{} : std::string{PQerrorMessage(conn)};
            PQfinish(conn);
            if (!ok)
                throw PostgresException("CONNECT", "Connection to database failed! - " + err);
        }

        // Health check for the framework's cluster connection. If the server
        // dropped it (network blip, server restart, idle timeout) it is
        // re-established in place with PQreset, so every PGconn* the framework
        // has cached stays valid. Call before cluster work after idle time.
        static bool ensure_cluster_connection()
        {
            PostgresConnector* pc = nullptr;
            try {
                // instance() only uses the conninfo if there is no connection
                // yet; normally the login form has already opened it.
                Authentication auth;
                pc = PostgresConnector::instance(make_conninfo(auth.cluster_server_conninfo()));
            } catch (DatabaseException&) {
                return false;
            }

            PGconn* conn = pc->connection();
            if (conn == nullptr)
                return false;

            if (PQstatus(conn) == CONNECTION_OK && PQtransactionStatus(conn) == PQTRANS_IDLE) {
                // A socket the server closed only shows up when we use it.
                PGresult* res = PQexec(conn, "SELECT 1");
                PQclear(res);
            }

            if (PQstatus(conn) != CONNECTION_OK)
                PQreset(conn);

            return PQstatus(conn) == CONNECTION_OK;
        }

    private:
        DbConnections() = default;
        std::map<std::string, std::unique_ptr<PgConnection>> m_conns;
    };
}

#endif // CLUSTERMAN_DBCONNECTIONS_H
```
