#include <cppsqlx/unit_select.hpp>
#include <cppsqlx/selectquery.hpp>
#include <cppsqlx/insertquery.hpp>
#include <cppsqlx/ctasquery.hpp>
#include <cppsqlx/updatequery.hpp>
#include <cppsqlx/deletequery.hpp>
#include <regex>
#include <stdexcept>

namespace cppsqlx
{

    std::string UnitSelect::toSQL() const
    {
        // Utilisation d'un switch classique ou d'un double-dispatch vis-à-vis du variant index
        // pour contourner tout bug potentiel de la structure overloads du compilateur Clang :
        switch (query.index())
        {
        case 0:
            return std::get<SelectQuery>(query).toSQL();
        case 1:
            return std::get<InsertQuery>(query).toSQL(quoted);
        case 2:
            return std::get<CTASQuery>(query).toSQL(quoted);
        case 3:
            return std::get<UpdateQuery>(query).toSQL(quoted);
        case 4:
            return std::get<DeleteQuery>(query).toSQL(quoted);
        case 5:
            return std::get<DropTableQuery>(query).toSQL(quoted);
        case 6:
            return std::get<TruncateTableQuery>(query).toSQL(quoted);
        default:
            return "";
        }
    }

    std::string UnitSelect::toSQL(const std::map<std::string, std::string> &variables) const
    {
        std::string resolvedName;
        resolvedName.reserve(name.size());
        for (std::size_t pos = 0; pos < name.size();)
        {
            if (name.compare(pos, 2, "${") != 0)
            {
                resolvedName.push_back(name[pos++]);
                continue;
            }

            const auto end = name.find('}', pos + 2);
            if (end == std::string::npos)
                throw std::runtime_error("Unclosed target-name variable in '" + name + "'");
            const auto variableName = name.substr(pos + 2, end - pos - 2);
            if (variableName.empty())
                throw std::runtime_error("Empty target-name variable in '" + name + "'");
            const auto variable = variables.find(variableName);
            if (variable == variables.end())
                throw std::runtime_error("Undefined target-name variable '" + variableName + "'");
            resolvedName += variable->second;
            pos = end + 1;
        }

        if (resolvedName == name)
            return toSQL();
        if (resolvedName.empty())
            throw std::runtime_error("Resolved target name is empty");
        if (!quoted)
        {
            static const std::regex identifier(R"([A-Za-z_][A-Za-z0-9_$]*(\.[A-Za-z_][A-Za-z0-9_$]*)*)");
            if (!std::regex_match(resolvedName, identifier))
                throw std::runtime_error("Resolved target name is not a valid unquoted SQL identifier: '" + resolvedName + "'");
        }

        switch (query.index())
        {
        case 1:
        {
            auto resolvedQuery = std::get<InsertQuery>(query);
            resolvedQuery.into(resolvedName);
            return resolvedQuery.toSQL(quoted);
        }
        case 2:
        {
            auto resolvedQuery = std::get<CTASQuery>(query);
            resolvedQuery.createTable(resolvedName);
            return resolvedQuery.toSQL(quoted);
        }
        case 5:
        {
            const auto &origQuery = std::get<DropTableQuery>(query);
            // Reconstruit une requête avec le nom de table résolu (et conserve le comportement JSON/ifExists)
            auto j = origQuery.toJSON();
            j["table"] = resolvedName;
            auto resolvedRes = DropTableQuery::fromJSON(j);
            if (!resolvedRes)
                throw std::runtime_error(resolvedRes.error());
            return resolvedRes->toSQL(quoted);
        }
        case 6:
        {
            auto resolvedQuery = std::get<TruncateTableQuery>(query);
            if (auto dot = resolvedName.find('.'); dot != std::string::npos)
            {
                resolvedQuery.schema(resolvedName.substr(0, dot))
                             .table(resolvedName.substr(dot + 1));
            }
            else
            {
                resolvedQuery.table(resolvedName);
            }
            return resolvedQuery.toSQL(quoted);
        }
        default:
            throw std::runtime_error("Target-name variables are supported only for table insert and CTAS steps");
        }
    }

    json UnitSelect::toJSON() const
    {
        json queryJson;
        std::string queryType;

        std::visit(overloads{[&](const SelectQuery &q)
                             { queryJson = q.toJSON(); queryType = "SelectQuery"; },
                             [&](const InsertQuery &q)
                             { queryJson = q.toJSON(); queryType = "InsertQuery"; },
                             [&](const CTASQuery &q)
                             { queryJson = q.toJSON(); queryType = "CTASQuery"; },
                             [&](const UpdateQuery &q)
                             { queryJson = q.toJSON(); queryType = "UpdateQuery"; },
                             [&](const DeleteQuery &q)
                             { queryJson = q.toJSON(); queryType = "DeleteQuery"; },
                             [&](const DropTableQuery &q)
                             { queryJson = q.toJSON(); queryType = "DropTableQuery"; },
                             [&](const TruncateTableQuery &q)
                             { queryJson = q.toJSON(); queryType = "TruncateTableQuery"; }},
                   query);

        return json{
            {"unit_select", {{"query_type", queryType}, {"query_data", queryJson}, {"target_type", targetTypeToString(targetType)}, {"name", name}, {"quoted", quoted}, {"parameter_variables", parameterVariables}}}};
    }

