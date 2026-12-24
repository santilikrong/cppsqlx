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

#include "cppsqlx/statement.hpp"
#include "odbc_helpers.hpp"

#include <cctype>
#include <cstring>
#include <libpq-fe.h>
#include <map>
#include <sql.h>
#include <sqlext.h>
#include <utility>

namespace cppsqlx {

namespace {

struct ScopedOdbcStmt {
    SQLHSTMT handle = SQL_NULL_HSTMT;

    ~ScopedOdbcStmt() {
        if (handle != SQL_NULL_HSTMT) {
            SQLFreeHandle(SQL_HANDLE_STMT, handle);
        }
    }
};

// Translates PostgreSQL-style $1, $2 placeholders outside quotes into ODBC '?' placeholders
// when the query doesn't already use '?'.
std::expected<std::pair<std::string, std::vector<std::string>>, std::string>
prepareOdbcParameters(const std::string& sql, const std::vector<std::string>& params) {
    bool hasQuestionMark = false;
    bool hasDollarParam = false;
    bool inSingleQuote = false;
    bool inDoubleQuote = false;

    for (size_t i = 0; i < sql.size(); ++i) {
        char c = sql[i];
        if (c == '\'' && !inDoubleQuote) {
            if (inSingleQuote && i + 1 < sql.size() && sql[i + 1] == '\'') {
                ++i;
                continue;
            }
            inSingleQuote = !inSingleQuote;
        } else if (c == '"' && !inSingleQuote) {
            if (inDoubleQuote && i + 1 < sql.size() && sql[i + 1] == '"') {
                ++i;
                continue;
            }
            inDoubleQuote = !inDoubleQuote;
        } else if (!inSingleQuote && !inDoubleQuote) {
            if (c == '?') {
                hasQuestionMark = true;
            } else if (c == '$' && i + 1 < sql.size() && std::isdigit(static_cast<unsigned char>(sql[i + 1]))) {
                hasDollarParam = true;
            }
        }
    }

    if (hasQuestionMark || !hasDollarParam) {
        return std::pair{sql, params};
    }

    std::string rewritten;
    rewritten.reserve(sql.size());
    std::vector<std::string> orderedParams;

    inSingleQuote = false;
    inDoubleQuote = false;
    for (size_t i = 0; i < sql.size(); ++i) {
        char c = sql[i];
        if (c == '\'' && !inDoubleQuote) {
            rewritten.push_back(c);
            if (inSingleQuote && i + 1 < sql.size() && sql[i + 1] == '\'') {
                rewritten.push_back(sql[++i]);
                continue;
            }
            inSingleQuote = !inSingleQuote;
        } else if (c == '"' && !inSingleQuote) {
            rewritten.push_back(c);
            if (inDoubleQuote && i + 1 < sql.size() && sql[i + 1] == '"') {
                rewritten.push_back(sql[++i]);
                continue;
            }
            inDoubleQuote = !inDoubleQuote;
        } else if (!inSingleQuote && !inDoubleQuote &&
                   c == '$' && i + 1 < sql.size() && std::isdigit(static_cast<unsigned char>(sql[i + 1]))) {
            size_t j = i + 1;
            size_t idx = 0;
            while (j < sql.size() && std::isdigit(static_cast<unsigned char>(sql[j]))) {
                idx = idx * 10 + static_cast<size_t>(sql[j] - '0');
                ++j;
            }
            if (idx == 0 || idx > params.size()) {
                return std::unexpected("Parameter placeholder $" + std::to_string(idx) + " out of range");
            }
            rewritten.push_back('?');
            orderedParams.push_back(params[idx - 1]);
            i = j - 1;
        } else {
            rewritten.push_back(c);
        }
    }

    return std::pair{std::move(rewritten), std::move(orderedParams)};
}

std::expected<void, std::string> bindStringParameters(
    SQLHSTMT hstmt,
    const std::vector<std::string>& params,
    std::vector<SQLLEN>& indicators) {
    indicators.assign(params.size(), SQL_NTS);
    for (size_t i = 0; i < params.size(); ++i) {
        SQLRETURN bindRc = SQLBindParameter(
            hstmt,
            static_cast<SQLUSMALLINT>(i + 1),
            SQL_PARAM_INPUT,
            SQL_C_CHAR,
            SQL_VARCHAR,
            params[i].size(),
            0,
            const_cast<char*>(params[i].c_str()),
            static_cast<SQLLEN>(params[i].size() + 1),
            &indicators[i]);
        if (!SQL_SUCCEEDED(bindRc)) {
            return std::unexpected("ODBC SQLBindParameter failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, hstmt));
        }
    }
    return {};
}

std::expected<Resultset, std::string> collectOdbcResultset(SQLHSTMT hstmt) {
    SQLSMALLINT numCols = 0;
    SQLRETURN rc = SQLNumResultCols(hstmt, &numCols);
    if (!SQL_SUCCEEDED(rc)) {
        return std::unexpected("ODBC SQLNumResultCols failed: " +
                               detail::getOdbcError(SQL_HANDLE_STMT, hstmt));
    }

    OdbcResultData data;
    if (numCols <= 0) {
        return Resultset(std::move(data));
    }

    data.columns.reserve(static_cast<size_t>(numCols));
    for (SQLSMALLINT col = 1; col <= numCols; ++col) {
        SQLCHAR colName[256] = {};
        SQLSMALLINT nameLen = 0;
        SQLSMALLINT dataType = 0;
        SQLULEN colSize = 0;
        SQLSMALLINT decDigits = 0;
        SQLSMALLINT nullable = SQL_NULLABLE_UNKNOWN;

        rc = SQLDescribeCol(hstmt, col, colName, sizeof(colName), &nameLen,
                            &dataType, &colSize, &decDigits, &nullable);
        if (!SQL_SUCCEEDED(rc)) {
            return std::unexpected("ODBC SQLDescribeCol failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, hstmt));
        }

        OdbcColumnInfo colInfo;
        colInfo.name = reinterpret_cast<const char*>(colName);
        colInfo.dataType = detail::sqlTypeToString(dataType, colSize, decDigits);
        colInfo.nullable = (nullable != SQL_NO_NULLS);
        data.columns.push_back(std::move(colInfo));
    }

    while (true) {
        rc = SQLFetch(hstmt);
        if (rc == SQL_NO_DATA) {
            break;
        }
        if (!SQL_SUCCEEDED(rc)) {
            return std::unexpected("ODBC SQLFetch failed: " +
                                   detail::getOdbcError(SQL_HANDLE_STMT, hstmt));
        }

        std::vector<std::optional<std::string>> row;
        row.reserve(static_cast<size_t>(numCols));

        for (SQLSMALLINT col = 1; col <= numCols; ++col) {
            std::string cellValue;
            bool isNull = false;

            char buffer[4096];
            while (true) {
                SQLLEN indicator = 0;
                rc = SQLGetData(hstmt, static_cast<SQLUSMALLINT>(col), SQL_C_CHAR,
                                buffer, sizeof(buffer), &indicator);

                if (rc == SQL_NO_DATA) {
                    break;
                }
                if (!SQL_SUCCEEDED(rc)) {
                    return std::unexpected("ODBC SQLGetData failed: " +
                                           detail::getOdbcError(SQL_HANDLE_STMT, hstmt));
                }
                if (indicator == SQL_NULL_DATA) {
                    isNull = true;
                    break;
                }

                if (rc == SQL_SUCCESS_WITH_INFO) {
                    cellValue.append(buffer, sizeof(buffer) - 1);
                    continue;
                }

                if (indicator >= 0 && static_cast<size_t>(indicator) < sizeof(buffer)) {
                    cellValue.append(buffer, static_cast<size_t>(indicator));
                } else {
                    cellValue.append(buffer);
                }
                break;
            }

            if (isNull) {
                row.emplace_back(std::nullopt);
            } else {
                row.emplace_back(std::move(cellValue));
            }
        }

        data.rows.push_back(std::move(row));
    }

    return Resultset(std::move(data));
}

} // namespace

struct Statement::Impl {
    BackendType backend_ = BackendType::POSTGRESQL_LIBPQ;
    PGconn* pg_conn_ = nullptr;
    SQLHDBC odbc_dbc_ = SQL_NULL_HDBC;
    std::map<std::string, SQLHSTMT> preparedStmts_;

    ~Impl() {
        for (auto& [name, hstmt] : preparedStmts_) {
            if (hstmt != SQL_NULL_HSTMT) {
                SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
            }
        }
        preparedStmts_.clear();
    }
};

Statement::Statement(PGconn* conn)
    : impl_(std::make_unique<Impl>()) {
    impl_->backend_ = BackendType::POSTGRESQL_LIBPQ;
    impl_->pg_conn_ = conn;
}

Statement::Statement(void* odbcDbcHandle, BackendType backend)
    : impl_(std::make_unique<Impl>()) {
    impl_->backend_ = backend;
    impl_->odbc_dbc_ = static_cast<SQLHDBC>(odbcDbcHandle);
}

Statement::~Statement() = default;
Statement::Statement(Statement&&) noexcept = default;
Statement& Statement::operator=(Statement&&) noexcept = default;

std::expected<void, std::string> Statement::executeUpdate(const std::string& sql) {
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ) {
        if (!impl_->pg_conn_) return std::unexpected("Statement error: No active database connection.");

        PGresult* res = PQexec(impl_->pg_conn_, sql.c_str());
        ExecStatusType status = PQresultStatus(res);

        if (status != PGRES_COMMAND_OK && status != PGRES_TUPLES_OK) {
            std::string err = PQerrorMessage(impl_->pg_conn_);
            PQclear(res);
            return std::unexpected(err);
        }

        PQclear(res);
        return {};
    }

    if (impl_->odbc_dbc_ == SQL_NULL_HDBC)
        return std::unexpected("Statement error: No active ODBC database connection.");

    ScopedOdbcStmt stmt;
    SQLRETURN rc = SQLAllocHandle(SQL_HANDLE_STMT, impl_->odbc_dbc_, &stmt.handle);
    if (!SQL_SUCCEEDED(rc)) {
        return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                               detail::getOdbcError(SQL_HANDLE_DBC, impl_->odbc_dbc_));
    }

