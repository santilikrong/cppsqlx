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

#ifndef CPPSQLX_DRIVER_MANAGER_HPP
#define CPPSQLX_DRIVER_MANAGER_HPP

#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cppsqlx
{

enum class BackendType
{
    POSTGRESQL_LIBPQ,
    ODBC
};

enum class DBPROVIDER
{
    UNKNOWN,
    POSTGRESQL,
    SQLSERVER,
    MYSQL,
    SQLITE,
    ORACLE,
    NETEZZA,
    GREENPLUM,
    MONETDB,
    VERTICA,
    DRILL,
    HIVE,
    GENERIC_ODBC
};

[[nodiscard]] std::string_view toString(BackendType backend) noexcept;
[[nodiscard]] BackendType backendFromString(std::string_view name) noexcept;

[[nodiscard]] std::string_view toString(DBPROVIDER provider) noexcept;
[[nodiscard]] DBPROVIDER providerFromString(std::string_view name) noexcept;

[[nodiscard]] int defaultPortForProvider(DBPROVIDER provider) noexcept;
[[nodiscard]] std::string_view defaultSchemaForProvider(DBPROVIDER provider) noexcept;

struct DsnEntry
{
    DBPROVIDER provider = DBPROVIDER::UNKNOWN;
    std::string host;
    int port = 0;
    std::string database;
    std::string dsnName;
};

class DriverManager
{
public:
    static std::shared_ptr<DriverManager> getInstance();

    ~DriverManager();

    DriverManager(const DriverManager&) = delete;
    DriverManager& operator=(const DriverManager&) = delete;
    DriverManager(DriverManager&&) = delete;
    DriverManager& operator=(DriverManager&&) = delete;

    void setStringTypeSize(int size) noexcept;
    [[nodiscard]] int stringTypeSize() const noexcept;

    void setDriverLibrary(DBPROVIDER provider, std::string libraryPath);
    void setMonetDbSetupLibrary(std::string libraryPath);

    [[nodiscard]] std::string getProviderName(DBPROVIDER provider) const;
    [[nodiscard]] std::string getDriverLibrary(DBPROVIDER provider) const;

    /**
     * @brief Ensures temp odbcinst.ini / odbc.ini directories and env vars exist.
     */
    std::expected<void, std::string> initialize();

    /**
     * @brief Generates (or reuses) a provider-specific DSN entry in the process-scoped odbc.ini.
     * @return The generated DSN name on success, or an error message.
     */
    std::expected<std::string, std::string> addDSN(
        DBPROVIDER dbprovider,
        const std::string& host,
        int port,
        const std::string& database,
        const std::string& schema = "",
        const std::string& user = "",
        const std::string& password = "");

    /**
     * @brief Builds an ODBC connection string suitable for SQLDriverConnect.
     */
    [[nodiscard]] std::string buildOdbcConnectionString(
        DBPROVIDER provider,
        const std::string& host,
        int port,
        const std::string& database,
        const std::string& user = "",
        const std::string& password = "",
        const std::string& schema = "",
        const std::string& dsn = "",
        const std::string& driver = "",
        const std::string& extraParams = "") const;

    [[nodiscard]] std::filesystem::path odbcIniPath() const;
    [[nodiscard]] std::filesystem::path odbcInstIniPath() const;

private:
    DriverManager();

    std::expected<void, std::string> ensureInitializedLocked();
    std::expected<void, std::string> writeOdbcInstIniLocked();
    std::expected<void, std::string> writeDrillIniLocked();

    mutable std::mutex mutex_;
    bool initialized_ = false;
    int stringtypesize_ = 255;

    std::filesystem::path tempdir_;
    std::filesystem::path odbcinifilepath_;
    std::filesystem::path odbcinstinifilepath_;
    std::filesystem::path maprdrillini_;

    std::map<DBPROVIDER, std::string> providers_;
    std::map<DBPROVIDER, std::string> driverLibraries_;
    std::string monetdbSetupLibrary_;
    std::vector<DsnEntry> datasources_;
};

} // namespace cppsqlx

#endif // CPPSQLX_DRIVER_MANAGER_HPP
