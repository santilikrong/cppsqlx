#include "cppsqlx/statement.hpp"
#include "cppsqlx/resultset.hpp"
#include "odbc_helpers.hpp"

#include <algorithm>
#include <libpq-fe.h>
#include <set>
#include <sql.h>
#include <sqlext.h>
#include <sstream>
#include <cppsqlx/databasemetadata.hpp>

namespace cppsqlx
{

namespace
{
    struct ScopedStmt
    {
        SQLHSTMT handle = SQL_NULL_HSTMT;
        ~ScopedStmt()
        {
            if (handle != SQL_NULL_HSTMT)
            {
                SQLFreeHandle(SQL_HANDLE_STMT, handle);
            }
        }
    };

    std::string getColString(SQLHSTMT hstmt, SQLUSMALLINT col)
    {
        SQLCHAR buf[512] = {};
        SQLLEN ind = 0;
        SQLRETURN rc = SQLGetData(hstmt, col, SQL_C_CHAR, buf, sizeof(buf), &ind);
        if (SQL_SUCCEEDED(rc) && ind != SQL_NULL_DATA)
        {
            return reinterpret_cast<const char*>(buf);
        }
        return "";
    }

    SQLINTEGER getColInt(SQLHSTMT hstmt, SQLUSMALLINT col, SQLINTEGER fallback = 0)
    {
        SQLINTEGER val = fallback;
        SQLLEN ind = 0;
        SQLRETURN rc = SQLGetData(hstmt, col, SQL_C_SLONG, &val, sizeof(val), &ind);
        if (SQL_SUCCEEDED(rc) && ind != SQL_NULL_DATA)
        {
            return val;
        }
        return fallback;
    }
} // namespace

std::expected<std::vector<std::string>, std::string> DatabaseMetadata::getSchemas() const
{
    if (!connection_ || !connection_->isConnected()) {
        return std::unexpected("DatabaseMetadata error: Active database connection required.");
    }

    if (connection_->backend() == BackendType::ODBC)
    {
        SQLHDBC hdbc = static_cast<SQLHDBC>(connection_->odbcHandle());
        ScopedStmt stmt;
        if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &stmt.handle)))
        {
            return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_DBC, hdbc));
        }

        SQLCHAR empty[] = "";
        SQLCHAR pct[] = "%";
        SQLRETURN rc = SQLTables(stmt.handle,
                                 empty, SQL_NTS,
                                 pct, SQL_NTS,
                                 empty, SQL_NTS,
                                 nullptr, 0);
        if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA)
        {
            return std::unexpected("ODBC SQLTables(schemas) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
        }

        std::set<std::string> uniqueSchemas;
        while (SQL_SUCCEEDED(SQLFetch(stmt.handle)))
        {
            std::string schemaName = getColString(stmt.handle, 2); // TABLE_SCHEM
            if (!schemaName.empty() &&
                schemaName.rfind("pg_", 0) != 0 &&
                schemaName != "information_schema")
            {
                uniqueSchemas.insert(std::move(schemaName));
            }
        }
        return std::vector<std::string>(uniqueSchemas.begin(), uniqueSchemas.end());
    }

    auto stmt = connection_->createStatement();
    if (!stmt) return std::unexpected("DatabaseMetadata error: Failed to create statement context.");

    std::string sql = "SELECT schema_name FROM information_schema.schemata "
                      "WHERE schema_name NOT LIKE 'pg_%' AND schema_name <> 'information_schema' "
                      "ORDER BY schema_name;";

    auto res = stmt->execute(sql);
    if (!res) return std::unexpected(res.error());

    std::vector<std::string> schemas;
    for (int i = 0; i < res->rows(); ++i) {
        schemas.push_back(res->fetch(i, 0).value_or(""));
    }

    return schemas;
}

