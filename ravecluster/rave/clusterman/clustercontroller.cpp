#include <tuple>
#include <format>

#include <QDebug>

#include "clustercontroller.h"
#include "station.h"
#include "server.h"
#include "useraccess.h"
#include "dbconnections.h"
#include "secretbox.h"

#include "../framework/choicefield.h"
#include "../framework/ravenexception.h"

#include "../security/authentication.h"
#include "../security/user.h"

#include "../../rave/utils/tools.h"

namespace ClusterManager
{

    ClusterController::ClusterController()
    {

    }

    std::vector<std::shared_ptr<ClusterManager::Station>> ClusterController::stations(int cluster_id)
    {
        std::vector<std::shared_ptr<ClusterManager::Station>> stns;

        ClusterManager::Station stn;

        EntityDataModel edm(std::make_unique<ClusterManager::Station>());
        auto cluster_filter = std::make_tuple(stn.cluster()->dbColumnName(), "=", cluster_id);
        std::string filter = edm.prepareFilter(cluster_filter);
        edm.search(filter);

        for (auto const& [name, entity]: edm.modelEntities()){
            auto stnptr = dynamic_cast<ClusterManager::Station*>(entity.get());
            auto station = std::make_shared<ClusterManager::Station>();

            *station = *stnptr;
            stns.push_back(std::move(station));
        }

        return std::move(stns);
    }

    std::vector<std::shared_ptr<ClusterManager::Server>> ClusterController::servers(ClusterId cluster_id, std::string server_type)
    {
        qDebug() << "6666";

        std::vector<std::shared_ptr<ClusterManager::Server>> svrs;

        ClusterManager::Server svr;

        EntityDataModel edm(std::make_unique<ClusterManager::Server>());
        auto cluster_filter = std::make_tuple(svr.cluster()->dbColumnName(), "=", cluster_id);

        qDebug() << "7777";

        std::tuple<std::string, std::string, std::string> server_filter = std::make_tuple("1", "=","1");
        if (!server_type.empty()){
            server_filter = std::make_tuple(svr.server_type()->dbColumnName(), "=", "'"+server_type+"'");
        }

        qDebug() << "8888";

        std::string filter = edm.prepareFilter(cluster_filter, server_filter);

        edm.search(filter);

        std::cout << filter << '\n';


        for (auto const& [name, entity]: edm.modelEntities())
        {
            auto svrptr = dynamic_cast<ClusterManager::Server*>(entity.get());

            auto server = std::make_shared<ClusterManager::Server>();
            *server = *svrptr;

            svrs.push_back(std::move(server));
        }

        return std::move(svrs);
    }

    bool ClusterController::grant_access(std::string username)
    {
        std::string sql = std::format("Select id, username, station_id from rave_useraccess where username = '{}'", username);

        EntityDataModel edm;
        edm.readRaw(sql);

        auto provider = edm.getDBManager()->provider();
        if (provider->cacheSize() == 0)
            return false;

        provider->cache()->first();

        do{
            auto itb = provider->cache()->currentElement()->begin();
            auto ite = provider->cache()->currentElement()->end();

            for(; itb != ite; ++itb){
                std::string field = (*itb).first;
                std::string value = (*itb).second;

                if (field == "station_id")
                {
                    int s_id = std::stoi(value);
                    grant_user_station_access(username, s_id);
                }
            }

            provider->cache()->next();
        }while(!provider->cache()->isLast());

        return true;

    }


