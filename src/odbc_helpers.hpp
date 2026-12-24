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

#ifndef CPPSQLX_SRC_ODBC_HELPERS_HPP
#define CPPSQLX_SRC_ODBC_HELPERS_HPP

#include <sql.h>
#include <sqlext.h>
#include <sstream>
#include <string>

namespace cppsqlx::detail
{

inline std::string getOdbcError(SQLSMALLINT handleType, SQLHANDLE handle)
{
    if (handle == SQL_NULL_HANDLE)
    {
        return "ODBC error: null handle";
    }

    std::ostringstream oss;
    SQLCHAR sqlState[6] = {};
    SQLINTEGER nativeError = 0;
    SQLCHAR msg[1024] = {};
    SQLSMALLINT msgLen = 0;
    SQLSMALLINT recNum = 1;

    while (true)
    {
        SQLRETURN rc = SQLGetDiagRec(handleType,
                                     handle,
                                     recNum,
                                     sqlState,
                                     &nativeError,
                                     msg,
                                     sizeof(msg),
                                     &msgLen);
        if (rc != SQL_SUCCESS && rc != SQL_SUCCESS_WITH_INFO)
        {
            break;
        }
        if (recNum > 1)
        {
            oss << " | ";
        }
        oss << "[" << reinterpret_cast<const char*>(sqlState) << "] "
            << "(" << nativeError << ") "
            << reinterpret_cast<const char*>(msg);
        ++recNum;
    }

    std::string result = oss.str();
    return result.empty() ? "Unknown ODBC error" : result;
}

inline std::string sqlTypeToString(SQLSMALLINT dataType, SQLULEN colSize, SQLSMALLINT decDigits)
{
    switch (dataType)
    {
        case SQL_CHAR:
        case SQL_WCHAR:
            return colSize > 0 ? "char(" + std::to_string(colSize) + ")" : "char";
        case SQL_VARCHAR:
        case SQL_WVARCHAR:
            return colSize > 0 ? "varchar(" + std::to_string(colSize) + ")" : "varchar";
        case SQL_LONGVARCHAR:
        case SQL_WLONGVARCHAR:
            return "text";
        case SQL_SMALLINT:
            return "smallint";
        case SQL_INTEGER:
            return "integer";
        case SQL_BIGINT:
            return "bigint";
        case SQL_TINYINT:
            return "tinyint";
        case SQL_REAL:
            return "real";
        case SQL_FLOAT:
        case SQL_DOUBLE:
            return "double precision";
        case SQL_DECIMAL:
        case SQL_NUMERIC:
            if (colSize > 0)
            {
                return "numeric(" + std::to_string(colSize) + "," + std::to_string(decDigits) + ")";
            }
            return "numeric";
        case SQL_BIT:
            return "boolean";
        case SQL_TYPE_DATE:
        case SQL_DATE:
            return "date";
        case SQL_TYPE_TIME:
        case SQL_TIME:
            return "time";
        case SQL_TYPE_TIMESTAMP:
        case SQL_TIMESTAMP:
            return "timestamp";
        case SQL_BINARY:
        case SQL_VARBINARY:
        case SQL_LONGVARBINARY:
            return "bytea";
        case SQL_GUID:
            return "uuid";
        default:
            return "unknown(" + std::to_string(dataType) + ")";
    }
}

} // namespace cppsqlx::detail

#endif // CPPSQLX_SRC_ODBC_HELPERS_HPP