std::expected<std::vector<std::string>, std::string> DatabaseMetadata::getTables(const std::string& schema) const
{
    if (!connection_ || !connection_->isConnected()) {
        return std::unexpected("DatabaseMetadata error: Active database connection required.");
    }

    if (connection_->backend() == BackendType::ODBC)
    {
        SQLHDBC hdbc = static_cast<SQLHDBC>(connection_->odbcHandle());
        ScopedStmt stmt;
        if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &stmt.handle)))
        {
            return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_DBC, hdbc));
        }

        SQLCHAR pct[] = "%";
        SQLCHAR tableType[] = "TABLE";
        SQLRETURN rc = SQLTables(
            stmt.handle,
            nullptr, 0,
            schema.empty() ? nullptr : reinterpret_cast<SQLCHAR*>(const_cast<char*>(schema.c_str())),
            schema.empty() ? 0 : SQL_NTS,
            pct, SQL_NTS,
            tableType, SQL_NTS);

        if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA)
        {
            return std::unexpected("ODBC SQLTables(TABLE) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
        }

        std::vector<std::string> tables;
        while (SQL_SUCCEEDED(SQLFetch(stmt.handle)))
        {
            std::string name = getColString(stmt.handle, 3); // TABLE_NAME
            if (!name.empty()) tables.push_back(std::move(name));
        }
        std::sort(tables.begin(), tables.end());
        return tables;
    }

    auto stmt = connection_->createStatement();
    if (!stmt) return std::unexpected("DatabaseMetadata error: Failed to create statement context.");

    std::ostringstream sql;
    sql << "SELECT table_name FROM information_schema.tables "
        << "WHERE table_schema = '" << schema << "' AND table_type = 'BASE TABLE' "
        << "ORDER BY table_name;";

    auto res = stmt->execute(sql.str());
    if (!res) return std::unexpected(res.error());

    std::vector<std::string> tables;
    for (int i = 0; i < res->rows(); ++i) {
        tables.push_back(res->fetch(i, 0).value_or(""));
    }
    return tables;
}

std::expected<std::vector<std::string>, std::string> DatabaseMetadata::getViews(const std::string& schema) const
{
    if (!connection_ || !connection_->isConnected()) {
        return std::unexpected("DatabaseMetadata error: Active database connection required.");
    }

    if (connection_->backend() == BackendType::ODBC)
    {
        SQLHDBC hdbc = static_cast<SQLHDBC>(connection_->odbcHandle());
        ScopedStmt stmt;
        if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &stmt.handle)))
        {
            return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_DBC, hdbc));
        }

        SQLCHAR pct[] = "%";
        SQLCHAR viewType[] = "VIEW";
        SQLRETURN rc = SQLTables(
            stmt.handle,
            nullptr, 0,
            schema.empty() ? nullptr : reinterpret_cast<SQLCHAR*>(const_cast<char*>(schema.c_str())),
            schema.empty() ? 0 : SQL_NTS,
            pct, SQL_NTS,
            viewType, SQL_NTS);

        if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA)
        {
            return std::unexpected("ODBC SQLTables(VIEW) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
        }

        std::vector<std::string> views;
        while (SQL_SUCCEEDED(SQLFetch(stmt.handle)))
        {
            std::string name = getColString(stmt.handle, 3); // TABLE_NAME
            if (!name.empty()) views.push_back(std::move(name));
        }
        std::sort(views.begin(), views.end());
        return views;
    }

    auto stmt = connection_->createStatement();
    if (!stmt) return std::unexpected("DatabaseMetadata error: Failed to create statement context.");

    std::ostringstream sql;
    sql << "SELECT table_name FROM information_schema.tables "
        << "WHERE table_schema = '" << schema << "' AND table_type = 'VIEW' "
        << "ORDER BY table_name;";

    auto res = stmt->execute(sql.str());
    if (!res) return std::unexpected(res.error());

    std::vector<std::string> views;
    for (int i = 0; i < res->rows(); ++i) {
        views.push_back(res->fetch(i, 0).value_or(""));
    }
    return views;
}