    bool ClusterController::alter_password(std::string username, std::string password)
    {
        std::stringstream sql;

        std::string filter = std::format(" and rave_useraccess.username = '{}'", username);

        sql << "select svr.id, svr.server_name, svr.server_type, svr.server_ip,"
            << " svr.port_no, svr.db_admin, svr.db_admin_password "
            << " from rave_server svr, rave_station, rave_cluster, rave_useraccess "
            << " where svr.cluster_id = rave_cluster.id "
            <<  " and rave_cluster.id = rave_station.cluster_id "
            << " and rave_station.id = rave_useraccess.station_id "
            << " and svr.server_type = 'DBS' "
            << filter;

        EntityDataModel edm;
        edm.readRaw(sql.str());

        auto provider = edm.getDBManager()->provider();
        if (provider->cacheSize() == 0)
            return false;

        provider->cache()->first();
        do{
            auto itb = provider->cache()->currentElement()->begin();
            auto ite = provider->cache()->currentElement()->end();

            std::unique_ptr<ClusterManager::Server> server = std::make_unique<ClusterManager::Server>();
            bool password_readable = true;

            for (; itb != ite; ++itb)
            {
                std::string field = (*itb).first;
                std::string value = (*itb).second;

                if (value.empty())
                    continue;

                if (field == "server_ip"){
                    server->set_server_ip(value);
                }

                if (field == "port_no" && (!value.empty() )){
                   server->set_port_no(std::stoi(value));
                }

                if (field == "db_admin"){
                   server->set_db_admin(value);
                }
                if (field == "db_admin_password"){
                   try {
                       server->set_db_admin_password(Secrets::decrypt(value));
                   } catch (Secrets::SecretError& se) {
                       qDebug() << "alter_password: cannot read server admin password:" << se.what();
                       password_readable = false;
                   }
                }
            }

            if (password_readable)
                alter_user_password(server.get(), username, password);

            provider->cache()->next();
        }while(!provider->cache()->isLast());

        return true;

    }

    void ClusterController::alter_password_cluster_server(std::string username, std::string password)
    {
        Authentication auth;
        ConnInfo ci = auth.cluster_server_conninfo();

        auto server = std::make_unique<ClusterManager::Server>();

        server->set_db_admin("postgres");
        server->set_db_admin_password(ci.password);
        server->set_server_ip(ci.host);
        server->set_port_no(ci.port);

        alter_user_password(server.get(), username, password);

    }


    void ClusterController::remove_password_reset_flag(std::string username)
    {
        std::string sql = std::format("Update rave_userconfig set reset_password = 0 where username = '{}'", username);
        EntityDataModel edm;
        edm.executeRawSQL(sql);
    }

    void ClusterController::alter_user_password(const ClusterManager::Server* server,
                                                          const std::string username, const std::string password)
    {
        std::string sql = std::format("Alter user {} password '{}' valid until 'infinity'",
                                      username, password);

        ConnInfo ci;
        ci.username = server->db_admin()->value();
        ci.password = server->db_admin_password()->value();
        ci.host = server->server_ip()->value();
        ci.port = server->port_no()->value();
        ci.db_name = "postgres";

        try{
            // Own connection to the server's admin database. The framework's
            // cluster connection is left untouched.
            auto& db = DbConnections::instance().get(ci);
            db.exec(sql);
        }catch(DatabaseException& de){
            qDebug() << "alter_user_password:" << stoq(de.errorMessage());
        }

    }

    ConnInfo ClusterController::station_conn_info(const ClusterManager::Station& station)
    {
        const std::string db_name = station.db_name()->value();
        if (db_name.empty())
            throw PostgresException("CONNECT", "The station has no database name.");

        DbConnections::ensure_cluster_connection();

        auto db_servers = servers(station.cluster()->value(), "DBS");
        if (db_servers.empty())
            throw PostgresException("CONNECT", "No database server is set up for this station's cluster.");

        std::string last_error;
        for (auto const& server : db_servers)
        {
            ConnInfo ci = get_server_conn_info(*server);
            ci.db_name = db_name;
            try {
                DbConnections::instance().get(ci);   // opens, or reuses, the connection
                return ci;
            } catch (DatabaseException& de) {
                last_error = de.errorMessage();
            }
        }

        throw PostgresException("CONNECT",
                                std::format("Cannot reach the station database `{}`. {}", db_name, last_error));
    }

    StationSetupPaths ClusterController::fetch_station_setup(const ConnInfo& ci)
    {
        auto& db = DbConnections::instance().get(ci);
        auto rows = db.query("SELECT id, audio_path, comm_audio_path FROM rave_setup ORDER BY id LIMIT 1");

        StationSetupPaths paths;
        if (rows.empty())
            return paths;

        paths.setup_id = std::stoll(rows[0]["id"]);
        paths.audio_path = rows[0]["audio_path"];
        paths.comm_audio_path = rows[0]["comm_audio_path"];
        return paths;
    }

