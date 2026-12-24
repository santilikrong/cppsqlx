/*
MIT License

Copyright (c) 2025 Y-HRAH KRONG Santili

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

#include "cppsqlx/connection.hpp"
#include "cppsqlx/physicalconnection.hpp"
#include "cppsqlx/statement.hpp"
#include "odbc_helpers.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <libpq-fe.h>
#include <sql.h>
#include <sqlext.h>
#include <utility>

namespace cppsqlx {

namespace {

std::string toLower(std::string_view sv)
{
    std::string res(sv);
    std::transform(res.begin(), res.end(), res.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return res;
}

std::string trim(std::string_view sv)
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
    {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
    {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

std::optional<sslmode> parseSslMode(std::string_view val) noexcept
{
    if (val == ssl_constants::DISABLE)     return sslmode::DISABLE;
    if (val == ssl_constants::ALLOW)       return sslmode::ALLOW;
    if (val == ssl_constants::PREFER)      return sslmode::PREFER;
    if (val == ssl_constants::REQUIRE)     return sslmode::REQUIRE;
    if (val == ssl_constants::VERIFY_CA)   return sslmode::VERIFY_CA;
    if (val == ssl_constants::VERIFY_FULL) return sslmode::VERIFY_FULL;
    return std::nullopt;
}

std::optional<int> parseInt(std::string_view sv) noexcept
{
    int value = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
    if (ec == std::errc{} && ptr == sv.data() + sv.size())
    {
        return value;
    }
    return std::nullopt;
}

std::pair<BackendType, std::string> detectBackend(std::string rawConnStr)
{
    std::string lower = toLower(rawConnStr);
    if (lower.rfind("odbc:", 0) == 0)
    {
        return {BackendType::ODBC, rawConnStr.substr(5)};
    }
    if (lower.find("dsn=") != std::string::npos ||
        lower.find("driver=") != std::string::npos)
    {
        return {BackendType::ODBC, std::move(rawConnStr)};
    }
    return {BackendType::POSTGRESQL_LIBPQ, std::move(rawConnStr)};
}

} // namespace

struct Connection::Impl
{
    std::string connection_string_;
    BackendType backend_ = BackendType::POSTGRESQL_LIBPQ;
    DBPROVIDER provider_ = DBPROVIDER::POSTGRESQL;
    connection_info conn_info_;
    bool auto_commit_ = true;

    std::unique_ptr<PGconn, PgConnDeleter> pg_conn_{nullptr};

    SQLHENV odbc_env_ = SQL_NULL_HENV;
    SQLHDBC odbc_dbc_ = SQL_NULL_HDBC;
    bool odbc_connected_ = false;

    ~Impl()
    {
        closeOdbc();
    }

    void closeOdbc() noexcept
    {
        if (odbc_dbc_ != SQL_NULL_HDBC)
        {
            if (odbc_connected_)
            {
                SQLDisconnect(odbc_dbc_);
                odbc_connected_ = false;
            }
            SQLFreeHandle(SQL_HANDLE_DBC, odbc_dbc_);
            odbc_dbc_ = SQL_NULL_HDBC;
        }
        if (odbc_env_ != SQL_NULL_HENV)
        {
            SQLFreeHandle(SQL_HANDLE_ENV, odbc_env_);
            odbc_env_ = SQL_NULL_HENV;
        }
    }
};

void PgConnDeleter::operator()(PGconn* conn) const noexcept {
    if (conn) {
        PQfinish(conn);
    }
}

Connection::Connection(std::string connect_string)
    : impl_(std::make_unique<Impl>())
{
    auto [detectedBackend, normalized] = detectBackend(std::move(connect_string));
    impl_->backend_ = detectedBackend;
    impl_->connection_string_ = std::move(normalized);
    impl_->provider_ = (detectedBackend == BackendType::ODBC)
                           ? DBPROVIDER::GENERIC_ODBC
                           : DBPROVIDER::POSTGRESQL;
    impl_->conn_info_.backend = impl_->backend_;
    impl_->conn_info_.provider = impl_->provider_;
}

Connection::Connection(std::string connect_string, BackendType backend, DBPROVIDER provider)
    : impl_(std::make_unique<Impl>())
{
    if (backend == BackendType::ODBC && toLower(connect_string).rfind("odbc:", 0) == 0)
    {
        connect_string = connect_string.substr(5);
    }
    impl_->connection_string_ = std::move(connect_string);
    impl_->backend_ = backend;
    if (provider == DBPROVIDER::UNKNOWN)
    {
        provider = (backend == BackendType::ODBC) ? DBPROVIDER::GENERIC_ODBC : DBPROVIDER::POSTGRESQL;
    }
    impl_->provider_ = provider;
    impl_->conn_info_.backend = impl_->backend_;
    impl_->conn_info_.provider = impl_->provider_;
}

Connection::Connection(DBPROVIDER provider, std::string connect_string)
    : Connection(std::move(connect_string), BackendType::ODBC, provider)
{
}

Connection::Connection(const PhysicalConnection& physicalConfig)
    : impl_(std::make_unique<Impl>())
{
    impl_->backend_ = physicalConfig.backendType();
    impl_->provider_ = physicalConfig.provider_;
    impl_->connection_string_ = physicalConfig.toConnectionString();
    impl_->conn_info_.backend = impl_->backend_;
    impl_->conn_info_.provider = impl_->provider_;
}

Connection::~Connection() = default;
Connection::Connection(Connection&&) noexcept = default;
Connection& Connection::operator=(Connection&&) noexcept = default;

std::expected<Connection, std::string> Connection::createOdbc(
    DBPROVIDER provider,
    const std::string& host,
    int port,
    const std::string& database,
    const std::string& user,
    const std::string& password,
    const std::string& schema,
    bool useDynamicDsn)
{
    auto dm = DriverManager::getInstance();
    int effectivePort = port > 0 ? port : defaultPortForProvider(provider);
    if (useDynamicDsn)
    {
        auto dsnRes = dm->addDSN(provider, host, effectivePort, database, schema, user, password);
        if (!dsnRes)
        {
            return std::unexpected(dsnRes.error());
        }
        std::string connStr = dm->buildOdbcConnectionString(
            provider, host, effectivePort, database, user, password, schema, *dsnRes);
        return Connection(std::move(connStr), BackendType::ODBC, provider);
    }

    std::string connStr = dm->buildOdbcConnectionString(
        provider, host, effectivePort, database, user, password, schema);
    return Connection(std::move(connStr), BackendType::ODBC, provider);
}

Connection& Connection::setAutoCommit(bool enable) noexcept
{
    impl_->auto_commit_ = enable;
    if (impl_->backend_ == BackendType::ODBC && impl_->odbc_dbc_ != SQL_NULL_HDBC && impl_->odbc_connected_)
    {
        SQLULEN val = enable ? SQL_AUTOCOMMIT_ON : SQL_AUTOCOMMIT_OFF;
        SQLSetConnectAttr(impl_->odbc_dbc_, SQL_ATTR_AUTOCOMMIT, reinterpret_cast<SQLPOINTER>(val), 0);
    }
    return *this;
}

Connection& Connection::setBackend(BackendType backend) noexcept
{
    impl_->backend_ = backend;
    impl_->conn_info_.backend = backend;
    return *this;
}

Connection& Connection::setProvider(DBPROVIDER provider) noexcept
{
    impl_->provider_ = provider;
    impl_->conn_info_.provider = provider;
    return *this;
}

std::expected<void, std::string> Connection::connect()
{
    if (isConnected()) {
        return {};
    }

    (void)parseConnectionString();

    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ)
    {
        PGconn* rawConn = PQconnectdb(impl_->connection_string_.c_str());
        if (PQstatus(rawConn) != CONNECTION_OK) {
            std::string err = rawConn ? PQerrorMessage(rawConn) : "PQconnectdb returned null";
            if (rawConn) {
                PQfinish(rawConn);
            }
            return std::unexpected(err);
        }

        impl_->pg_conn_.reset(rawConn);

        if (!impl_->auto_commit_) {
            auto stmt = createStatement();
            if (stmt) {
                auto res = stmt->execute("BEGIN;");
                if (!res) {
                    return std::unexpected("Failed to initialize transaction block: " + res.error());
                }
            }
        }
        return {};
    }

    // --- BackendType::ODBC ---
    impl_->closeOdbc();

    SQLRETURN rc = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &impl_->odbc_env_);
    if (!SQL_SUCCEEDED(rc))
    {
        impl_->closeOdbc();
        return std::unexpected("Failed to allocate ODBC environment handle");
    }

    rc = SQLSetEnvAttr(impl_->odbc_env_, SQL_ATTR_ODBC_VERSION,
                       reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3), 0);
    if (!SQL_SUCCEEDED(rc))
    {
        std::string err = detail::getOdbcError(SQL_HANDLE_ENV, impl_->odbc_env_);
        impl_->closeOdbc();
        return std::unexpected("Failed to set ODBC3 version: " + err);
    }

    rc = SQLAllocHandle(SQL_HANDLE_DBC, impl_->odbc_env_, &impl_->odbc_dbc_);
    if (!SQL_SUCCEEDED(rc))
    {
        std::string err = detail::getOdbcError(SQL_HANDLE_ENV, impl_->odbc_env_);
        impl_->closeOdbc();
        return std::unexpected("Failed to allocate ODBC connection handle: " + err);
    }

    if (impl_->conn_info_.connect_timeout)
    {
        SQLULEN timeout = static_cast<SQLULEN>(*impl_->conn_info_.connect_timeout);
        SQLSetConnectAttr(impl_->odbc_dbc_, SQL_ATTR_LOGIN_TIMEOUT,
                          reinterpret_cast<SQLPOINTER>(timeout), 0);
    }

    SQLULEN autoCommitAttr = impl_->auto_commit_ ? SQL_AUTOCOMMIT_ON : SQL_AUTOCOMMIT_OFF;
    SQLSetConnectAttr(impl_->odbc_dbc_, SQL_ATTR_AUTOCOMMIT,
                      reinterpret_cast<SQLPOINTER>(autoCommitAttr), 0);

    SQLCHAR outConnStr[2048] = {};
    SQLSMALLINT outConnStrLen = 0;
    rc = SQLDriverConnect(
        impl_->odbc_dbc_,
        nullptr,
        reinterpret_cast<SQLCHAR*>(const_cast<char*>(impl_->connection_string_.c_str())),
        SQL_NTS,
        outConnStr,
        sizeof(outConnStr),
        &outConnStrLen,
        SQL_DRIVER_NOPROMPT);

    if (!SQL_SUCCEEDED(rc))
    {
        std::string err = detail::getOdbcError(SQL_HANDLE_DBC, impl_->odbc_dbc_);
        impl_->closeOdbc();
        return std::unexpected("ODBC SQLDriverConnect failed: " + err);
    }

    impl_->odbc_connected_ = true;
    return {};
}

std::expected<void, std::string> Connection::close()
{
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ)
    {
        impl_->pg_conn_.reset();
    }
    else
    {
        impl_->closeOdbc();
    }
    impl_->conn_info_.is_valid = false;
    return {};
}

std::expected<void, std::string> Connection::commit()
{
    if (!isConnected())
    {
        return std::unexpected("Cannot commit: connection is not active.");
    }

    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ)
    {
        auto stmt = createStatement();
        return stmt ? stmt->executeUpdate("COMMIT;")
                    : std::unexpected("Failed to create statement for COMMIT");
    }

    SQLRETURN rc = SQLEndTran(SQL_HANDLE_DBC, impl_->odbc_dbc_, SQL_COMMIT);
    if (!SQL_SUCCEEDED(rc))
    {
        return std::unexpected("ODBC commit failed: " + detail::getOdbcError(SQL_HANDLE_DBC, impl_->odbc_dbc_));
    }
    return {};
}

std::expected<void, std::string> Connection::rollback()
{
    if (!isConnected())
    {
        return std::unexpected("Cannot rollback: connection is not active.");
    }

    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ)
    {
        auto stmt = createStatement();
        return stmt ? stmt->executeUpdate("ROLLBACK;")
                    : std::unexpected("Failed to create statement for ROLLBACK");
    }

    SQLRETURN rc = SQLEndTran(SQL_HANDLE_DBC, impl_->odbc_dbc_, SQL_ROLLBACK);
    if (!SQL_SUCCEEDED(rc))
    {
        return std::unexpected("ODBC rollback failed: " + detail::getOdbcError(SQL_HANDLE_DBC, impl_->odbc_dbc_));
    }
    return {};
}

std::expected<void, std::string> Connection::parseConnectionString()
{
    connection_info info;
    info.backend = impl_->backend_;
    info.provider = impl_->provider_;

    if (impl_->connection_string_.empty())
    {
        impl_->conn_info_ = std::move(info);
        return std::unexpected("Connection string is empty");
    }

    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ)
    {
        char* errmsg = nullptr;
        PQconninfoOption* opts = PQconninfoParse(impl_->connection_string_.c_str(), &errmsg);
        if (!opts)
        {
            std::string err = errmsg ? errmsg : "Failed to parse PostgreSQL connection string";
            if (errmsg) PQfreemem(errmsg);
            impl_->conn_info_ = std::move(info);
            return std::unexpected(err);
        }

        for (PQconninfoOption* opt = opts; opt && opt->keyword; ++opt)
        {
            if (!opt->val) continue;
            std::string_view kw(opt->keyword);
            std::string val(opt->val);

            if (kw == "user")                      info.user = val;
            else if (kw == "password")             info.password = val;
            else if (kw == "host")                 info.host = val;
            else if (kw == "hostaddr")             info.hostaddr = val;
            else if (kw == "port")                 info.port = parseInt(val);
            else if (kw == "dbname")               info.dbname = val;
            else if (kw == "connect_timeout")      info.connect_timeout = parseInt(val);
            else if (kw == "application_name")     info.application_name = val;
            else if (kw == "keepalives")           info.keepalives = parseInt(val);
            else if (kw == "keepalives_idle")      info.keepalives_idle = parseInt(val);
            else if (kw == "keepalives_interval")  info.keepalives_interval = parseInt(val);
            else if (kw == "keepalives_count")     info.keepalives_count = parseInt(val);
            else if (kw == "tcp_user_timeout")     info.tcp_user_timeout = parseInt(val);
            else if (kw == "sslmode")              info.ssl_mode = parseSslMode(val);
            else if (kw == "sslcert")              info.sslcert = val;
            else if (kw == "sslkey")               info.sslkey = val;
            else if (kw == "sslkeylogfile")        info.sslkeylogfile = val;
            else if (kw == "sslpassword")          info.sslpassword = val;
            else if (kw == "sslcertmode")          info.sslcertmode = val;
            else if (kw == "passfile")             info.passfile = val;
        }

        PQconninfoFree(opts);
        info.is_valid = true;
        impl_->conn_info_ = std::move(info);
        return {};
    }

    const std::string& s = impl_->connection_string_;
    size_t i = 0;
    while (i < s.size())
    {
        size_t eq = s.find('=', i);
        if (eq == std::string::npos) break;

        std::string key = toLower(trim(std::string_view(s).substr(i, eq - i)));
        size_t valStart = eq + 1;
        std::string val;

        if (valStart < s.size() && s[valStart] == '{')
        {
            size_t closeBrace = s.find('}', valStart + 1);
            if (closeBrace == std::string::npos)
            {
                val = s.substr(valStart + 1);
                i = s.size();
            }
            else
            {
                val = s.substr(valStart + 1, closeBrace - valStart - 1);
                size_t semi = s.find(';', closeBrace + 1);
                i = (semi == std::string::npos) ? s.size() : semi + 1;
            }
        }
        else
        {
            size_t semi = s.find(';', valStart);
            if (semi == std::string::npos)
            {
                val = trim(std::string_view(s).substr(valStart));
                i = s.size();
            }
            else
            {
                val = trim(std::string_view(s).substr(valStart, semi - valStart));
                i = semi + 1;
            }
        }

        if (key == "dsn")                                     info.dsn = val;
        else if (key == "driver")                             info.driver = val;
        else if (key == "uid" || key == "user" || key == "username" || key == "userid") info.user = val;
        else if (key == "pwd" || key == "password")           info.password = val;
        else if (key == "server" || key == "servername" || key == "host" || key == "hostname")
        {
            // Support SQL Server "host,port" syntax
            if (auto comma = val.find(','); comma != std::string::npos)
            {
                info.host = trim(std::string_view(val).substr(0, comma));
                if (auto p = parseInt(trim(std::string_view(val).substr(comma + 1))))
                {
                    info.port = p;
                }
            }
            else
            {
                info.host = val;
            }
        }
        else if (key == "port")                               info.port = parseInt(val);
        else if (key == "database" || key == "dbname")        info.dbname = val;
        else if (key == "timeout" || key == "logintimeout" || key == "connect_timeout") info.connect_timeout = parseInt(val);
        else if (key == "app" || key == "application_name")   info.application_name = val;
    }

    if (info.driver && (info.provider == DBPROVIDER::UNKNOWN || info.provider == DBPROVIDER::GENERIC_ODBC))
    {
        auto inferred = providerFromString(*info.driver);
        if (inferred != DBPROVIDER::UNKNOWN)
        {
            info.provider = inferred;
            impl_->provider_ = inferred;
        }
    }

    info.is_valid = info.dsn.has_value() || info.driver.has_value() || info.host.has_value() || info.dbname.has_value();
    impl_->conn_info_ = std::move(info);
    return {};
}

bool Connection::isConnected() const noexcept
{
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ)
    {
        return impl_->pg_conn_ && (PQstatus(impl_->pg_conn_.get()) == CONNECTION_OK);
    }

    if (!impl_->odbc_connected_ || impl_->odbc_dbc_ == SQL_NULL_HDBC)
    {
        return false;
    }

    SQLUINTEGER dead = SQL_CD_FALSE;
    SQLRETURN rc = SQLGetConnectAttr(impl_->odbc_dbc_, SQL_ATTR_CONNECTION_DEAD, &dead, 0, nullptr);
    if (SQL_SUCCEEDED(rc))
    {
        return dead == SQL_CD_FALSE;
    }
    return true;
}

BackendType Connection::backend() const noexcept
{
    return impl_->backend_;
}

DBPROVIDER Connection::provider() const noexcept
{
    return impl_->provider_;
}

bool Connection::autoCommit() const noexcept
{
    return impl_->auto_commit_;
}

const connection_info& Connection::connectionInfo() const noexcept
{
    return impl_->conn_info_;
}

const std::string& Connection::connectionString() const noexcept
{
    return impl_->connection_string_;
}

PGconn* Connection::get() const noexcept
{
    return (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ) ? impl_->pg_conn_.get() : nullptr;
}

void* Connection::odbcHandle() const noexcept
{
    return (impl_->backend_ == BackendType::ODBC) ? static_cast<void*>(impl_->odbc_dbc_) : nullptr;
}

std::unique_ptr<Statement> Connection::createStatement()
{
    if (impl_->backend_ == BackendType::ODBC)
    {
        return std::make_unique<Statement>(impl_->odbc_dbc_, BackendType::ODBC);
    }
    return std::make_unique<Statement>(get());
}

} // namespace cppsqlx