std::expected<std::vector<ColumnMetadata>, std::string> DatabaseMetadata::getTableStructure(const std::string& tableName, const std::string& schema) const
{
    if (!connection_ || !connection_->isConnected()) {
        return std::unexpected("DatabaseMetadata error: Active database connection required.");
    }

    if (connection_->backend() == BackendType::ODBC)
    {
        SQLHDBC hdbc = static_cast<SQLHDBC>(connection_->odbcHandle());

        std::set<std::string> pkCols;
        {
            ScopedStmt pkStmt;
            if (SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &pkStmt.handle)))
            {
                SQLRETURN pkRc = SQLPrimaryKeys(
                    pkStmt.handle,
                    nullptr, 0,
                    schema.empty() ? nullptr : reinterpret_cast<SQLCHAR*>(const_cast<char*>(schema.c_str())),
                    schema.empty() ? 0 : SQL_NTS,
                    reinterpret_cast<SQLCHAR*>(const_cast<char*>(tableName.c_str())),
                    SQL_NTS);
                if (SQL_SUCCEEDED(pkRc))
                {
                    while (SQL_SUCCEEDED(SQLFetch(pkStmt.handle)))
                    {
                        std::string pkName = getColString(pkStmt.handle, 4); // COLUMN_NAME
                        if (!pkName.empty()) pkCols.insert(std::move(pkName));
                    }
                }
            }
        }

        ScopedStmt colStmt;
        if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &colStmt.handle)))
        {
            return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_DBC, hdbc));
        }

        SQLCHAR pct[] = "%";
        SQLRETURN rc = SQLColumns(
            colStmt.handle,
            nullptr, 0,
            schema.empty() ? nullptr : reinterpret_cast<SQLCHAR*>(const_cast<char*>(schema.c_str())),
            schema.empty() ? 0 : SQL_NTS,
            reinterpret_cast<SQLCHAR*>(const_cast<char*>(tableName.c_str())),
            SQL_NTS,
            pct, SQL_NTS);

        if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA)
        {
            return std::unexpected("ODBC SQLColumns failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, colStmt.handle));
        }

        std::vector<ColumnMetadata> columns;
        while (SQL_SUCCEEDED(SQLFetch(colStmt.handle)))
        {
            ColumnMetadata col;
            col.name = getColString(colStmt.handle, 4);
            std::string typeName = getColString(colStmt.handle, 6);
            SQLINTEGER colSize = getColInt(colStmt.handle, 7, 0);
            SQLINTEGER decDigits = getColInt(colStmt.handle, 9, 0);
            SQLINTEGER nullable = getColInt(colStmt.handle, 11, SQL_NULLABLE_UNKNOWN);

            if (colSize > 0 && (typeName.find("char") != std::string::npos ||
                                typeName.find("CHAR") != std::string::npos))
            {
                col.dataType = typeName + "(" + std::to_string(colSize) + ")";
            }
            else if (colSize > 0 && decDigits > 0 &&
                     (typeName.find("num") != std::string::npos ||
                      typeName.find("dec") != std::string::npos ||
                      typeName.find("NUM") != std::string::npos ||
                      typeName.find("DEC") != std::string::npos))
            {
                col.dataType = typeName + "(" + std::to_string(colSize) + "," + std::to_string(decDigits) + ")";
            }
            else
            {
                col.dataType = std::move(typeName);
            }

            col.isNullable = (nullable != SQL_NO_NULLS);
            col.isPrimaryKey = pkCols.contains(col.name);
            columns.push_back(std::move(col));
        }

        return columns;
    }

    auto stmt = connection_->createStatement();
    if (!stmt) return std::unexpected("DatabaseMetadata error: Failed to create statement context.");

    std::ostringstream sql;
    sql << "SELECT c.column_name, "
        << "  CASE "
        << "    WHEN c.character_maximum_length IS NOT NULL THEN c.data_type || '(' || c.character_maximum_length || ')' "
        << "    WHEN c.numeric_precision IS NOT NULL AND c.numeric_scale IS NOT NULL AND c.data_type <> 'integer' THEN c.data_type || '(' || c.numeric_precision || ',' || c.numeric_scale || ')' "
        << "    ELSE c.data_type "
        << "  END as formatted_type, "
        << "  c.is_nullable, "
        << "  COALESCE((SELECT 'YES' FROM information_schema.table_constraints tc "
        << "    JOIN information_schema.key_column_usage kcu ON tc.constraint_name = kcu.constraint_name "
        << "    WHERE tc.constraint_type = 'PRIMARY KEY' AND tc.table_schema = c.table_schema "
        << "    AND tc.table_name = c.table_name AND kcu.column_name = c.column_name LIMIT 1), 'NO') as is_pk "
        << "FROM information_schema.columns c "
        << "WHERE c.table_schema = '" << schema << "' AND c.table_name = '" << tableName << "' "
        << "ORDER BY c.ordinal_position;";

    auto res = stmt->execute(sql.str());
    if (!res) return std::unexpected(res.error());

    std::vector<ColumnMetadata> columns;
    for (int i = 0; i < res->rows(); ++i) {
        ColumnMetadata col;
        col.name = res->fetch(i, 0).value_or("");
        col.dataType = res->fetch(i, 1).value_or("");
        col.isNullable = (res->fetch(i, 2).value_or("") == "YES");
        col.isPrimaryKey = (res->fetch(i, 3).value_or("") == "YES");
        columns.push_back(std::move(col));
    }

    return columns;
}

