#ifndef CPPSQLX_TRUNCATE_TABLE_QUERY_HPP
#define CPPSQLX_TRUNCATE_TABLE_QUERY_HPP

#include <cppsqlx/json_concepts.hpp>
#include <expected>
#include <optional>
#include <string>

namespace cppsqlx
{

class TruncateTableQuery
{
private:
    std::optional<std::string> schema_;
    std::string table_;
    bool restartIdentity_ = false;
    bool cascade_ = false;

public:
    TruncateTableQuery() = default;
    explicit TruncateTableQuery(std::string table) : table_(std::move(table)) {}
    ~TruncateTableQuery() = default;

    // ---------- Fluent Builder API ----------
    TruncateTableQuery& table(std::string tableName) { table_ = std::move(tableName); return *this; }
    TruncateTableQuery& schema(std::string schemaName) { schema_ = std::move(schemaName); return *this; }
    TruncateTableQuery& setRestartIdentity(bool enable) noexcept { restartIdentity_ = enable; return *this; }
    TruncateTableQuery& setCascade(bool enable) noexcept { cascade_ = enable; return *this; }

    // ---------- Accessors ----------
    [[nodiscard]] const std::string& table() const noexcept { return table_; }
    [[nodiscard]] const std::optional<std::string>& schema() const noexcept { return schema_; }
    [[nodiscard]] bool restartIdentity() const noexcept { return restartIdentity_; }
    [[nodiscard]] bool cascade() const noexcept { return cascade_; }

    // ---------- SQL Generation ----------
    [[nodiscard]] std::string toSQL(bool quoted = false) const;

    // ---------- JSON Concepts Contract ----------
    [[nodiscard]] json toJSON() const;
    static std::expected<TruncateTableQuery, std::string> fromJSON(const json& j);
};

} // namespace cppsqlx

#endif // CPPSQLX_TRUNCATE_TABLE_QUERY_HPP
