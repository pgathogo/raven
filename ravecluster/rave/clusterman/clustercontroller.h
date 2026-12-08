#ifndef CLUSTERMANAGER_H
#define CLUSTERMANAGER_H

#include <vector>
#include <memory>
#include <string>

#include "../security/structs.h"
#include "../framework/entitydatamodel.h"

namespace SECURITY{
class User;
}

class RavenSetup;
class AudioStore;

namespace ClusterManager {

struct Setup {
    QString audio_lib_path;
    QString comm_audio_lib_path;
};

class Server;

using ClusterId = int;
using ServerType = std::string;
using ClusterServers = std::vector<std::shared_ptr<ClusterManager::Server>>;

class Station;
class Server;

    class ClusterController
    {
    public:
        ClusterController();

        // Return list of stations for a given cluster
        std::vector<std::shared_ptr<ClusterManager::Station>> stations(ClusterId);
        bool grant_access(std::string);
        bool alter_password(std::string, std::string);
        void remove_password_reset_flag(std::string);

        std::vector<std::shared_ptr<ClusterManager::Server>> servers(ClusterId, std::string server_type="");

        bool grant_user_station_access(std::string, int);

        bool grant_user_table_access(std::string);
        bool table_access(std::string, int);

        std::unique_ptr<ClusterManager::Station> station(int);
        ClusterServers active_servers_by_db(ClusterServers, std::string);
        bool create_user(SECURITY::User*);
        std::string grant_table_privileges_stmt(std::string);
        std::string grant_table_privileges_stmt_v2(EntityDataModel&, const std::string);
        std::string grant_sequence_privileges_stmt(std::string);
        void flag_password_for_reset(std::string);
        void alter_cluster_user(std::string, std::string);
        void alter_password_cluster_server(std::string, std::string);
        std::vector<int> stations_attached_to_user(std::string);

        std::shared_ptr<RavenSetup> fetch_setup_for_station(ClusterManager::Station*);
        std::vector<std::shared_ptr<AudioStore>> fetch_audio_stores(ClusterManager::Station*);

        bool save_station_setup(ClusterManager::Station*);
        bool cluster_server_authentication();
    private:
        void fetch_table_sequences(EntityDataModel&, std::vector<std::string>&);
        void alter_user_password(const ClusterManager::Server*, const std::string,
                                 const std::string);
        std::shared_ptr<ClusterManager::Server> get_server_from_station(ClusterManager::Station*);
        ConnInfo get_server_conn_info(std::shared_ptr<ClusterManager::Server>);

    };

}

#endif // CLUSTERMANAGER_H