    std::expected<UnitSelect, std::string> UnitSelect::fromJSON(const json &j)
    {
        const json &data = j.contains("unit_select") ? j["unit_select"] : j;
        try
        {
            UnitSelect us;
            us.name = data.at("name").get<std::string>();
            us.quoted = data.value("quoted", false);
            us.parameterVariables = data.value("parameter_variables", std::vector<std::string>{});

            auto typeRes = stringToTargetType(data.at("target_type").get<std::string>());
            if (!typeRes)
                return std::unexpected("UnitSelect::fromJSON -> " + typeRes.error());
            us.targetType = *typeRes;

            std::string queryType = data.at("query_type").get<std::string>();
            const json &queryData = data.at("query_data");

            // Comparaison stricte et tolérante à la casse pour chaque type du variant
            if (queryType == "SelectQuery" || queryType == "selectquery")
            {
                auto res = SelectQuery::fromJSON(queryData);
                if (!res)
                    return std::unexpected("UnitSelect::fromJSON (Select) -> " + res.error());
                us.query = std::move(*res);
            }
            else if (queryType == "InsertQuery" || queryType == "insertquery")
            {
                auto res = InsertQuery::fromJSON(queryData);
                if (!res)
                    return std::unexpected("UnitSelect::fromJSON (Insert) -> " + res.error());
                us.query = std::move(*res);
            }
            else if (queryType == "CTASQuery" || queryType == "ctasquery")
            {
                auto res = CTASQuery::fromJSON(queryData);
                if (!res)
                    return std::unexpected("UnitSelect::fromJSON (CTAS) -> " + res.error());
                us.query = std::move(*res);
            }
            else if (queryType == "UpdateQuery" || queryType == "updatequery")
            {
                auto res = UpdateQuery::fromJSON(queryData);
                if (!res)
                    return std::unexpected("UnitSelect::fromJSON (Update) -> " + res.error());
                us.query = std::move(*res);
            }
            else if (queryType == "DeleteQuery" || queryType == "deletequery")
            {
                auto res = DeleteQuery::fromJSON(queryData);
                if (!res)
                    return std::unexpected("UnitSelect::fromJSON (Delete) -> " + res.error());
                us.query = std::move(*res);
            }
            else if (queryType == "DropTableQuery" || queryType == "droptablequery")
            {
                auto res = DropTableQuery::fromJSON(queryData);
                if (!res)
                    return std::unexpected("UnitSelect::fromJSON (DropTable) -> " + res.error());
                us.query = std::move(*res);
            }
            else if (queryType == "TruncateTableQuery" || queryType == "truncatetablequery")
            {
                auto res = TruncateTableQuery::fromJSON(queryData);
                if (!res)
                    return std::unexpected("UnitSelect::fromJSON (TruncateTable) -> " + res.error());
                us.query = std::move(*res);
            }
            else
            {
                return std::unexpected("UnitSelect::fromJSON -> Type de requête inconnu: " + queryType);
            }

            return us;
        }
        catch (const std::exception &e)
        {
            return std::unexpected(std::string("UnitSelect::fromJSON failed: ") + e.what());
        }
    }

    // On transforme le variant interne en une requête de création de table (CTAS)
    void UnitSelect::convertToCTAS(const SelectQuery &selectQuery)
    {
        this->targetType = TargetType::Table;

        cppsqlx::CTASQuery ctas;
        ctas.createTable(this->name)
            .select(selectQuery)
            .setQuoted(this->quoted);

        this->query = std::move(ctas); // Le variant passe à l'index 2 (CTASQuery)
    }

    // On transforme le variant interne en une requête d'insertion (INSERT INTO ... SELECT)
    void UnitSelect::convertToInsert(const SelectQuery &selectQuery)
    {
        this->targetType = TargetType::Table;
        cppsqlx::InsertQuery insert;
        insert.into(this->name)
            .select(selectQuery)
            .setQuoted(this->quoted);

        this->query = std::move(insert); // Le variant passe à l'index 1 (InsertQuery)
    }

    void UnitSelect::convertToDropTable(bool ifExists)
    {
        this->targetType = TargetType::Table;

        cppsqlx::DropTableQuery drop;
        if (auto dot = this->name.find('.'); dot != std::string::npos)
        {
            drop = cppsqlx::DropTableQuery(this->name.substr(dot + 1));
            drop.schema(this->name.substr(0, dot));
        }
        else
        {
            drop = cppsqlx::DropTableQuery(this->name);
        }

        drop.setIfExists(ifExists);
        this->query = std::move(drop);
    }

    void UnitSelect::convertToTruncateTable(bool restartIdentity, bool cascade)
    {
        this->targetType = TargetType::Table;

        cppsqlx::TruncateTableQuery truncate;
        if (auto dot = this->name.find('.'); dot != std::string::npos)
        {
            truncate.schema(this->name.substr(0, dot))
                    .table(this->name.substr(dot + 1));
        }
        else
        {
            truncate.table(this->name);
        }

        truncate.setRestartIdentity(restartIdentity)
                .setCascade(cascade);
        this->query = std::move(truncate);
    }

} // namespace cppsqlx