    rc = SQLExecDirect(stmt.handle,
                       reinterpret_cast<SQLCHAR*>(const_cast<char*>(sql.c_str())),
                       SQL_NTS);
    if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA) {
        return std::unexpected("ODBC executeUpdate failed: " +
                               detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
    }

    return {};
}

std::expected<Resultset, std::string> Statement::execute(const std::string& sql) {
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ) {
        if (!impl_->pg_conn_) return std::unexpected("Statement error: No active database connection.");

        PGresult* res = PQexec(impl_->pg_conn_, sql.c_str());
        ExecStatusType status = PQresultStatus(res);

        if (status != PGRES_TUPLES_OK && status != PGRES_COMMAND_OK) {
            std::string err = PQerrorMessage(impl_->pg_conn_);
            PQclear(res);
            return std::unexpected(err);
        }

        return Resultset(res);
    }

    if (impl_->odbc_dbc_ == SQL_NULL_HDBC)
        return std::unexpected("Statement error: No active ODBC database connection.");

    ScopedOdbcStmt stmt;
    SQLRETURN rc = SQLAllocHandle(SQL_HANDLE_STMT, impl_->odbc_dbc_, &stmt.handle);
    if (!SQL_SUCCEEDED(rc)) {
        return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                               detail::getOdbcError(SQL_HANDLE_DBC, impl_->odbc_dbc_));
    }

    rc = SQLExecDirect(stmt.handle,
                       reinterpret_cast<SQLCHAR*>(const_cast<char*>(sql.c_str())),
                       SQL_NTS);
    if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA) {
        return std::unexpected("ODBC execute failed: " +
                               detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
    }

    return collectOdbcResultset(stmt.handle);
}

