#include <tuple>
#include <format>

#include "clustercontroller.h"
#include "station.h"
#include "server.h"
#include "useraccess.h"

#include "../framework/choicefield.h"
#include "../framework/ravenexception.h"
#include "../framework/ravensetup.h"
#include "../framework/audio_store.h"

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

            for (; itb != ite; ++itb)
            {
                std::string field = (*itb).first;
                std::string value = (*itb).second;

                if (value.empty())
                    break;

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
                   server->set_db_admin_password(decrypt_str(value));
                }
            }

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
            // TODO: Wrap connection test with authentication procedure
            Authentication::test_connection(ci);
            Authentication auth(ci);
            EntityDataModel edm(auth);
            edm.executeRawSQL(sql);
        }catch(DatabaseException& de){
            std::cout << de.errorMessage() << '\n';
        }

    }

    std::shared_ptr<ClusterManager::Server> ClusterController::get_server_from_station(ClusterManager::Station* station)
    {
        // Get connection info for station_id
        Authentication cluster_auth;
        EntityDataModel edm(std::make_shared<ClusterManager::Server>(), cluster_auth);

        auto cluster_filter = std::make_tuple("cluster_id", "=", station->cluster()->value());
        auto svrtype_filter = std::make_tuple("server_type", "=", "'DBS'");
        std::string filter = edm.prepareFilter(cluster_filter, svrtype_filter);

        edm.search(filter);
        if (edm.modelEntities().size() == 0)
            return nullptr;

        auto const& [name, entity] =  edm.modelEntities()[0];
        auto server = dynamic_pointer_cast<ClusterManager::Server>(entity);

        return server;

    }

    std::shared_ptr<RavenSetup> ClusterController::fetch_setup_for_station(ClusterManager::Station* station)
    {
        auto server = get_server_from_station(station);
        ConnInfo ci = get_server_conn_info(server);
        ci.db_name = station->db_name()->value(); // TODO:: How to include 'db_name' when making conninfo above

        std::shared_ptr<RavenSetup> setup = std::make_shared<RavenSetup>();

        try {
            Authentication auth(ci);
            EntityDataModel setup_edm(std::make_shared<RavenSetup>(), auth);
            setup_edm.all();

             if (setup_edm.modelEntities().size() == 0)
                return nullptr;

            auto const& [setup_name, setup_entity] = setup_edm.modelEntities()[0];

            auto client_setup = dynamic_pointer_cast<RavenSetup>(setup_entity);

            setup->set_audio_folder(client_setup->audio_folder()->value());
            setup->set_comm_audio_folder(client_setup->comm_audio_folder()->value());
        } catch (DatabaseException& de) {
            std::cout << de.errorMessage() << '\n';
        }

        return setup;

    }

    std::vector<std::shared_ptr<AudioStore>> ClusterController::fetch_audio_stores(ClusterManager::Station* station)
    {
        auto server = get_server_from_station(station);
        ConnInfo ci = get_server_conn_info(server);
        ci.db_name = station->db_name()->value(); // TODO:: How to include 'db_name' when making conninfo above

        std::vector<std::shared_ptr<AudioStore>> audio_stores;

        Authentication auth(ci);
        EntityDataModel audio_store_edm(std::make_shared<AudioStore>(), auth);

        try {
            audio_store_edm.all();
        } catch (DatabaseException& de) {
            std::cout << de.errorMessage() << '\n';
        }

        for (auto const& [name, entity] : audio_store_edm.modelEntities()) {
            auto audio_store = dynamic_pointer_cast<AudioStore>(entity);

            audio_stores.push_back(audio_store);

        }

        return audio_stores;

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

    ConnInfo ClusterController::get_server_conn_info(std::shared_ptr<ClusterManager::Server> server)
    {
        ConnInfo ci;
        ci.username = server->db_admin()->value();
        ci.password = decrypt_str(server->db_admin_password()->value());
        ci.host = server->server_ip()->value();
        ci.port = server->port_no()->value();

        return ci;
    }

    bool ClusterController::save_station_setup(ClusterManager::Station* station)
    {
        auto server = get_server_from_station(station);

        qDebug() << "Server Name: "  << server->server_name()->to_qstring();
        qDebug() << "IP Address : "  << server->server_ip()->to_qstring();
        qDebug() << "Port       : "  << server->port_no()->value();



        ConnInfo ci = get_server_conn_info(server);
        ci.db_name = station->db_name()->value();

        Authentication auth(ci);

        std::string sql = std::format("UPDATE rave_setup set audio_path = '{}', comm_audio_path = '{}'",
                                      station->audio_folder()->value(),
                                      station->comm_audio_folder()->value());
        EntityDataModel setup_edm(std::make_shared<RavenSetup>(), auth);

        try {
            setup_edm.executeRawSQL(sql);
        }catch(DatabaseException& de){
            std::cout << de.errorMessage() << '\n';
            return false;
        }

        return true;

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

        qDebug() << "Station ID: "<< station_id;

        auto stn = station(station_id);

        std::string db_name = stn->db_name()->value();

        auto db_servers = servers(stn->cluster()->value(), "DBS");

        auto act_svrs = active_servers_by_db(std::move(db_servers), db_name);


        if (act_svrs.size() == 0)
            return false;

        for (auto& server : act_svrs)
        {
            ConnInfo ci;
            ci.db_name = db_name;
            ci.host = server->server_ip()->value();
            ci.port = server->port_no()->value();
            ci.username = server->db_admin()->value();
            ci.password = decrypt_str(server->db_admin_password()->value());

            // TODO:: Add logging
            std::cout << "DB Name: "<< ci.db_name << '\n';
            std::cout << "Host: "<< ci.host << '\n';
            std::cout << "Port: "<< ci.port << '\n';
            std::cout << "Username: "<< ci.username << '\n';
            std::cout << "Password: "<< ci.password << '\n';

            Authentication auth(ci);
            EntityDataModel grant_edm(auth);


            std::string grant_table_stmt = grant_table_privileges_stmt(username);
            try{
                grant_edm.executeRawSQL(grant_table_stmt);
                std::string msg = std::format("Table privileges granted on host `{}`", ci.host);
                std::cout<< msg << '\n';
            } catch(DatabaseException& de){
                qDebug() << "Error creating user: \n"
                         << stoq(de.errorMessage());
            }


            std::string grant_seq_stmt = grant_sequence_privileges_stmt(username);
            try{
                grant_edm.executeRawSQL(grant_seq_stmt);
                std::string msg = std::format("Sequence privileges granted on host `{}`", ci.host);
                std::cout<< msg << '\n';
            } catch(DatabaseException& de){
                qDebug() << "Error creating user: \n"
                         << stoq(de.errorMessage());
            }


        }

    }


    bool ClusterController::grant_user_station_access(std::string username, int station_id)
    {
        auto stn = station(station_id);

        std::string db_name = stn->db_name()->value();

        auto db_servers = servers(stn->cluster()->value(), "DBS");

        auto act_svrs = active_servers_by_db(std::move(db_servers), db_name);

        if (act_svrs.size() == 0)
            return false;

        for (auto& server : act_svrs)
        {
            ConnInfo ci;
            ci.db_name = db_name;
            ci.host = server->server_ip()->value();
            ci.port = server->port_no()->value();
            ci.username = server->db_admin()->value();
            ci.password = decrypt_str(server->db_admin_password()->value());

            // TODO:: Add logging
            std::cout << "DB Name: "<< ci.db_name << '\n';
            std::cout << "Host: "<< ci.host << '\n';
            std::cout << "Port: "<< ci.port << '\n';
            std::cout << "Username: "<< ci.username << '\n';
            std::cout << "Password: "<< ci.password << '\n';

            Authentication auth(ci);
            auth.connect_to_station(ci);


            //break;

            //EntityDataModel edm(auth);


            auto user = std::make_unique<SECURITY::User>();

            user->set_role_name(username);
            user->set_rol_password("abc123");

            // TODO: Build a better abstraction for making create statements
            /* --------------------------------------------------------- */

            //EntityDataModel user_edm(auth);
            std::string create_stmt = user->make_create_user_stmt();
            std::cout << create_stmt << '\n';

            qDebug() << "<< Creating user in station... >>";

            try{
                //user_edm.executeRawSQL(create_stmt);
                auth.dbManager()->executeRawSQL(create_stmt);
                std::string msg = std::format("User created in the station `{}`", ci.host);
                qDebug() << stoq(msg);
            } catch(DatabaseException& de){
                qDebug() << "Error creating user: \n"
                         << stoq(de.errorMessage());
            }
              //  -- Sequence privileges ---

            qDebug() << "<< Granting privileges to sequences... >>";

            //EntityDataModel seq_edm(auth);
            std::string seq_priv = grant_sequence_privileges_stmt(username);
            try{
                auth.dbManager()->executeRawSQL(seq_priv);
                std::string seq_msg = std::format("Sequence privileges granted to user `{}`", username);
                qDebug() << stoq(seq_msg);
            }catch(DatabaseException& de){
                qDebug() << "Error granting sequence privileges: \n"
                         << stoq(de.errorMessage());
            }

            qDebug() << "<< Granting privileges to database tables... >>";

              // Grant table privileges
            //EntityDataModel tab_edm(auth);

            std::string user_priv = grant_table_privileges_stmt(username);

            try{
                auth.dbManager()->executeRawSQL(user_priv);
                std::string priv_msg = std::format("Table privileges granted to user `{}`", username);

                qDebug() << stoq(priv_msg);

            } catch (DatabaseException& de) {
                qDebug() << "Error granting privileges: \n"
                         << stoq(de.errorMessage());
            }

            /* ---------------------------------------------------------- */

        }
    }


    ClusterServers ClusterController::active_servers_by_db(ClusterServers servers, std::string db_name)
    {
        ClusterServers active_svrs;

        ConnInfo ci;

        for(auto& server : servers)
        {
            ci.db_name = db_name;
            ci.host = server->server_ip()->value();
            ci.port = server->port_no()->value();
            ci.username = server->db_admin()->value();
            ci.password = decrypt_str(server->db_admin_password()->value());

            try{
                Authentication::test_connection(ci);
                active_svrs.push_back(std::move(server));
            } catch(PostgresException& pa) {
                qDebug() << "active_servers_by_db:: Server *NOT* available";
            }
        }

        return std::move(active_svrs);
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
        Authentication auth1;
        ConnInfo ci = auth1.cluster_server_conninfo();
        ci.username = "postgres";

        std::cout<< "^^" << '\n';
        std::cout << ci;
        std::cout<< "^^" << '\n';

        try {
            Authentication::test_connection(ci);
            Authentication auth(ci);
            EntityDataModel sel_edm(auth);

            std::string sql = std::format("Select * from rave_userconfig where username = '{}'", username);
            int count = sel_edm.readRaw(sql);

            if (count > 0){
               std::string upd_sql = std::format("Update rave_userconfig set reset_password = 1 where username = '{}' ", username);
               EntityDataModel upd_edm;
               upd_edm.executeRawSQL(upd_sql);
            } else {
               std::string ins_sql = std::format("Insert into rave_userconfig (username, reset_password) Values ('{}', 1)", username);
               EntityDataModel ins_edm;
               ins_edm.executeRawSQL(ins_sql);
            }
        } catch (DatabaseException& de) {
            std::cout << de.errorMessage() << '\n';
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




}
