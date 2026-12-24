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

#include "cppsqlx/resultset.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <libpq-fe.h>
#include <stdexcept>
#include <vector>

namespace cppsqlx {

Resultset::Resultset(PGresult* res)
    : result_(res, PQclear), currentRow_(0) {
    if (!res) {
        throw std::runtime_error("Invalid PGresult pointer");
    }
}

Resultset::Resultset(OdbcResultData odbcData)
    : odbcData_(std::move(odbcData)), currentRow_(0) {
}

int Resultset::rows() const {
    if (odbcData_) {
        return static_cast<int>(odbcData_->rows.size());
    }
    return result_ ? PQntuples(result_.get()) : 0;
}

int Resultset::columns() const {
    if (odbcData_) {
        return static_cast<int>(odbcData_->columns.size());
    }
    return result_ ? PQnfields(result_.get()) : 0;
}

std::expected<std::string, std::string> Resultset::fetch(int row, int col) const {
    if (row < 0 || row >= rows() || col < 0 || col >= columns()) {
        return std::unexpected("Row or column index out of range");
    }
    if (odbcData_) {
        const auto& cell = odbcData_->rows[static_cast<size_t>(row)][static_cast<size_t>(col)];
        if (!cell.has_value()) {
            return std::unexpected("NULL value");
        }
        return *cell;
    }
    return std::string(PQgetvalue(result_.get(), row, col));
}

bool Resultset::isNull(int row, int col) const {
    if (row < 0 || row >= rows() || col < 0 || col >= columns()) {
        return true;
    }
    if (odbcData_) {
        return !odbcData_->rows[static_cast<size_t>(row)][static_cast<size_t>(col)].has_value();
    }
    return PQgetisnull(result_.get(), row, col) != 0;
}

std::string Resultset::columnName(int col) const {
    if (col < 0 || col >= columns()) {
        return "";
    }
    if (odbcData_) {
        return odbcData_->columns[static_cast<size_t>(col)].name;
    }
    const char* name = PQfname(result_.get(), col);
    return name ? name : "";
}

int Resultset::findColumn(const std::string& colName) const {
    if (odbcData_) {
        for (size_t i = 0; i < odbcData_->columns.size(); ++i) {
            if (odbcData_->columns[i].name == colName) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }
    return result_ ? PQfnumber(result_.get(), colName.c_str()) : -1;
}

std::expected<bool, std::string> Resultset::next() {
    if (currentRow_ + 1 < rows()) {
        ++currentRow_;
        return true;
    }
    return std::unexpected("Already at last row");
}

std::expected<bool, std::string> Resultset::previous() {
    if (currentRow_ - 1 >= 0) {
        --currentRow_;
        return true;
    }
    return std::unexpected("Already at first row");
}

std::expected<bool, std::string> Resultset::first() {
    if (rows() > 0) {
        currentRow_ = 0;
        return true;
    }
    return std::unexpected("Resultset is empty");
}

std::expected<bool, std::string> Resultset::last() {
    if (rows() > 0) {
        currentRow_ = rows() - 1;
        return true;
    }
    return std::unexpected("Resultset is empty");
}

int Resultset::currentRow() const {
    return currentRow_;
}

void Resultset::writeFormatted(std::ostream& os) const {
    int num_rows = rows();
    int num_cols = columns();

    if (num_cols == 0) {
        os << "(Aucune colonne)\n";
        return;
    }

    std::vector<int> col_widths(num_cols, 0);
    std::vector<std::string> col_names(num_cols);

    for (int col = 0; col < num_cols; ++col) {
        col_names[col] = columnName(col);
        col_widths[col] = std::max(col_widths[col], static_cast<int>(col_names[col].length()));

        for (int row = 0; row < num_rows; ++row) {
            if (isNull(row, col)) {
                col_widths[col] = std::max(col_widths[col], 4);
            } else {
                auto val_expected = fetch(row, col);
                if (val_expected) {
                    col_widths[col] = std::max(col_widths[col], static_cast<int>(val_expected->length()));
                }
            }
        }
    }

    for (int col = 0; col < num_cols; ++col) {
        os << " " << std::left << std::setw(col_widths[col]) << col_names[col] << " ";
        if (col < num_cols - 1) {
            os << "|";
        }
    }
    os << "\n";

    for (int col = 0; col < num_cols; ++col) {
        os << std::string(col_widths[col] + 2, '-');
        if (col < num_cols - 1) {
            os << "+";
        }
    }
    os << "\n";

    for (int row = 0; row < num_rows; ++row) {
        for (int col = 0; col < num_cols; ++col) {
            os << " ";
            if (isNull(row, col)) {
                os << std::left << std::setw(col_widths[col]) << "NULL";
            } else {
                auto val_expected = fetch(row, col);
                os << std::left << std::setw(col_widths[col]) << (val_expected ? *val_expected : "");
            }
            os << " ";

            if (col < num_cols - 1) {
                os << "+";
            }
        }
        os << "\n";
    }

    os << "(" << num_rows << " " << (num_rows > 1 ? "lignes" : "ligne") << ")\n";
}

void Resultset::print() const {
    writeFormatted(std::cout);
}

std::ostream& operator<<(std::ostream& os, const Resultset& rs) {
    rs.writeFormatted(os);
    return os;
}

std::expected<std::string, std::string> Resultset::Row::operator [](int col) const {
    return rs_->fetch(index_, col);
}

std::expected<int, std::string> Resultset::Row::getInt(int col) const {
    auto val = (*this)[col];
    if (!val) return std::unexpected(val.error());
    int result;
    auto [ptr, ec] = std::from_chars(val->data(), val->data() + val->size(), result);
    if (ec != std::errc() || ptr != val->data() + val->size()) {
        return std::unexpected("Invalid integer format");
    }
    return result;
}

std::expected<double, std::string> Resultset::Row::getDouble(int col) const {
    auto val = (*this)[col];
    if (!val) return std::unexpected(val.error());
    try {
        return std::stod(*val);
    } catch (...) {
        return std::unexpected("Invalid double format");
    }
}

bool Resultset::Row::isNull(int col) const {
    return rs_->isNull(index_, col);
}

std::expected<std::string, std::string> Resultset::Row::operator [](const std::string& colName) const {
    int colIndex = rs_->findColumn(colName);
    if (colIndex == -1) {
        return std::unexpected("Column '" + colName + "' not found in resultset");
    }
    return (*this)[colIndex];
}

std::expected<int, std::string> Resultset::Row::getInt(const std::string& colName) const {
    int colIndex = rs_->findColumn(colName);
    if (colIndex == -1) {
        return std::unexpected("Column '" + colName + "' not found in resultset");
    }
    return getInt(colIndex);
}

std::expected<double, std::string> Resultset::Row::getDouble(const std::string& colName) const {
    int colIndex = rs_->findColumn(colName);
    if (colIndex == -1) {
        return std::unexpected("Column '" + colName + "' not found in resultset");
    }
    return getDouble(colIndex);
}

bool Resultset::Row::isNull(const std::string& colName) const {
    int colIndex = rs_->findColumn(colName);
    if (colIndex == -1) {
        return true;
    }
    return isNull(colIndex);
}

} // namespace cppsqlx