std::expected<Resultset, std::string> Statement::execute(const std::string& sql, const std::vector<std::string>& params) {
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ) {
        if (!impl_->pg_conn_) return std::unexpected("Statement error: No active database connection.");

        std::vector<const char*> paramValues;
        paramValues.reserve(params.size());
        for (const auto& param : params)
            paramValues.push_back(param.c_str());

        PGresult* res = PQexecParams(impl_->pg_conn_, sql.c_str(), static_cast<int>(params.size()), nullptr,
                                     paramValues.data(), nullptr, nullptr, 0);
        if (!res)
            return std::unexpected(PQerrorMessage(impl_->pg_conn_));

        const ExecStatusType status = PQresultStatus(res);
        if (status != PGRES_TUPLES_OK && status != PGRES_COMMAND_OK) {
            std::string err = PQerrorMessage(impl_->pg_conn_);
            PQclear(res);
            return std::unexpected(err);
        }
        return Resultset(res);
    }

    if (impl_->odbc_dbc_ == SQL_NULL_HDBC)
        return std::unexpected("Statement error: No active ODBC database connection.");

    auto normalized = prepareOdbcParameters(sql, params);
    if (!normalized) {
        return std::unexpected(normalized.error());
    }
    const auto& [odbcSql, orderedParams] = *normalized;

    ScopedOdbcStmt stmt;
    SQLRETURN rc = SQLAllocHandle(SQL_HANDLE_STMT, impl_->odbc_dbc_, &stmt.handle);
    if (!SQL_SUCCEEDED(rc)) {
        return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                               detail::getOdbcError(SQL_HANDLE_DBC, impl_->odbc_dbc_));
    }

    rc = SQLPrepare(stmt.handle,
                    reinterpret_cast<SQLCHAR*>(const_cast<char*>(odbcSql.c_str())),
                    SQL_NTS);
    if (!SQL_SUCCEEDED(rc)) {
        return std::unexpected("ODBC SQLPrepare failed: " +
                               detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
    }

    std::vector<SQLLEN> indicators;
    if (auto bindRes = bindStringParameters(stmt.handle, orderedParams, indicators); !bindRes) {
        return std::unexpected(bindRes.error());
    }

    rc = SQLExecute(stmt.handle);
    if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA) {
        return std::unexpected("ODBC SQLExecute failed: " +
                               detail::getOdbcError(SQL_HANDLE_STMT, stmt.handle));
    }

    return collectOdbcResultset(stmt.handle);
}