std::expected<std::vector<ColumnMetadata>, std::string> DatabaseMetadata::getQueryStructure(const std::string& selectSql) const
{
    if (!connection_ || !connection_->isConnected())
    {
        return std::unexpected("Connexion base de données inactive pour l'introspection de la requête.");
    }

    if (connection_->backend() == BackendType::ODBC)
    {
        SQLHDBC hdbc = static_cast<SQLHDBC>(connection_->odbcHandle());
        ScopedStmt stmt;
        if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &stmt.handle)))
        {
            return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                                   detail::getOdbcError(SQL_HANDLE_DBC, hdbc));
        }

        SQLRETURN rc = SQLPrepare(
            stmt.handle,
            reinterpret_cast<SQLCHAR*>(const_cast<char*>(selectSql.c_str())),
            SQL_NTS);
        if (!SQL_SUCCEEDED(rc))
        {
            return std::unexpected("Erreur SQL ODBC lors de l'introspection : " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
        }

        SQLSMALLINT numCols = 0;
        rc = SQLNumResultCols(stmt.handle, &numCols);
        if (!SQL_SUCCEEDED(rc))
        {
            return std::unexpected("ODBC SQLNumResultCols failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
        }

        std::vector<ColumnMetadata> columns;
        columns.reserve(static_cast<size_t>(numCols > 0 ? numCols : 0));

        for (SQLSMALLINT i = 1; i <= numCols; ++i)
        {
            SQLCHAR colName[256] = {};
            SQLSMALLINT nameLen = 0;
            SQLSMALLINT dataType = 0;
            SQLULEN colSize = 0;
            SQLSMALLINT decDigits = 0;
            SQLSMALLINT nullable = SQL_NULLABLE_UNKNOWN;

            rc = SQLDescribeCol(stmt.handle, i, colName, sizeof(colName), &nameLen,
                                &dataType, &colSize, &decDigits, &nullable);
            if (!SQL_SUCCEEDED(rc))
            {
                return std::unexpected("ODBC SQLDescribeCol failed: " +
                                       detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
            }

            ColumnMetadata col;
            col.name = reinterpret_cast<const char*>(colName);
            col.dataType = detail::sqlTypeToString(dataType, colSize, decDigits);
            col.isNullable = (nullable != SQL_NO_NULLS);
            col.isPrimaryKey = false;
            columns.push_back(std::move(col));
        }

        return columns;
    }

    // Exécution avec LIMIT 0 : PostgreSQL planifie la requête sans lire aucune ligne
    std::string probeSql = "SELECT * FROM (" + selectSql + ") AS _dizui_introspect LIMIT 0";
    PGresult* res = PQexec(connection_->get(), probeSql.c_str());

    if (PQresultStatus(res) != PGRES_TUPLES_OK)
    {
        std::string err = PQerrorMessage(connection_->get());
        PQclear(res);
        return std::unexpected("Erreur SQL lors de l'introspection : " + err);
    }

    int numFields = PQnfields(res);
    std::vector<ColumnMetadata> columns;
    columns.reserve(numFields);

    for (int i = 0; i < numFields; ++i)
    {
        ColumnMetadata col;
        col.name = PQfname(res, i);
        col.isNullable = true;
        col.isPrimaryKey = false;

        Oid typeOid = PQftype(res, i);
        int typeMod = PQfmod(res, i);

        // Résolution du nom lisible du type PostgreSQL (ex: "character varying", "numeric", "integer")
        std::string typeQuery = "SELECT pg_catalog.format_type(" + std::to_string(typeOid) + ", " + std::to_string(typeMod) + ")";
        PGresult* typeRes = PQexec(connection_->get(), typeQuery.c_str());
        if (PQresultStatus(typeRes) == PGRES_TUPLES_OK && PQntuples(typeRes) > 0)
        {
            col.dataType = PQgetvalue(typeRes, 0, 0);
        }
        else
        {
            col.dataType = "unknown";
        }
        PQclear(typeRes);

        columns.push_back(std::move(col));
    }

    PQclear(res);
    return columns;
}

} // namespace cppsqlx
