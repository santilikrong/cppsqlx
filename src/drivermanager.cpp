/*
 * MIT License
 *
 * Copyright (c) 2025 Y-HRAH KRONG Santili
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "cppsqlx/drivermanager.hpp"
#include "cppsqlx/logger.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unistd.h>

#ifndef MSSQL_ODBC_LIBRARY
#define MSSQL_ODBC_LIBRARY "ODBC Driver 18 for SQL Server"
#endif

#ifndef MYSQL_ODBC_LIBRARY
#define MYSQL_ODBC_LIBRARY "libmyodbc8w.so"
#endif

#ifndef SQLITE_ODBC_LIBRARY
#define SQLITE_ODBC_LIBRARY "libsqlite3odbc.so"
#endif

#ifndef NZ_ODBC_LIBRARY
#define NZ_ODBC_LIBRARY "libnzodbc.so"
#endif

#ifndef PG_ODBC_LIBRARY
#define PG_ODBC_LIBRARY "psqlodbcw.so"
#endif

#ifndef VERTICA_ODBC_LIBRARY
#define VERTICA_ODBC_LIBRARY "libverticaodbc.so"
#endif

#ifndef HIVE_ODBC_LIBRARY
#define HIVE_ODBC_LIBRARY "libhortonworkshiveodbc64.so"
#endif

#ifndef ORA_ODBC_LIBRARY
#define ORA_ODBC_LIBRARY "libsqora.so"
#endif

#ifndef MONETDB_ODBC_LIBRARY
#define MONETDB_ODBC_LIBRARY "libMonetODBC.so"
#endif

#ifndef MONETDB_ODBC_SETUP_LIBRARY
#define MONETDB_ODBC_SETUP_LIBRARY "libMonetODBCs.so"
#endif

#ifndef DRILL_ODBC_LIBRARY
#define DRILL_ODBC_LIBRARY "libmaprdrillodbc64.so"
#endif

namespace cppsqlx
{

namespace
{
    std::string toLowerCopy(std::string_view sv)
    {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    std::string makeDsnAlias(const std::string& database, const std::string& host, int port)
    {
        std::string dbalias = database.size() > 7 ? database.substr(0, 7) : database;
        if (dbalias.empty())
        {
            dbalias = "db";
        }
        return dbalias + "_" + host + "_" + std::to_string(port);
    }
} // namespace

std::string_view toString(BackendType backend) noexcept
{
    switch (backend)
    {
        case BackendType::POSTGRESQL_LIBPQ: return "libpq";
        case BackendType::ODBC:             return "odbc";
    }
    return "libpq";
}

BackendType backendFromString(std::string_view name) noexcept
{
    std::string lower = toLowerCopy(name);
    if (lower == "odbc")
    {
        return BackendType::ODBC;
    }
    return BackendType::POSTGRESQL_LIBPQ;
}

std::string_view toString(DBPROVIDER provider) noexcept
{
    switch (provider)
    {
        case DBPROVIDER::UNKNOWN:      return "Unknown";
        case DBPROVIDER::POSTGRESQL:   return "PostgreSQL";
        case DBPROVIDER::SQLSERVER:    return "SQLServer";
        case DBPROVIDER::MYSQL:        return "MySQL";
        case DBPROVIDER::SQLITE:       return "SQLite";
        case DBPROVIDER::ORACLE:       return "Oracle";
        case DBPROVIDER::NETEZZA:      return "Netezza";
        case DBPROVIDER::GREENPLUM:    return "Greenplum";
        case DBPROVIDER::MONETDB:      return "MonetDB";
        case DBPROVIDER::VERTICA:      return "Vertica";
        case DBPROVIDER::DRILL:        return "Drill";
        case DBPROVIDER::HIVE:         return "Hive";
        case DBPROVIDER::GENERIC_ODBC: return "GenericODBC";
    }
    return "Unknown";
}

DBPROVIDER providerFromString(std::string_view name) noexcept
{
    std::string lower = toLowerCopy(name);
    if (lower == "postgresql" || lower == "postgres" || lower == "pg") return DBPROVIDER::POSTGRESQL;
    if (lower == "sqlserver" || lower == "mssql" || lower == "sql server" ||
        lower.find("sql server") != std::string::npos || lower.find("freetds") != std::string::npos)
        return DBPROVIDER::SQLSERVER;
    if (lower == "mysql" || lower == "mariadb") return DBPROVIDER::MYSQL;
    if (lower == "sqlite" || lower == "sqlite3") return DBPROVIDER::SQLITE;
    if (lower == "oracle")       return DBPROVIDER::ORACLE;
    if (lower == "netezza")      return DBPROVIDER::NETEZZA;
    if (lower == "greenplum")    return DBPROVIDER::GREENPLUM;
    if (lower == "monetdb")      return DBPROVIDER::MONETDB;
    if (lower == "vertica")      return DBPROVIDER::VERTICA;
    if (lower == "drill")        return DBPROVIDER::DRILL;
    if (lower == "hive")         return DBPROVIDER::HIVE;
    if (lower == "genericodbc" || lower == "generic_odbc" || lower == "odbc") return DBPROVIDER::GENERIC_ODBC;
    return DBPROVIDER::UNKNOWN;
}

int defaultPortForProvider(DBPROVIDER provider) noexcept
{
    switch (provider)
    {
        case DBPROVIDER::POSTGRESQL: return 5432;
        case DBPROVIDER::GREENPLUM:  return 5432;
        case DBPROVIDER::SQLSERVER:  return 1433;
        case DBPROVIDER::MYSQL:      return 3306;
        case DBPROVIDER::ORACLE:     return 1521;
        case DBPROVIDER::NETEZZA:    return 5480;
        case DBPROVIDER::MONETDB:    return 50000;
        case DBPROVIDER::VERTICA:    return 5433;
        case DBPROVIDER::DRILL:      return 31010;
        case DBPROVIDER::HIVE:       return 10000;
        case DBPROVIDER::SQLITE:
        case DBPROVIDER::GENERIC_ODBC:
        case DBPROVIDER::UNKNOWN:    return 0;
    }
    return 0;
}

std::string_view defaultSchemaForProvider(DBPROVIDER provider) noexcept
{
    switch (provider)
    {
        case DBPROVIDER::SQLSERVER: return "dbo";
        case DBPROVIDER::POSTGRESQL:
        case DBPROVIDER::GREENPLUM:
        case DBPROVIDER::VERTICA:   return "public";
        case DBPROVIDER::NETEZZA:   return "ADMIN";
        case DBPROVIDER::HIVE:      return "default";
        default:                    return "";
    }
}

DriverManager::DriverManager()
{
    providers_[DBPROVIDER::POSTGRESQL]   = "PostgreSQL";
    providers_[DBPROVIDER::SQLSERVER]    = "ODBC Driver 18 for SQL Server";
    providers_[DBPROVIDER::MYSQL]        = "MySQL";
    providers_[DBPROVIDER::SQLITE]       = "SQLite3";
    providers_[DBPROVIDER::ORACLE]       = "Oracle";
    providers_[DBPROVIDER::NETEZZA]      = "Netezza";
    providers_[DBPROVIDER::GREENPLUM]    = "Greenplum";
    providers_[DBPROVIDER::MONETDB]      = "MonetDB";
    providers_[DBPROVIDER::VERTICA]      = "Vertica";
    providers_[DBPROVIDER::DRILL]        = "Drill";
    providers_[DBPROVIDER::HIVE]         = "Hive";
    providers_[DBPROVIDER::GENERIC_ODBC] = "GenericODBC";

    driverLibraries_[DBPROVIDER::POSTGRESQL] = PG_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::SQLSERVER]  = MSSQL_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::MYSQL]      = MYSQL_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::SQLITE]     = SQLITE_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::ORACLE]     = ORA_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::NETEZZA]    = NZ_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::GREENPLUM]  = PG_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::MONETDB]    = MONETDB_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::VERTICA]    = VERTICA_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::DRILL]      = DRILL_ODBC_LIBRARY;
    driverLibraries_[DBPROVIDER::HIVE]       = HIVE_ODBC_LIBRARY;
    monetdbSetupLibrary_                     = MONETDB_ODBC_SETUP_LIBRARY;
}

DriverManager::~DriverManager()
{
    if (!initialized_ || tempdir_.empty())
    {
        return;
    }

    std::error_code ec;
    if (std::filesystem::exists(tempdir_, ec))
    {
        std::filesystem::remove_all(tempdir_, ec);
    }
    if (ec)
    {
        auto logger = Logger::instance().getLogger("cppsqlx.DriverManager");
        LOG4CXX_WARN(logger, "Unable to remove temp directory '" << tempdir_.string() << "': " << ec.message());
    }
}

std::shared_ptr<DriverManager> DriverManager::getInstance()
{
    static auto instance = std::shared_ptr<DriverManager>(new DriverManager());
    return instance;
}

void DriverManager::setStringTypeSize(int size) noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    stringtypesize_ = size;
}

int DriverManager::stringTypeSize() const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return stringtypesize_;
}

void DriverManager::setDriverLibrary(DBPROVIDER provider, std::string libraryPath)
{
    std::lock_guard<std::mutex> lock(mutex_);
    driverLibraries_[provider] = std::move(libraryPath);
    if (initialized_)
    {
        (void)writeOdbcInstIniLocked();
    }
}

void DriverManager::setMonetDbSetupLibrary(std::string libraryPath)
{
    std::lock_guard<std::mutex> lock(mutex_);
    monetdbSetupLibrary_ = std::move(libraryPath);
    if (initialized_)
    {
        (void)writeOdbcInstIniLocked();
    }
}

std::string DriverManager::getProviderName(DBPROVIDER provider) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = providers_.find(provider); it != providers_.end())
    {
        return it->second;
    }
    return std::string(toString(provider));
}

std::string DriverManager::getDriverLibrary(DBPROVIDER provider) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = driverLibraries_.find(provider); it != driverLibraries_.end())
    {
        return it->second;
    }
    return "";
}

std::expected<void, std::string> DriverManager::initialize()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return ensureInitializedLocked();
}

std::expected<void, std::string> DriverManager::ensureInitializedLocked()
{
    if (initialized_)
    {
        return {};
    }

    auto logger = Logger::instance().getLogger("cppsqlx.DriverManager");

    const char* c_diztmp = std::getenv("CPPSQLX_TMP_DIR");
    std::filesystem::path baseDir;
    if (c_diztmp == nullptr || std::string_view(c_diztmp).empty())
    {
        std::error_code ec;
        baseDir = std::filesystem::temp_directory_path(ec);
        if (ec || baseDir.empty())
        {
            baseDir = "/tmp";
        }
        LOG4CXX_WARN(logger, "CPPSQLX_TMP_DIR environment variable is not set, using " << baseDir.string());
    }
    else
    {
        baseDir = c_diztmp;
    }

    tempdir_ = baseDir / ("cppsqlx_" + std::to_string(getpid()));
    odbcinifilepath_ = tempdir_ / "odbc.ini";
    odbcinstinifilepath_ = tempdir_ / "odbcinst.ini";
    maprdrillini_ = tempdir_ / "mapr.drillodbc.ini";

    std::error_code ec;
    std::filesystem::create_directories(tempdir_, ec);
    if (ec)
    {
        return std::unexpected("Unable to create ODBC temp directory '" + tempdir_.string() + "': " + ec.message());
    }

    const std::string tempStr = tempdir_.string();
    if (setenv("ODBCINI", odbcinifilepath_.c_str(), 1) != 0)
        return std::unexpected("Unable to set ODBCINI path");
    if (setenv("ODBCSYSINI", tempStr.c_str(), 1) != 0)
        return std::unexpected("Unable to set ODBCSYSINI path");
    if (setenv("NZ_ODBC_INI_PATH", tempStr.c_str(), 1) != 0)
        return std::unexpected("Unable to set NZ_ODBC_INI_PATH path");
    if (setenv("MAPRDRILLINI", maprdrillini_.c_str(), 1) != 0)
        return std::unexpected("Unable to set MAPRDRILLINI path");
    if (setenv("TNS_ADMIN", tempStr.c_str(), 1) != 0)
        return std::unexpected("Unable to set TNS_ADMIN path");

    if (auto res = writeOdbcInstIniLocked(); !res)
    {
        return res;
    }
    if (auto res = writeDrillIniLocked(); !res)
    {
        return res;
    }

    if (!std::filesystem::exists(odbcinifilepath_, ec))
    {
        std::ofstream odbcIniOut(odbcinifilepath_, std::ios::out);
        if (!odbcIniOut.is_open())
        {
            return std::unexpected("Unable to create odbc.ini at '" + odbcinifilepath_.string() + "'");
        }
    }

    initialized_ = true;
    return {};
}

std::expected<void, std::string> DriverManager::writeOdbcInstIniLocked()
{
    std::ofstream ofs(odbcinstinifilepath_, std::ios::out | std::ios::trunc);
    if (!ofs.is_open())
    {
        return std::unexpected("Unable to write odbcinst.ini at '" + odbcinstinifilepath_.string() + "'");
    }

    std::ostringstream out;
    out << "[ODBC Drivers]\n"
        << providers_[DBPROVIDER::POSTGRESQL] << "=Installed\n"
        << providers_[DBPROVIDER::SQLSERVER]  << "=Installed\n"
        << providers_[DBPROVIDER::MYSQL]      << "=Installed\n"
        << providers_[DBPROVIDER::SQLITE]     << "=Installed\n"
        << providers_[DBPROVIDER::ORACLE]     << "=Installed\n"
        << providers_[DBPROVIDER::NETEZZA]    << "=Installed\n"
        << providers_[DBPROVIDER::GREENPLUM]  << "=Installed\n"
        << providers_[DBPROVIDER::MONETDB]    << "=Installed\n"
        << providers_[DBPROVIDER::VERTICA]    << "=Installed\n"
        << providers_[DBPROVIDER::DRILL]      << "=Installed\n"
        << providers_[DBPROVIDER::HIVE]       << "=Installed\n\n";

    out << "[" << providers_[DBPROVIDER::SQLSERVER] << "]\n"
        << "Description      = Microsoft SQL Server ODBC Driver\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::SQLSERVER] << "\n"
        << "UsageCount       = 1\n\n";

    out << "[" << providers_[DBPROVIDER::MYSQL] << "]\n"
        << "Description      = MySQL / MariaDB ODBC Driver\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::MYSQL] << "\n"
        << "UsageCount       = 1\n\n";

    out << "[" << providers_[DBPROVIDER::SQLITE] << "]\n"
        << "Description      = SQLite3 ODBC Driver\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::SQLITE] << "\n"
        << "UsageCount       = 1\n\n";

    out << "[" << providers_[DBPROVIDER::NETEZZA] << "]\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::NETEZZA] << "\n"
        << "Setup            = " << driverLibraries_[DBPROVIDER::NETEZZA] << "\n"
        << "Description      = Netezza ODBC driver\n"
        << "Threading        = 0\n"
        << "FileUsage        = 1\n\n";

    out << "[" << providers_[DBPROVIDER::POSTGRESQL] << "]\n"
        << "Description      = PostgreSQL driver for Linux\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::POSTGRESQL] << "\n"
        << "Setup            = " << driverLibraries_[DBPROVIDER::POSTGRESQL] << "\n"
        << "Threading        = 0\n"
        << "FileUsage        = 1\n\n";

    out << "[" << providers_[DBPROVIDER::GREENPLUM] << "]\n"
        << "Description      = Greenplum driver for Linux\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::GREENPLUM] << "\n"
        << "Setup            = " << driverLibraries_[DBPROVIDER::GREENPLUM] << "\n"
        << "Threading        = 0\n"
        << "FileUsage        = 1\n\n";

    out << "[" << providers_[DBPROVIDER::VERTICA] << "]\n"
        << "Description      = Vertica driver for Linux\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::VERTICA] << "\n"
        << "Setup            = " << driverLibraries_[DBPROVIDER::VERTICA] << "\n"
        << "Threading        = 5\n"
        << "FileUsage        = 1\n\n";

    out << "[" << providers_[DBPROVIDER::HIVE] << "]\n"
        << "Description      = Hive driver for Linux\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::HIVE] << "\n"
        << "FileUsage        = 1\n\n";

    out << "[" << providers_[DBPROVIDER::ORACLE] << "]\n"
        << "Description      = Oracle ODBC driver\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::ORACLE] << "\n"
        << "Setup            = " << driverLibraries_[DBPROVIDER::ORACLE] << "\n"
        << "FileUsage        = 1\n\n";

    out << "[" << providers_[DBPROVIDER::MONETDB] << "]\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::MONETDB] << "\n"
        << "Setup            = " << monetdbSetupLibrary_ << "\n"
        << "Description      = MonetDB ODBC driver\n"
        << "Commonlog        = 1\n"
        << "Debug            = 1\n\n";

    out << "[" << providers_[DBPROVIDER::DRILL] << "]\n"
        << "Driver           = " << driverLibraries_[DBPROVIDER::DRILL] << "\n"
        << "Setup            = " << driverLibraries_[DBPROVIDER::DRILL] << "\n"
        << "Description      = Drill ODBC driver\n\n";

    ofs << out.str();
    return {};
}

std::expected<void, std::string> DriverManager::writeDrillIniLocked()
{
    std::ofstream ofs(maprdrillini_, std::ios::out | std::ios::trunc);
    if (!ofs.is_open())
    {
        return std::unexpected("Unable to write Drill INI at '" + maprdrillini_.string() + "'");
    }

    ofs << "[Driver]\n"
        << "DriverManagerEncoding=UTF-16\n"
        << "ErrorMessagesPath=/opt/mapr/drillodbc/ErrorMessages\n"
        << "LogLevel=0\n"
        << "LogPath=/var/log/mapr\n"
        << "SwapFilePath=" << tempdir_.string() << "\n"
        << "ODBCInstLib=libodbcinst.so.2\n";
    return {};
}

std::expected<std::string, std::string> DriverManager::addDSN(
    DBPROVIDER dbprovider,
    const std::string& host,
    int port,
    const std::string& database,
    const std::string& schema,
    const std::string& user,
    const std::string& password)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto initRes = ensureInitializedLocked(); !initRes)
    {
        return std::unexpected(initRes.error());
    }

    int effectivePort = port > 0 ? port : defaultPortForProvider(dbprovider);
    std::string dsnName = makeDsnAlias(database, host, effectivePort);
    auto existing = std::find_if(datasources_.begin(), datasources_.end(),
                                 [&](const DsnEntry& ds) {
                                     return ds.provider == dbprovider &&
                                            ds.host == host &&
                                            ds.port == effectivePort &&
                                            ds.database == database;
                                 });
    if (existing != datasources_.end())
    {
        return existing->dsnName;
    }

    std::ostringstream entry;
    entry << "[" << dsnName << "]\n";

    switch (dbprovider)
    {
        case DBPROVIDER::SQLSERVER:
            entry << "Description            = Microsoft SQL Server ODBC\n"
                  << "Driver                 = " << providers_[dbprovider] << "\n"
                  << "Server                 = " << host << "," << effectivePort << "\n"
                  << "Database               = " << database << "\n"
                  << "TrustServerCertificate = Yes\n\n";
            break;

        case DBPROVIDER::MYSQL:
            entry << "Description      = MySQL / MariaDB ODBC\n"
                  << "Driver           = " << providers_[dbprovider] << "\n"
                  << "Server           = " << host << "\n"
                  << "Port             = " << effectivePort << "\n"
                  << "Database         = " << database << "\n"
                  << "User             = " << user << "\n"
                  << "Password         = " << password << "\n\n";
            break;

        case DBPROVIDER::SQLITE:
            entry << "Description      = SQLite3 ODBC\n"
                  << "Driver           = " << providers_[dbprovider] << "\n"
                  << "Database         = " << database << "\n\n";
            break;

        case DBPROVIDER::POSTGRESQL:
        case DBPROVIDER::GREENPLUM:
            entry << "Driver           = " << providers_[dbprovider] << "\n"
                  << "Database         = " << database << "\n"
                  << "Servername       = " << host << "\n"
                  << "UserName         = " << user << "\n"
                  << "Password         = " << password << "\n"
                  << "Port             = " << effectivePort << "\n"
                  << "Protocol         = 6.4\n"
                  << "ReadOnly         = No\n"
                  << "RowVersioning    = No\n"
                  << "ShowSystemTables = Yes\n"
                  << "ShowOidColumn    = No\n"
                  << "FakeOidIndex     = No\n"
                  << "QueryTimeout     = 0\n\n";
            break;

        case DBPROVIDER::MONETDB:
            entry << "Description     = ODBC Driver for MonetDB SQL Server\n"
                  << "Driver          = " << providers_[dbprovider] << "\n"
                  << "Port            = " << effectivePort << "\n"
                  << "Host            = " << host << "\n"
                  << "Database        = " << database << "\n"
                  << "User            = " << user << "\n"
                  << "Password        = " << password << "\n\n";
            break;

        case DBPROVIDER::DRILL:
            entry << "Description     = ODBC Driver for Drill\n"
                  << "Driver          = " << providers_[dbprovider] << "\n"
                  << "ConnectionType  = Direct\n"
                  << "HOST            = " << host << "\n"
                  << "PORT            = " << effectivePort << "\n"
                  << "AuthenticationType=No Authentication\n"
                  << "UID             = " << user << "\n"
                  << "PWD             = " << password << "\n"
                  << "Catalog         = " << database << "\n"
                  << "Schema          = " << schema << "\n\n";
            break;

        case DBPROVIDER::VERTICA:
            entry << "Description     = ODBC Driver for Vertica\n"
                  << "Driver          = " << providers_[dbprovider] << "\n"
                  << "Port            = " << effectivePort << "\n"
                  << "Host            = " << host << "\n"
                  << "Database        = " << database << "\n"
                  << "UserName        = " << user << "\n"
                  << "Password        = " << password << "\n"
                  << "TxnReadCommitted=1\n";
            if (!schema.empty())
            {
                entry << "ConnSettings    = SET SEARCH_PATH = " << schema << ", public;\n";
            }
            entry << "\n";
            break;

        case DBPROVIDER::NETEZZA:
            entry << "Driver           = " << providers_[dbprovider] << "\n"
                  << "Description      = " << providers_[dbprovider] << " ODBC\n"
                  << "Servername       = " << host << "\n"
                  << "Port             = " << effectivePort << "\n"
                  << "Database         = " << database << "\n"
                  << "SchemaName       = " << schema << "\n"
                  << "Username         = " << user << "\n"
                  << "Password         = " << password << "\n"
                  << "ReadOnly         = false\n"
                  << "FastSelect       = false\n"
                  << "ShowSystemTables = false\n"
                  << "LegacySQLTables  = false\n"
                  << "LoginTimeout     = 0\n"
                  << "QueryTimeout     = 0\n"
                  << "DateFormat       = 1\n"
                  << "NumericAsChar    = false\n"
                  << "SQLBitOneZero    = false\n"
                  << "StripCRLF        = false\n"
                  << "securityLevel    = preferredUnSecured\n\n";
            break;

        case DBPROVIDER::HIVE:
            entry << "Driver                     = " << driverLibraries_[DBPROVIDER::HIVE] << "\n"
                  << "Description                = " << providers_[dbprovider] << " ODBC\n"
                  << "HOST                       = " << host << "\n"
                  << "PORT                       = " << effectivePort << "\n"
                  << "Schema                     = " << schema << "\n"
                  << "UserName                   = " << user << "\n"
                  << "DefaultStringColumnLength  = " << stringtypesize_ << "\n"
                  << "UseNativeQuery             = 0\n"
                  << "FastSQLPrepare             = 0\n"
                  << "RowsFetchedPerBlock        = 1000\n"
                  << "HiveServerType             = 2\n\n";
            break;

        case DBPROVIDER::ORACLE:
        {
            std::filesystem::path tnsnamesPath = tempdir_ / "tnsnames.ora";
            std::ofstream tnsofs(tnsnamesPath, std::ios::out | std::ios::app);
            if (!tnsofs.is_open())
            {
                return std::unexpected("Unable to write tnsnames.ora at '" + tnsnamesPath.string() + "'");
            }
            tnsofs << database << "=(DESCRIPTION=(ADDRESS_LIST=(ADDRESS=(PROTOCOL=TCP)(Host="
                   << host << ")(Port=" << effectivePort << ")))(CONNECT_DATA=(SID="
                   << database << ")))\n";

            entry << "DSN              = " << database << "\n"
                  << "Driver           = " << providers_[dbprovider] << "\n"
                  << "UserID           = " << user << "\n"
                  << "Password         = " << password << "\n"
                  << "ServerName       = " << database << "\n"
                  << "HostName         = " << host << "\n"
                  << "Port             = " << effectivePort << "\n"
                  << "QueryTimeout     = T\n"
                  << "Attributes       = W\n"
                  << "FetchBufferSize  = 64000\n\n";
            break;
        }

        case DBPROVIDER::GENERIC_ODBC:
        case DBPROVIDER::UNKNOWN:
        default:
            entry << "Driver           = " << (driverLibraries_.count(dbprovider) ? driverLibraries_[dbprovider] : "") << "\n"
                  << "Server           = " << host << "\n"
                  << "Port             = " << effectivePort << "\n"
                  << "Database         = " << database << "\n"
                  << "UID              = " << user << "\n"
                  << "PWD              = " << password << "\n\n";
            break;
    }

    std::ofstream ofs(odbcinifilepath_, std::ios::out | std::ios::app);
    if (!ofs.is_open())
    {
        return std::unexpected("Unable to append DSN to '" + odbcinifilepath_.string() + "'");
    }
    ofs << entry.str();

    datasources_.push_back({dbprovider, host, effectivePort, database, dsnName});
    return dsnName;
}

std::string DriverManager::buildOdbcConnectionString(
    DBPROVIDER provider,
    const std::string& host,
    int port,
    const std::string& database,
    const std::string& user,
    const std::string& password,
    const std::string& schema,
    const std::string& dsn,
    const std::string& driver,
    const std::string& extraParams) const
{
    std::ostringstream ss;

    if (!dsn.empty())
    {
        ss << "DSN=" << dsn << ";";
    }
    else
    {
        std::string effectiveDriver = driver;
        if (effectiveDriver.empty())
        {
            effectiveDriver = getProviderName(provider);
        }
        if (!effectiveDriver.empty() && effectiveDriver != "Unknown")
        {
            ss << "DRIVER={" << effectiveDriver << "};";
        }

        if (provider == DBPROVIDER::SQLSERVER)
        {
            if (!host.empty())
            {
                ss << "SERVER=" << host;
                if (port > 0)
                {
                    ss << "," << port;
                }
                ss << ";";
            }
            if (!database.empty())
            {
                ss << "DATABASE=" << database << ";";
            }
        }
        else
        {
            if (!host.empty())
            {
                const char* hostKey = "SERVER";
                if (provider == DBPROVIDER::POSTGRESQL ||
                    provider == DBPROVIDER::GREENPLUM ||
                    provider == DBPROVIDER::NETEZZA)
                {
                    hostKey = "SERVERNAME";
                }
                else if (provider == DBPROVIDER::DRILL || provider == DBPROVIDER::HIVE)
                {
                    hostKey = "HOST";
                }
                ss << hostKey << "=" << host << ";";
            }
            if (port > 0)
            {
                ss << "PORT=" << port << ";";
            }
            if (!database.empty())
            {
                ss << "DATABASE=" << database << ";";
            }
            if (!schema.empty())
            {
                ss << "SCHEMA=" << schema << ";";
            }
        }
    }

    if (!user.empty())
    {
        ss << "UID=" << user << ";";
    }
    if (!password.empty())
    {
        ss << "PWD=" << password << ";";
    }
    if (provider == DBPROVIDER::SQLSERVER &&
        toLowerCopy(extraParams).find("trustservercertificate") == std::string::npos)
    {
        ss << "TrustServerCertificate=yes;";
    }
    if (!extraParams.empty())
    {
        ss << extraParams;
        if (extraParams.back() != ';')
        {
            ss << ";";
        }
    }

    return ss.str();
}

std::filesystem::path DriverManager::odbcIniPath() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return odbcinifilepath_;
}

std::filesystem::path DriverManager::odbcInstIniPath() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return odbcinstinifilepath_;
}

} // namespace cppsqlx
