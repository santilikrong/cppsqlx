#include <cppsqlx/truncatetablequery.hpp>
#include <cppsqlx/sqlexpression.hpp>
#include <sstream>

namespace cppsqlx
{

namespace
{
    std::string formatQualifiedTable(const std::optional<std::string>& schema,
                                     const std::string& table,
                                     bool quoted)
    {
        auto fmt = [quoted](const std::string& ident) -> std::string {
            return quoted ? SQLExpression::quoteIdentifier(ident) : ident;
        };

        if (schema && !schema->empty())
        {
            return fmt(*schema) + "." + fmt(table);
        }

        if (quoted)
        {
            if (auto dot = table.find('.'); dot != std::string::npos)
            {
                return fmt(table.substr(0, dot)) + "." + fmt(table.substr(dot + 1));
            }
        }
        return fmt(table);
    }
} // namespace

std::string TruncateTableQuery::toSQL(bool quoted) const
{
    if (table_.empty())
    {
        return "";
    }

    std::ostringstream sql;
    sql << "TRUNCATE TABLE " << formatQualifiedTable(schema_, table_, quoted);

    if (restartIdentity_)
    {
        sql << " RESTART IDENTITY";
    }
    if (cascade_)
    {
        sql << " CASCADE";
    }

    sql << ";";
    return sql.str();
}

json TruncateTableQuery::toJSON() const
{
    return json{
        {"truncatetablequery", {
            {"table", table_},
            {"schema", schema_.value_or("")},
            {"restart_identity", restartIdentity_},
            {"cascade", cascade_}
        }}
    };
}

std::expected<TruncateTableQuery, std::string> TruncateTableQuery::fromJSON(const json& j)
{
    const json& data = j.contains("truncatetablequery") ? j["truncatetablequery"] : j;
    try
    {
        TruncateTableQuery q(data.at("table").get<std::string>());
        q.restartIdentity_ = data.value("restart_identity", false);
        q.cascade_ = data.value("cascade", false);

        std::string sch = data.value("schema", "");
        if (!sch.empty())
        {
            q.schema_ = std::move(sch);
        }
        return q;
    }
    catch (const std::exception& e)
    {
        return std::unexpected(std::string("TruncateTableQuery::fromJSON failed: ") + e.what());
    }
}

} // namespace cppsqlx