    std::vector<StationAudioStore> ClusterController::fetch_station_audio_stores(const ConnInfo& ci)
    {
        auto& db = DbConnections::instance().get(ci);
        auto rows = db.query("SELECT id, store_name, store_path, store_type "
                             "FROM rave_audiostore ORDER BY store_type, store_name");

        std::vector<StationAudioStore> stores;
        stores.reserve(rows.size());
        for (auto& row : rows)
        {
            StationAudioStore store;
            store.id = std::stoll(row["id"]);
            store.store_name = row["store_name"];
            store.store_path = row["store_path"];
            store.store_type = row["store_type"];
            stores.push_back(std::move(store));
        }
        return stores;
    }

    void ClusterController::save_station_details(const ConnInfo& ci,
                                                 const StationSetupPaths& paths,
                                                 std::vector<StationAudioStore>& new_stores,
                                                 const std::vector<long long>& deleted_store_ids)
    {
        auto& db = DbConnections::instance().get(ci);

        PgTransaction tx(db);   // rolls back on any exception below

        if (paths.setup_id > 0) {
            db.exec("UPDATE rave_setup SET audio_path = $1, comm_audio_path = $2 WHERE id = $3",
                    {paths.audio_path, paths.comm_audio_path, std::to_string(paths.setup_id)});
        } else if (!paths.audio_path.empty() || !paths.comm_audio_path.empty()) {
            throw PostgresException("SAVE",
                    "The station database has no rave_setup record, so the audio paths cannot be saved.");
        }

        for (long long id : deleted_store_ids)
            db.exec("DELETE FROM rave_audiostore WHERE id = $1", {std::to_string(id)});

        for (auto& store : new_stores)
            store.id = db.insert_returning_id(
                "INSERT INTO rave_audiostore (store_name, store_path, store_type) "
                "VALUES ($1, $2, $3) RETURNING id",
                {store.store_name, store.store_path, store.store_type});

        tx.commit();
    }

    bool ClusterController::cluster_server_authentication()
    {

    auto app_auth = std::make_unique<Authentication>();

     ConnInfo ci = app_auth->cluster_server_conninfo();

    try{

        app_auth->connect_to_cluster_server(ci.username, ci.password);

        return true;
        }catch(DatabaseException& de){
        std::cout << de.errorMessage();
        return false;
       }
    }

    ConnInfo ClusterController::get_server_conn_info(const ClusterManager::Server& server)
    {
        ConnInfo ci;
        ci.username = server.db_admin()->value();
        try {
            ci.password = Secrets::decrypt(server.db_admin_password()->value());
        } catch (Secrets::SecretError& se) {
            // Callers already handle DatabaseException per server.
            throw PostgresException("KEY", std::format("Server `{}`: {}",
                                                       server.server_name()->value(), se.what()));
        }
        ci.host = server.server_ip()->value();
        ci.port = server.port_no()->value();

        return ci;
    }

    bool ClusterController::grant_user_table_access(std::string username)
    {
        std::string sql = std::format("Select id, username, station_id from rave_useraccess where username = '{}'", username);

        EntityDataModel edm;
        edm.readRaw(sql);

        auto provider = edm.getDBManager()->provider();
        if (provider->cacheSize() == 0)
            return false;

        provider->cache()->first();

        do{
            auto itb = provider->cache()->currentElement()->begin();
            auto ite = provider->cache()->currentElement()->end();

            for(; itb != ite; ++itb){
                std::string field = (*itb).first;
                std::string value = (*itb).second;

                if (field == "station_id")
                {
                   int s_id = std::stoi(value);

                   qDebug() << "BBBB";

                   table_access(username, s_id);

                   qDebug() << "FFFF";
                }
            }

            provider->cache()->next();
        }while(!provider->cache()->isLast());

        return true;

    }

