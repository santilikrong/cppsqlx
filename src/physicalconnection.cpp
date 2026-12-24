#include <cppsqlx/physicalconnection.hpp>

namespace cppsqlx
{

json PhysicalConnection::toJSON() const
{
    return json{
        {"physicalconnection", {
            {"name", name_},
            {"dbname", dbname_},
            {"schema", schema_},
            {"host", dbhost_},
            {"port", dbport_},
            {"user", dbuser_},
            {"password", dbpassword_},
            {"sslmode", sslmode_.empty() ? "prefer" : sslmode_},
            {"backend", backend_.empty() ? "libpq" : backend_},
            {"provider", std::string(toString(provider_))},
            {"dsn", dsn_},
            {"driver", driver_},
            {"extra_params", extra_params_}
        }}
    };
}

std::expected<PhysicalConnection, std::string> PhysicalConnection::fromJSON(const json& j)
{
    const json& data = j.contains("physicalconnection") ? j["physicalconnection"] : j;
    try {
        PhysicalConnection pc;
        pc.name_ = data.at("name").get<std::string>();
        pc.dbname_ = data.value("dbname", "");
        pc.dbhost_ = data.value("host", "");
        pc.backend_ = data.value("backend", "libpq");
        pc.provider_ = providerFromString(data.value("provider", "PostgreSQL"));
        const int defaultPort = (pc.provider_ == DBPROVIDER::POSTGRESQL)
                                    ? 5432
                                    : defaultPortForProvider(pc.provider_);
        pc.dbport_ = data.value("port", defaultPort);
        pc.schema_ = data.value("schema", std::string(defaultSchemaForProvider(pc.provider_)));
        pc.dbuser_ = data.value("user", "");
        pc.dbpassword_ = data.value("password", "");
        pc.sslmode_ = data.value("sslmode", "prefer");
        pc.dsn_ = data.value("dsn", "");
        pc.driver_ = data.value("driver", "");
        pc.extra_params_ = data.value("extra_params", "");
        return pc;
    }
    catch (const std::exception& e) {
        return std::unexpected(std::string("PhysicalConnection::fromJSON failed: ") + e.what());
    }
}

} // namespace cppsqlx
