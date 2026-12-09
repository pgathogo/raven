#ifndef CLUSTERMANAGER_H
#define CLUSTERMANAGER_H

#include <vector>
#include <memory>
#include <string>
#include <set>

#include "../security/structs.h"
#include "../framework/entitydatamodel.h"

namespace SECURITY{
class User;
}

namespace ClusterManager {

// Audio paths held in the station database's rave_setup table.
struct StationSetupPaths {
    long long setup_id{-1};
    std::string audio_path;
    std::string comm_audio_path;
};

// Which encryption the rows of rave_server.db_admin_password use.
struct ServerPasswordStatus {
    int legacy_count{0};               // old character-shift values
    std::set<std::string> key_ids;     // ids of the keys used by new values
};

// One row of the station database's rave_audiostore table.
struct StationAudioStore {
    long long id{0};          // 0 = not saved yet
    std::string store_name;
    std::string store_path;
    std::string store_type;   // SONG, COMM, JING, DROP, NBITE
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

        // ---- Station database (setup + audio stores) ----
        // Resolves the connection details of a station's database: the
        // first reachable DB server ('DBS') in the station's cluster, using
        // that server's admin account. Throws PostgresException when no DB
        // server is configured or none can be reached.
        ConnInfo station_conn_info(const ClusterManager::Station&);

        // Throw PostgresException if the station database cannot be used.
        StationSetupPaths fetch_station_setup(const ConnInfo&);
        std::vector<StationAudioStore> fetch_station_audio_stores(const ConnInfo&);

        // Saves audio paths, inserts new stores and deletes removed stores
        // in one transaction on the station database. New stores get their
        // id filled in. Throws PostgresException on failure (nothing saved).
        void save_station_details(const ConnInfo&,
                                  const StationSetupPaths&,
                                  std::vector<StationAudioStore>& new_stores,
                                  const std::vector<long long>& deleted_store_ids);

        // ---- Server admin passwords ----
        ServerPasswordStatus server_password_status();
        // Re-encrypts every old character-shift password in rave_server with
        // the AES key on this PC (creating the key if needed), in one
        // transaction. Returns the number of rows migrated.
        int migrate_server_passwords();

        bool cluster_server_authentication();
    private:
        void fetch_table_sequences(EntityDataModel&, std::vector<std::string>&);
        void alter_user_password(const ClusterManager::Server*, const std::string,
                                 const std::string);
        ConnInfo get_server_conn_info(const ClusterManager::Server&);

    };

}

#endif // CLUSTERMANAGER_H