    bool ClusterController::table_access(std::string username, int station_id)
    {
        auto stn = station(station_id);
        if (stn == nullptr)
            return false;

        std::string db_name = stn->db_name()->value();

        auto db_servers = servers(stn->cluster()->value(), "DBS");

        auto act_svrs = active_servers_by_db(std::move(db_servers), db_name);

        if (act_svrs.size() == 0)
            return false;

        for (auto& server : act_svrs)
        {
            ConnInfo ci = get_server_conn_info(*server);
            ci.db_name = db_name;

            try{
                auto& db = DbConnections::instance().get(ci);

                db.exec(grant_table_privileges_stmt(username));
                qDebug() << stoq(std::format("Table privileges granted on `{}`", describe(ci)));

                db.exec(grant_sequence_privileges_stmt(username));
                qDebug() << stoq(std::format("Sequence privileges granted on `{}`", describe(ci)));

            } catch(DatabaseException& de){
                qDebug() << "Error granting privileges: \n"
                         << stoq(de.errorMessage());
            }
        }

        return true;
    }


    bool ClusterController::grant_user_station_access(std::string username, int station_id)
    {
        auto stn = station(station_id);
        if (stn == nullptr)
            return false;

        std::string db_name = stn->db_name()->value();

        auto db_servers = servers(stn->cluster()->value(), "DBS");

        auto act_svrs = active_servers_by_db(std::move(db_servers), db_name);

        if (act_svrs.size() == 0)
            return false;

        for (auto& server : act_svrs)
        {
            ConnInfo ci = get_server_conn_info(*server);
            ci.db_name = db_name;

            // Station database connection of its own. Previously
            // Authentication::connect_to_station() reused the framework's
            // existing connection, so these statements ran on the cluster
            // database instead of the station database.
            PgConnection* db = nullptr;
            try{
                db = &DbConnections::instance().get(ci);
            } catch(DatabaseException& de){
                qDebug() << "Cannot connect to station database: \n"
                         << stoq(de.errorMessage());
                continue;
            }

            auto user = std::make_unique<SECURITY::User>();

            user->set_role_name(username);
            user->set_rol_password("abc123");

            // TODO: Build a better abstraction for making create statements
            std::string create_stmt = user->make_create_user_stmt();

            qDebug() << "<< Creating user in station... >>";

            try{
                db->exec(create_stmt);
                qDebug() << stoq(std::format("User created on `{}`", describe(ci)));
            } catch(DatabaseException& de){
                qDebug() << "Error creating user: \n"
                         << stoq(de.errorMessage());
            }

            qDebug() << "<< Granting privileges to sequences... >>";

            try{
                db->exec(grant_sequence_privileges_stmt(username));
                qDebug() << stoq(std::format("Sequence privileges granted to user `{}`", username));
            }catch(DatabaseException& de){
                qDebug() << "Error granting sequence privileges: \n"
                         << stoq(de.errorMessage());
            }

            qDebug() << "<< Granting privileges to database tables... >>";

            try{
                db->exec(grant_table_privileges_stmt(username));
                qDebug() << stoq(std::format("Table privileges granted to user `{}`", username));
            } catch (DatabaseException& de) {
                qDebug() << "Error granting privileges: \n"
                         << stoq(de.errorMessage());
            }
        }

        return true;
    }


    ClusterServers ClusterController::active_servers_by_db(ClusterServers servers, std::string db_name)
    {
        ClusterServers active_svrs;

        for(auto& server : servers)
        {
            try{
                ConnInfo ci = get_server_conn_info(*server);
                ci.db_name = db_name;
                DbConnections::test_connection(ci);   // closes the test connection
                active_svrs.push_back(std::move(server));
            } catch(DatabaseException&) {
                qDebug() << "active_servers_by_db:: Server *NOT* available";
            }
        }

        return active_svrs;
    }

    std::unique_ptr<ClusterManager::Station> ClusterController::station(int station_id)
    {
        EntityDataModel edm(std::make_unique<ClusterManager::Station>());
        ClusterManager::Station st;
        auto station_filter = std::make_tuple("id", "=", station_id);

        std::string filter = edm.prepareFilter(station_filter);

        edm.search(filter);

        if (edm.modelEntities().size() == 0)
            return nullptr;

        auto const& [name, entity] =  edm.modelEntities()[0];

        auto stptr = dynamic_cast<ClusterManager::Station*>(entity.get());
        auto station = std::make_unique<ClusterManager::Station>();

        *station = *stptr;

        return std::move(station);

    }

