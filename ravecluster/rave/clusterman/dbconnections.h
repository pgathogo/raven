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
