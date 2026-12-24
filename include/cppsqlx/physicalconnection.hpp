#ifndef CPPSQLX_PHYSICAL_CONNECTION_HPP
#define CPPSQLX_PHYSICAL_CONNECTION_HPP

#include <cppsqlx/drivermanager.hpp>
#include <cppsqlx/json_concepts.hpp>
#include <expected>
#include <string>

namespace cppsqlx
{

class PhysicalConnection
{
public:
    std::string name_;
    std::string dbname_;
    std::string dbhost_;
    int dbport_ = 5432;
    std::string dbuser_;
    std::string dbpassword_;
    std::string schema_ = "public";
    std::string sslmode_ = "prefer"; // Valeurs : "disable", "allow", "prefer", "require", "verify-ca", "verify-full"

    // Extensions multi-bases (ODBC : SQL Server, MySQL, Oracle, SQLite, etc.)
    std::string backend_ = "libpq"; // "libpq" ou "odbc"
    DBPROVIDER provider_ = DBPROVIDER::POSTGRESQL;
    std::string dsn_;
    std::string driver_;
    std::string extra_params_;

    PhysicalConnection() = default;
    ~PhysicalConnection() = default;

    [[nodiscard]] BackendType backendType() const noexcept
    {
        return backendFromString(backend_);
    }

    // Génère automatiquement la chaîne de connexion (libpq par défaut ou ODBC)
    [[nodiscard]] std::string toConnectionString() const
    {
        if (backendType() == BackendType::ODBC)
        {
            return DriverManager::getInstance()->buildOdbcConnectionString(
                provider_, dbhost_, dbport_, dbname_, dbuser_, dbpassword_,
                schema_, dsn_, driver_, extra_params_);
        }

        std::string connStr = "dbname=" + dbname_ +
                              " user=" + dbuser_ +
                              " host=" + dbhost_ +
                              " port=" + std::to_string(dbport_) +
                              " sslmode=" + (sslmode_.empty() ? "prefer" : sslmode_);
        if (!dbpassword_.empty())
        {
            connStr += " password=" + dbpassword_;
        }
        return connStr;
    }

    void refresh() {}

    [[nodiscard]] json toJSON() const;
    static std::expected<PhysicalConnection, std::string> fromJSON(const json& j);
};


} // namespace cppsqlx

#endif // CPPSQLX_PHYSICAL_CONNECTION_HPP