    void ClusterController::fetch_table_sequences(EntityDataModel& edm,
                                                            std::vector<std::string>& tseq)
    {
       std::stringstream sql;
       sql << "SELECT sequence_name FROM information_schema.sequences "
           << " WHERE sequence_name ~* 'rave_'; ";

       edm.readRaw(sql.str());

       if (edm.getDBManager()->provider()->cacheSize() == 0)
           return;

       auto cache = edm.getDBManager()->provider()->cache();
       cache->first();
       do{
           auto elem = cache->currentElement();

           auto it = elem->begin();
           tseq.push_back((*it).second);

           cache->next();

       }while(!cache->isLast());

    }

    bool ClusterController::create_user(SECURITY::User* user)
    {
       EntityDataModel edm;
       std::string create_stmt = user->make_create_user_stmt();
       edm.executeRawSQL(create_stmt);
       return true;
    }

    std::string ClusterController::grant_table_privileges_stmt(std::string username)
    {
       std::stringstream sql;

       sql << "DO $$ "
           << "DECLARE tab_name text; "
           << "BEGIN "
           << " FOR tab_name IN ( SELECT table_name FROM information_schema.tables WHERE table_name ~* 'rave_') "
           << "LOOP";

       std::string exec = std::format(" EXECUTE 'GRANT ALL ON TABLE public.'||tab_name||' TO {} ';", username);

       sql << exec
           << " END LOOP;"
           << " END $$;";

       return sql.str();

    }

    std::string ClusterController::grant_table_privileges_stmt_v2(EntityDataModel& cluster_edm, const std::string username)
    {
        std::stringstream sql;
        sql  << " SELECT table_name FROM information_schema.tables WHERE table_name ~* 'rave_' ";
        EntityDataModel edm;

        std::string grant_stmts{""};

        cluster_edm.readRaw(sql.str());
        if (cluster_edm.getDBManager()->provider()->cacheSize() == 0)
            return grant_stmts;

        auto cache = cluster_edm.getDBManager()->provider()->cache();
        cache->first();
        do{
            auto elem = cache->currentElement();
            auto it = elem->begin();
            std::string table_name = (*it).second;

            std::string grant_stmt = std::format("GRANT ALL ON TABLE public.{} TO {};", table_name, username);

            grant_stmts += grant_stmt;

            cache->next();
        } while(!cache->isLast());

        return grant_stmts;

    }

    std::string ClusterController::grant_sequence_privileges_stmt(std::string username)
    {
       std::stringstream sql;

       sql << "DO $$ "
           << "DECLARE seq_name text; "
           << "BEGIN "
           << " FOR seq_name IN ( SELECT sequence_name FROM information_schema.sequences WHERE sequence_name ~* 'rave_') "
           << "LOOP";

       std::string exec = std::format(" EXECUTE 'GRANT ALL ON sequence public.'||seq_name||' TO {} ';", username);

       sql << exec
           << " END LOOP;"
           << " END $$;";

       return sql.str();

    }

    void ClusterController::flag_password_for_reset(std::string username)
    {
        // Runs as the cluster admin account on a separate connection, so the
        // logged-in user's cluster connection is not replaced.
        Authentication auth;
        ConnInfo ci = auth.cluster_server_conninfo();

        try {
            auto& db = DbConnections::instance().get(ci);

            int updated = db.exec("UPDATE rave_userconfig SET reset_password = 1 WHERE username = $1",
                                  {username});
            if (updated == 0)
                db.exec("INSERT INTO rave_userconfig (username, reset_password) VALUES ($1, 1)",
                        {username});
        } catch (DatabaseException& de) {
            qDebug() << "flag_password_for_reset:" << stoq(de.errorMessage());
        }
    }

    void ClusterController::alter_cluster_user(std::string username, std::string password)
    {
        std::string alter_stmt = std::format("Alter user {} with password '{}' valid until '{}'",
                                             username,
                                             password,
                                             "infinity");

       EntityDataModel edm;
       edm.executeRawSQL(alter_stmt);

    }