std::expected<void, std::string> Statement::prepareStatement(const std::string& stmtName, const std::string& sql, int paramCount) {
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ) {
        if (!impl_->pg_conn_) return std::unexpected("Statement error: No active database connection.");

        PGresult* res = PQprepare(impl_->pg_conn_, stmtName.c_str(), sql.c_str(), paramCount, nullptr);
        if (PQresultStatus(res) != PGRES_COMMAND_OK) {
            std::string err = PQerrorMessage(impl_->pg_conn_);
            PQclear(res);
            return std::unexpected(err);
        }

        PQclear(res);
        return {};
    }

    if (impl_->odbc_dbc_ == SQL_NULL_HDBC)
        return std::unexpected("Statement error: No active ODBC database connection.");

    if (auto it = impl_->preparedStmts_.find(stmtName); it != impl_->preparedStmts_.end()) {
        if (it->second != SQL_NULL_HSTMT) {
            SQLFreeHandle(SQL_HANDLE_STMT, it->second);
        }
        impl_->preparedStmts_.erase(it);
    }

    SQLHSTMT hstmt = SQL_NULL_HSTMT;
    SQLRETURN rc = SQLAllocHandle(SQL_HANDLE_STMT, impl_->odbc_dbc_, &hstmt);
    if (!SQL_SUCCEEDED(rc)) {
        return std::unexpected("ODBC SQLAllocHandle(STMT) failed: " +
                               detail::getOdbcError(SQL_HANDLE_DBC, impl_->odbc_dbc_));
    }

    rc = SQLPrepare(hstmt,
                    reinterpret_cast<SQLCHAR*>(const_cast<char*>(sql.c_str())),
                    SQL_NTS);
    if (!SQL_SUCCEEDED(rc)) {
        std::string err = detail::getOdbcError(SQL_HANDLE_STMT, hstmt);
        SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
        return std::unexpected("ODBC SQLPrepare failed: " + err);
    }

    impl_->preparedStmts_[stmtName] = hstmt;
    return {};
}

std::expected<void, std::string> Statement::executePrepared(const std::string& stmtName, const std::vector<std::string>& params) {
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ) {
        if (!impl_->pg_conn_) return std::unexpected("Statement error: No active database connection.");

        std::vector<const char*> paramValues;
        paramValues.reserve(params.size());
        for (const auto& param : params) {
            paramValues.push_back(param.c_str());
        }

        PGresult* res = PQexecPrepared(
            impl_->pg_conn_,
            stmtName.c_str(),
            static_cast<int>(params.size()),
            paramValues.data(),
            nullptr,
            nullptr,
            0);

        ExecStatusType status = PQresultStatus(res);
        if (status != PGRES_COMMAND_OK && status != PGRES_TUPLES_OK) {
            std::string err = PQerrorMessage(impl_->pg_conn_);
            PQclear(res);
            return std::unexpected(err);
        }

        PQclear(res);
        return {};
    }

    if (impl_->odbc_dbc_ == SQL_NULL_HDBC)
        return std::unexpected("Statement error: No active ODBC database connection.");

    auto it = impl_->preparedStmts_.find(stmtName);
    if (it == impl_->preparedStmts_.end() || it->second == SQL_NULL_HSTMT) {
        return std::unexpected("ODBC prepared statement '" + stmtName + "' not found.");
    }

    SQLHSTMT hstmt = it->second;
    SQLFreeStmt(hstmt, SQL_CLOSE);
    SQLFreeStmt(hstmt, SQL_RESET_PARAMS);

    std::vector<SQLLEN> indicators;
    if (auto bindRes = bindStringParameters(hstmt, params, indicators); !bindRes) {
        return bindRes;
    }

    SQLRETURN rc = SQLExecute(hstmt);
    if (!SQL_SUCCEEDED(rc) && rc != SQL_NO_DATA) {
        return std::unexpected("ODBC SQLExecute failed: " +
                               detail::getOdbcError(SQL_HANDLE_STMT, hstmt));
    }

    SQLFreeStmt(hstmt, SQL_CLOSE);
    return {};
}

std::expected<void, std::string> Statement::executeBatch(const std::vector<std::string>& sqlStatements) {
    if (impl_->backend_ == BackendType::POSTGRESQL_LIBPQ && !impl_->pg_conn_)
        return std::unexpected("Statement error: No active database connection.");
    if (impl_->backend_ == BackendType::ODBC && impl_->odbc_dbc_ == SQL_NULL_HDBC)
        return std::unexpected("Statement error: No active ODBC database connection.");

    for (const auto& sql : sqlStatements) {
        auto result = executeUpdate(sql);
        if (!result) {
            return result;
        }
    }
    return {};
}

} // namespace cppsqlx