    std::vector<int> ClusterController::stations_attached_to_user(std::string username)
    {
        std::vector<int> station_ids;

        auto edm = std::make_unique<EntityDataModel>(
            std::make_shared<ClusterManager::UserAccess>());

        ClusterManager::UserAccess ua;
        auto user_filter = std::make_tuple(ua.username()->dbColumnName(),
                           "=", std::format("'{}'",username));

        std::string filter = edm->prepareFilter(user_filter);
        edm->search(filter);

        if (edm->getDBManager()->provider()->cacheSize() == 0)
            return station_ids;

        auto cache = edm->getDBManager()->provider()->cache();
        cache->first();

        do{
            auto it_begin = cache->currentElement()->begin();
            auto it_end = cache->currentElement()->end();

            for(; it_begin != it_end; ++it_begin){
                std::string field_name = (*it_begin).first;
                std::string field_value = (*it_begin).second;

                if (field_name == "station_id") {
                    int s_id = std::stoi(field_value);
                    station_ids.push_back(s_id);
                }
        }

        cache->next();

        } while(!cache->isLast());

        return station_ids;

    }





    /* ---- Server admin passwords (rave_server.db_admin_password) ---- */

    ServerPasswordStatus ClusterController::server_password_status()
    {
        ServerPasswordStatus status;

        EntityDataModel edm;   // cluster database
        edm.readRaw("SELECT id, db_admin_password FROM rave_server "
                    "WHERE db_admin_password IS NOT NULL AND db_admin_password <> ''");

        auto provider = edm.getDBManager()->provider();
        if (provider->cacheSize() == 0)
            return status;

        provider->cache()->first();
        do {
            auto const& row = *provider->cache()->currentElement();
            auto it = row.find("db_admin_password");
            if (it != row.end()) {
                const std::string& stored = it->second;
                if (Secrets::is_encrypted(stored)) {
                    auto close = stored.find('}');
                    status.key_ids.insert(stored.substr(5, close - 5));
                } else if (!stored.empty()) {
                    ++status.legacy_count;
                }
            }
            provider->cache()->next();
        } while (!provider->cache()->isLast());

        return status;
    }

    int ClusterController::migrate_server_passwords()
    {
        // Never start a second key when rows already use another one.
        auto status = server_password_status();
        if (!status.key_ids.empty()) {
            std::string local_id = Secrets::KeyStore::instance().key_id();
            if (local_id.empty() || status.key_ids.count(local_id) == 0)
                throw Secrets::MissingKeyError(
                    "Some server passwords are already encrypted with a key this PC does not have. "
                    "Import that key before migrating.");
        }

        std::vector<std::pair<int, std::string>> legacy_rows;
        {
            EntityDataModel edm;
            edm.readRaw("SELECT id, db_admin_password FROM rave_server "
                        "WHERE db_admin_password IS NOT NULL AND db_admin_password <> '' "
                        "AND db_admin_password NOT LIKE '{cm2:%'");

            auto provider = edm.getDBManager()->provider();
            if (provider->cacheSize() == 0)
                return 0;

            provider->cache()->first();
            do {
                auto const& row = *provider->cache()->currentElement();
                legacy_rows.emplace_back(std::stoi(row.at("id")), row.at("db_admin_password"));
                provider->cache()->next();
            } while (!provider->cache()->isLast());
        }

        // Re-encrypt everything first, then write all rows in one statement
        // batch: executeRawSQL wraps it in BEGIN/COMMIT, so either every row
        // is migrated or none is. The new values are "{cm2:<hex>}<base64>"
        // and the ids are integers, so nothing here needs quoting.
        std::string sql;
        for (auto& [id, stored] : legacy_rows) {
            std::string plain = Secrets::decrypt(stored);   // legacy shift
            std::string encrypted = Secrets::encrypt(plain);
            Secrets::detail::wipe(plain);
            sql += std::format("UPDATE rave_server SET db_admin_password = '{}' WHERE id = {};",
                               encrypted, id);
        }

        EntityDataModel edm;
        edm.executeRawSQL(sql);

        return static_cast<int>(legacy_rows.size());
    }

}
