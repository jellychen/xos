/**
 * @file table.h
 * @brief Provides typed schema creation, CRUD, filtering, and paging for SQLite tables.
 */

#ifndef NXR_COMPONENTS_STORE_DB_TABLE_H
#define NXR_COMPONENTS_STORE_DB_TABLE_H

#include "database.h"

#if !defined(XOS_STORE_HAS_SQLITE) || XOS_STORE_HAS_SQLITE

#include "column.h"
#include "predicate.h"
#include "table-options.h"
#include "table-sql.h"

#include <algorithm>
#include <concepts>
#include <functional>
#include <initializer_list>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::Db {

namespace Detail {

/**
 * @brief Identifies whether SQL NULL is representable by a mapped field.
 */
template <class T>
inline constexpr bool kNullable = false;

template <class T>
inline constexpr bool kNullable<std::optional<T>> = true;

/**
 * @brief Translate the mapped C++ type to its SQLite column affinity.
 * @tparam Field Type of the model field.
 * @return A SQL type name.
 */
template <class Field>
constexpr std::string_view SqlType() {
    if constexpr (kNullable<Field>) {
        return SqlType<typename Field::value_type>();
    } else if constexpr (std::integral<Field>) {
        return "INTEGER";
    } else if constexpr (std::same_as<Field, double>) {
        return "REAL";
    } else if constexpr (std::same_as<Field, std::string>) {
        return "TEXT";
    } else {
        static_assert(std::same_as<Field, Blob>, "Unsupported SQLite column type");
        return "BLOB";
    }
}

}  // namespace Detail

/**
 * @brief Binds a typed table and its schema to a borrowed Database.
 * @tparam Model Default-constructible record with mapped data members.
 * @tparam Key Primary key type, a signed integer for a row ID or a string for a text key.
 * @tparam Fields Types of the other mapped members.
 */
template <class Model, class Key, class... Fields>
class Table final {
public:

    static_assert(
        std::signed_integral<Key> || std::same_as<Key, std::string>,
        "Use a signed integer or std::string as the SQLite primary key");
    static_assert(sizeof...(Fields) > 0, "Map at least one field in addition to the primary key");

    /**
     * @brief Describe a table without performing database I/O.
     * @param database Borrowed connection, which must outlive the table.
     * @param name SQL table identifier.
     * @param key Mapping for the primary key.
     * @param columns Mappings for the remaining fields.
     */
    Table(
        Database&                 database,
        std::string_view          name,
        ColumnMapping<Model, Key> key,
        ColumnMapping<Model, Fields>... columns)
        : database_(database),
          name_(Detail::QuoteIdentifier(name)),
          key_(std::move(key)),
          columns_(std::move(columns)...) {
        key_name_ = ColumnName(key_.accessor_);
        std::apply(
            [&](const auto&... column) { (static_cast<void>(ColumnName(column.accessor_)), ...); },
            columns_);

        const auto columnList = Columns();
        const auto byKey      = " WHERE " + key_name_ + " = ?";
        select_sql_           = "SELECT " + columnList + " FROM " + name_;
        primary_order_        = " ORDER BY " + key_name_ + " ASC";
        find_sql_             = select_sql_ + byKey;
        scan_sql_             = select_sql_ + primary_order_;
        insert_sql_           = InsertSql(columnList);
        update_sql_           = "UPDATE " + name_ + " SET " + Assignments(false) + byKey;
        upsert_sql_ =
            insert_sql_ + " ON CONFLICT (" + key_name_ + ") DO UPDATE SET " + Assignments(true);
        remove_sql_ = "DELETE FROM " + name_ + byKey;
    }

    /**
     * @brief Create the mapped table if it does not exist.
     */
    void Create() const {
        std::string sql = "CREATE TABLE IF NOT EXISTS " + name_ + " (" + ColumnSql(key_, true);
        std::apply(
            [&](const auto&... column) { ((sql += ", " + ColumnSql(column, false)), ...); },
            columns_);
        database_.Execute(sql + ')');
    }

    /**
     * @brief Create an index over one or more mapped columns.
     * @tparam Indexed Types of the indexed members.
     * @param name SQL index identifier.
     * @param unique Whether the index enforces uniqueness.
     * @param members Indexed fields in index order.
     */
    template <class... Indexed>
        requires(sizeof...(Indexed) > 0)
    void CreateIndex(std::string_view name, bool unique, const Indexed&... members) const {
        std::string sql =
            unique ? "CREATE UNIQUE INDEX IF NOT EXISTS " : "CREATE INDEX IF NOT EXISTS ";
        sql += Detail::QuoteIdentifier(name) + " ON " + name_ + " (";
        ((sql += ColumnName(members) + ", "), ...);
        sql.resize(sql.size() - 2);
        database_.Execute(sql + ')');
    }

    /**
     * @brief Insert one record, generating an integer row ID when its key is zero.
     * @param model Record that supplies bound column values.
     * @return Stored primary key.
     */
    [[nodiscard]] Key Insert(const Model& model) const {
        auto statement = database_.PrepareCached(insert_sql_);
        auto key       = ModelKey(model);
        if constexpr (std::signed_integral<Key> && sizeof(Key) < sizeof(std::int64_t)) {
            if (key == 0) {
                // A generated row ID must fit the model before the insert can commit.
                database_.InTransaction(
                    [&](Database&) { key = InsertRecord(statement, model, key); });
                return key;
            }
        }
        return InsertRecord(statement, model, std::move(key));
    }

    /**
     * @brief Insert a batch in one transaction and reuse the prepared statement.
     * @param models Borrowed records in insertion order.
     * @return Primary keys in input order.
     */
    [[nodiscard]] std::vector<Key> InsertMany(std::span<const Model> models) const {
        std::vector<Key> keys;
        keys.reserve(models.size());
        if (!models.empty()) {
            database_.InTransaction([&](Database&) {
                auto statement = database_.PrepareCached(insert_sql_);
                for (const auto& model : models) {
                    keys.push_back(InsertRecord(statement, model, ModelKey(model)));
                    statement.RewindForRebind();
                }
            });
        }
        return keys;
    }

    /**
     * @brief Insert a short inline batch without creating a separate container.
     * @param models Records in insertion order.
     * @return Primary keys in input order.
     */
    [[nodiscard]] std::vector<Key> InsertMany(std::initializer_list<Model> models) const {
        return InsertMany(std::span<const Model>(models.begin(), models.size()));
    }

    /**
     * @brief Update all mapped non-key fields of the record with the given key.
     * @param model Record with the target key and replacement field values.
     * @return True when the row existed.
     */
    [[nodiscard]] bool Update(const Model& model) const {
        auto statement = database_.PrepareCached(update_sql_);
        int  index     = 0;
        BindFields(statement, index, model);
        key_.WithValue(model, [&](const Key& key) { statement.Bind(++index, key); });
        statement.Execute();
        return database_.Changes() != 0;
    }

    /**
     * @brief Insert a record or update its mapped fields on primary-key conflict.
     * @param model Record with an explicit primary key and replacement field values.
     */
    void Upsert(const Model& model) const {
        auto key = ModelKey(model);
        if constexpr (std::signed_integral<Key>) {
            if (key == 0) {
                throw std::invalid_argument("SQLite upsert requires an explicit primary key");
            }
        }
        auto statement = database_.PrepareCached(upsert_sql_);
        static_cast<void>(InsertRecord(statement, model, std::move(key)));
    }

    /**
     * @brief Read a record by its primary key.
     * @param key Lookup key.
     * @return The record if it exists.
     */
    [[nodiscard]] std::optional<Model> Find(const Key& key) const {
        auto statement = database_.PrepareCached(find_sql_);
        statement.Bind(1, key);
        return Database::ReadOne(statement, [&](const Statement& row) { return ReadModel(row); });
    }

    /**
     * @brief Look up many primary keys while retaining the caller's order and missing entries.
     * @details Large integer batches visit rows in key order to improve page locality.
     * @param keys Borrowed keys to read, including repeated values.
     * @return One optional record per input key. Multi-query reads use one SQLite snapshot.
     */
    [[nodiscard]] std::vector<std::optional<Model>> FindMany(std::span<const Key> keys) const {
        std::vector<std::optional<Model>> matches(keys.size());
        if (keys.empty()) {
            return matches;
        }

        const auto batchSize =
            keys.size() == 1 ? 1 : database_.LookupBatchSize(sizeof...(Fields) + 1);
        const auto order  = batchSize > 1 ? LookupOrder(keys) : std::vector<std::size_t>{};
        const auto lookup = [&](Database&) {
            if (batchSize == 1) {
                for (std::size_t index = 0; index < keys.size(); ++index) {
                    if (auto found = Find(keys[index])) {
                        matches[index].emplace(std::move(*found));
                    }
                }
                return;
            }

            const auto  width     = std::min(batchSize, keys.size());
            auto        statement = database_.PrepareCached(BatchLookupSql(width));
            std::size_t offset    = 0;
            while (keys.size() - offset >= width) {
                ReadLookupBatch(statement, keys, matches, offset, width, order);
                offset += width;
                if (keys.size() - offset >= width) {
                    statement.RewindForRebind();
                }
            }
            if (offset != keys.size()) {
                auto remainder = database_.PrepareCached(BatchLookupSql(keys.size() - offset));
                ReadLookupBatch(remainder, keys, matches, offset, keys.size() - offset, order);
            }
        };
        if (keys.size() > batchSize) {
            database_.InTransaction(lookup);
        } else {
            lookup(database_);
        }
        return matches;
    }

    /**
     * @brief Look up an inline list of primary keys.
     * @param keys Requested keys in output order.
     * @return One optional record per input key.
     */
    [[nodiscard]] std::vector<std::optional<Model>> FindMany(
        std::initializer_list<Key> keys) const {
        return FindMany(std::span<const Key>(keys.begin(), keys.size()));
    }

    /**
     * @brief Delete the row with the given primary key.
     * @param key Primary key to remove.
     * @return True when a row was removed.
     */
    [[nodiscard]] bool Remove(const Key& key) const {
        auto statement = database_.PrepareCached(remove_sql_);
        statement.Bind(1, key);
        statement.Execute();
        return database_.Changes() != 0;
    }

    /**
     * @brief Delete rows matching the supplied filters.
     * @tparam Terms Predicate or group types combined with AND.
     * @param terms Conditions selecting rows to remove.
     * @return The affected row count.
     */
    template <class... Terms>
        requires(sizeof...(Terms) > 0)
    [[nodiscard]] std::int64_t RemoveWhere(const Terms&... terms) const {
        auto statement = PrepareFilter("DELETE FROM " + name_, {}, 0, terms...);
        statement.Execute();
        return database_.Changes();
    }

    /**
     * @brief Set a non-key member on every matching record.
     * @tparam Field Type of the updated member.
     * @tparam Terms Predicate or group types combined with AND.
     * @param member Non-key column to update.
     * @param value Replacement value.
     * @param terms Conditions selecting rows to update.
     * @return The affected row count.
     */
    template <class Field, class... Terms>
        requires(sizeof...(Terms) > 0)
    [[nodiscard]] std::int64_t UpdateWhere(
        Field Model::*                     member,
        const std::type_identity_t<Field>& value,
        const Terms&... terms) const {
        return UpdateColumn(ColumnName(member), value, terms...);
    }

    /**
     * @brief Update a mapped property on every matching record.
     * @tparam Field Type of the class property.
     * @tparam Terms Predicate or group types combined with AND.
     * @param column Property to update.
     * @param value Replacement value.
     * @param terms Conditions selecting rows to update.
     * @return The affected row count.
     */
    template <class Field, class... Terms>
        requires(sizeof...(Terms) > 0)
    [[nodiscard]] std::int64_t UpdateWhere(
        const ColumnMapping<Model, Field>& column,
        const std::type_identity_t<Field>& value,
        const Terms&... terms) const {
        return UpdateColumn(ColumnName(column), value, terms...);
    }

    /**
     * @brief Delete every record in the mapped table.
     * @return The number of rows removed.
     */
    [[nodiscard]] std::int64_t Clear() const {
        database_.Execute("DELETE FROM " + name_);
        return database_.Changes();
    }

    /**
     * @brief Read matching records in primary-key order.
     * @tparam Terms Predicate or group types combined with AND.
     * @param terms Optional record filters.
     * @return Owned mapped records.
     */
    template <class... Terms>
    [[nodiscard]] std::vector<Model> Select(const Terms&... terms) const {
        auto               statement = PreparePrimaryScan(terms...);
        std::vector<Model> rows;
        while (statement.Step()) {
            rows.push_back(ReadModel(statement));
        }
        return rows;
    }

    /**
     * @brief Return the first matching record in primary-key order.
     * @tparam Terms Predicate or group types combined with AND.
     * @param terms Optional record filters.
     * @return The first match, or an empty optional when no row matched.
     */
    template <class... Terms>
    [[nodiscard]] std::optional<Model> First(const Terms&... terms) const {
        auto statement = PrepareFilter(select_sql_, primary_order_ + " LIMIT 1", 0, terms...);
        if (!statement.Step()) {
            return std::nullopt;
        }
        return ReadModel(statement);
    }

    /**
     * @brief Visit matching records in primary-key order without collecting them.
     * @tparam Visitor Callable accepting a mapped record and returning void or bool.
     * @tparam Terms Predicate or group types combined with AND.
     * @param visit Callback receiving each owned record. Return false to stop early.
     * @param terms Optional record filters.
     */
    template <class Visitor, class... Terms>
    void ForEach(Visitor&& visit, const Terms&... terms) const {
        using Result = std::invoke_result_t<Visitor&, Model>;
        static_assert(
            std::same_as<Result, void> || std::same_as<Result, bool>,
            "SQLite row visitor must return void or bool");
        auto statement = PreparePrimaryScan(terms...);
        while (statement.Step()) {
            if constexpr (std::same_as<Result, bool>) {
                if (!std::invoke(visit, ReadModel(statement))) {
                    break;
                }
            } else {
                std::invoke(visit, ReadModel(statement));
            }
        }
    }

    /**
     * @brief Read a window of matching records sorted by their primary key.
     * @tparam Terms Predicate or group types combined with AND.
     * @param selection Page size, offset, and sort direction.
     * @param terms Optional record filters.
     * @return Owned mapped records.
     */
    template <class... Terms>
    [[nodiscard]] std::vector<Model> SelectPage(const Selection& selection, const Terms&... terms)
        const {
        return SelectOrdered(key_.accessor_, selection, terms...);
    }

    /**
     * @brief Read a window of matching records sorted by a mapped field.
     * @tparam Order Type of the sort column.
     * @tparam Terms Predicate or group types combined with AND.
     * @param sort Member corresponding to the sort column.
     * @param selection Page size, offset, and sort direction.
     * @param terms Optional record filters.
     * @return Owned mapped records with deterministic ordering across paging ties.
     */
    template <class Order, class... Terms>
    [[nodiscard]] std::vector<Model>
    SelectOrdered(const Order& sort, const Selection& selection, const Terms&... terms) const {
        if (selection.limit_ < -1 || selection.offset_ < 0) {
            throw std::invalid_argument("Invalid SQLite page limit or offset");
        }
        const auto  sortColumn = ColumnName(sort);
        const auto& keyColumn  = key_name_;
        std::string tail = " ORDER BY " + sortColumn + (selection.descending_ ? " DESC" : " ASC");
        if (sortColumn != keyColumn) {
            tail += ", " + keyColumn + " ASC";
        }
        tail += " LIMIT ? OFFSET ?";
        auto      statement = PrepareFilter(select_sql_, tail, 0, terms...);
        const int last      = statement.ParameterCount();
        statement.Bind(last - 1, selection.limit_);
        statement.Bind(last, selection.offset_);

        std::vector<Model> rows;
        while (statement.Step()) {
            rows.push_back(ReadModel(statement));
        }
        return rows;
    }

    /**
     * @brief Count rows that match the supplied filters.
     * @tparam Terms Predicate or group types combined with AND.
     * @param terms Optional record filters.
     * @return Number of matching rows.
     */
    template <class... Terms>
    [[nodiscard]] std::int64_t Count(const Terms&... terms) const {
        auto statement = PrepareFilter("SELECT count(*) FROM " + name_, {}, 0, terms...);
        if (!statement.Step()) {
            throw std::logic_error("SQLite count did not return a result");
        }
        return statement.template Get<std::int64_t>(0);
    }

    /**
     * @brief Test whether at least one row matches the supplied filters.
     * @tparam Terms Predicate or group types combined with AND.
     * @param terms Optional record filters.
     * @return True when a row matched.
     */
    template <class... Terms>
    [[nodiscard]] bool Exists(const Terms&... terms) const {
        auto statement = PrepareFilter("SELECT 1 FROM " + name_, " LIMIT 1", 0, terms...);
        return statement.Step();
    }

private:

    friend class Database;

    /**
     * @brief Find and quote the identifier for a mapped member.
     * @tparam Field Type of the member.
     * @param member Member to resolve.
     * @return The SQL identifier.
     */
    template <class Field>
    [[nodiscard]] std::string ColumnName(const ColumnAccessor<Model, Field>& member) const {
        if (std::visit([](auto accessor) { return accessor == nullptr; }, member)) {
            throw std::invalid_argument("Invalid SQLite mapped member");
        }
        std::string_view name;
        bool             found = false;
        const auto       match = [&](const auto& column) {
            if constexpr (std::same_as<decltype(column.accessor_), ColumnAccessor<Model, Field>>) {
                if (column.accessor_ == member) {
                    if (found) {
                        throw std::invalid_argument("Invalid or duplicate SQLite mapped member");
                    }
                    name  = column.name_;
                    found = true;
                }
            }
        };
        match(key_);
        std::apply([&](const auto&... column) { (match(column), ...); }, columns_);
        if (!found) {
            throw std::invalid_argument("Member is not mapped to this SQLite table");
        }
        return Detail::QuoteIdentifier(name);
    }

    /**
     * @brief Resolve a public data member to a quoted SQL name.
     * @tparam Field Type of the member.
     * @param member Data member to resolve.
     * @return The mapped SQL identifier.
     */
    template <class Field>
    [[nodiscard]] std::string ColumnName(Field Model::* member) const {
        return ColumnName(ColumnAccessor<Model, Field>(member));
    }

    /**
     * @brief Resolve a public property mapping to a quoted SQL name.
     * @tparam Field Type of the column.
     * @param column Property mapping to resolve.
     * @return The mapped SQL identifier.
     */
    template <class Field>
    [[nodiscard]] std::string ColumnName(const ColumnMapping<Model, Field>& column) const {
        return ColumnName(column.accessor_);
    }

    /**
     * @brief Read the key through the mapped member or getter.
     * @param model Record to inspect.
     * @return The stored primary key.
     */
    [[nodiscard]] Key ModelKey(const Model& model) const {
        return key_.WithValue(
            model, [](auto&& key) -> Key { return std::forward<decltype(key)>(key); });
    }

    /**
     * @brief Generate a column definition including its constraints.
     * @tparam Field Type represented by the column.
     * @param column Field mapping.
     * @param primary Whether this column is the primary key.
     * @return A SQL column declaration.
     */
    template <class Field>
    [[nodiscard]] static std::string ColumnSql(
        const ColumnMapping<Model, Field>& column,
        bool                               primary) {
        auto sql = Detail::QuoteIdentifier(column.name_);
        sql += ' ';
        sql += Detail::SqlType<Field>();
        if (primary) {
            sql += " PRIMARY KEY";
        }
        if constexpr (!Detail::kNullable<Field>) {
            sql += " NOT NULL";
        }
        if (column.unique_ && !primary) {
            sql += " UNIQUE";
        }
        if (!column.parent_table_.empty()) {
            sql += " REFERENCES " + Detail::QuoteIdentifier(column.parent_table_) + '(' +
                   Detail::QuoteIdentifier(column.parent_column_) + ')';
        }
        return sql;
    }

    /**
     * @brief List columns in model mapping order.
     * @param qualifier SQL table alias and dot, or an empty string for unqualified columns.
     * @return A SQL column list with quoted identifiers.
     */
    [[nodiscard]] std::string Columns(std::string_view qualifier = {}) const {
        std::string sql(qualifier);
        sql += Detail::QuoteIdentifier(key_.name_);
        std::apply(
            [&](const auto&... column) {
                const auto append = [&](const auto& item) {
                    sql += ", ";
                    sql += qualifier;
                    sql += Detail::QuoteIdentifier(item.name_);
                };
                (append(column), ...);
            },
            columns_);
        return sql;
    }

    /**
     * @brief Join request positions to the mapped primary key using a bounded VALUES table.
     * @param size Number of keys in the lookup.
     * @return SQL accepting the requested keys in input order.
     */
    [[nodiscard]] std::string BatchLookupSql(std::size_t size) const {
        std::string sql = "SELECT requested.column1, " + Columns("item.") + " FROM (VALUES ";
        for (std::size_t index = 0; index < size; ++index) {
            if (index != 0) {
                sql += ", ";
            }
            sql += '(' + std::to_string(index) + ", ?)";
        }
        // Keep the small request table on the outside of the indexed join.
        sql += ") AS requested CROSS JOIN " + name_ + " AS item WHERE item." + key_name_ +
               " = requested.column2";
        return sql;
    }

    /**
     * @brief Order large integer lookups for more sequential access to SQLite pages.
     * @param keys Requested primary keys.
     * @return Input positions in ascending key order, or empty to use the input order.
     */
    [[nodiscard]] static std::vector<std::size_t> LookupOrder(std::span<const Key> keys) {
        if constexpr (std::signed_integral<Key>) {
            // Small lookups avoid the allocation and sort.
            constexpr std::size_t kMinimumSortedLookup = 4096;
            if (keys.size() >= kMinimumSortedLookup && !std::is_sorted(keys.begin(), keys.end())) {
                std::vector<std::size_t> order(keys.size());
                std::iota(order.begin(), order.end(), std::size_t{0});
                std::sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
                    return keys[lhs] < keys[rhs];
                });
                return order;
            }
        }
        return {};
    }

    /**
     * @brief Read one statement batch and place records into the original request positions.
     * @param statement Prepared lookup for exactly the supplied number of keys.
     * @param keys All keys in input order.
     * @param matches All output slots in input order.
     * @param offset First position of the current batch in lookup order.
     * @param count Number of positions in the current batch.
     * @param order Input positions in lookup order, or empty to use the input order.
     */
    void ReadLookupBatch(
        Statement&                      statement,
        std::span<const Key>            keys,
        std::span<std::optional<Model>> matches,
        std::size_t                     offset,
        std::size_t                     count,
        std::span<const std::size_t>    order) const {
        const auto slot = [&](std::size_t position) {
            return order.empty() ? offset + position : order[offset + position];
        };
        for (std::size_t index = 0; index < count; ++index) {
            statement.Bind(static_cast<int>(index + 1), keys[slot(index)]);
        }
        while (statement.Step()) {
            const auto position = statement.Get<std::size_t>(0);
            if (position >= count) {
                throw std::logic_error("SQLite batch lookup returned an invalid key position");
            }
            auto& match = matches[slot(position)];
            if (match) {
                throw std::logic_error("SQLite query returned more than one row for a primary key");
            }
            match.emplace(ReadModel(statement, 1));
        }
    }

    /**
     * @brief Generate a fully parameterized INSERT for the model.
     * @param columns Quoted columns in model mapping order.
     * @return SQL that accepts the key followed by the non-key fields.
     */
    [[nodiscard]] std::string InsertSql(const std::string& columns) const {
        std::string sql = "INSERT INTO " + name_ + " (" + columns + ") VALUES (?";
        for (std::size_t index = 0; index < sizeof...(Fields); ++index) {
            sql += ", ?";
        }
        return sql + ')';
    }

    /**
     * @brief Generate the field assignments used by updates and upserts.
     * @param excluded Whether to read values from SQLite's excluded row on conflict.
     * @return SQL assignment list in field mapping order.
     */
    [[nodiscard]] std::string Assignments(bool excluded) const {
        std::string sql;
        std::apply(
            [&](const auto&... column) {
                const auto append = [&](const auto& item) {
                    const auto name = Detail::QuoteIdentifier(item.name_);
                    sql += name + (excluded ? " = excluded." + name : " = ?") + ", ";
                };
                (append(column), ...);
            },
            columns_);
        sql.resize(sql.size() - 2);
        return sql;
    }

    /**
     * @brief Bind non-key fields to successive parameters.
     * @param statement Prepared write statement.
     * @param index Last parameter assigned, advanced for each field.
     * @param model Source of the values to bind.
     */
    void BindFields(Statement& statement, int& index, const Model& model) const {
        std::apply(
            [&](const auto&... column) {
                (column.WithValue(
                     model, [&](const auto& value) { statement.Bind(++index, value); }),
                 ...);
            },
            columns_);
    }

    /**
     * @brief Bind and execute a model insert or upsert.
     * @param statement Prepared statement with the primary key in its first slot.
     * @param model Record to copy into the statement.
     * @param key Mapped key, or zero to generate an integer row ID.
     * @return Stored primary key.
     */
    [[nodiscard]] Key InsertRecord(Statement& statement, const Model& model, Key key) const {
        if constexpr (std::signed_integral<Key>) {
            if (key == 0) {
                statement.Bind(1, nullptr);
            } else {
                statement.Bind(1, key);
            }
        } else {
            statement.Bind(1, key);
        }
        int index = 1;
        BindFields(statement, index, model);
        statement.Execute();
        if constexpr (std::signed_integral<Key>) {
            if (key == 0) {
                const auto generated = database_.LastInsertRowId();
                if (generated < std::numeric_limits<Key>::min() ||
                    generated > std::numeric_limits<Key>::max()) {
                    throw std::out_of_range("SQLite row ID does not fit the mapped primary key");
                }
                key = static_cast<Key>(generated);
            }
        }
        return key;
    }

    /**
     * @brief Populate a model from a row produced in mapping order.
     * @param row Current row of a typed table query.
     * @param index Index of the first mapped column in the row.
     * @return Model owning all of its values.
     */
    [[nodiscard]] Model ReadModel(const Statement& row, int index = 0) const {
        Model model{};
        key_.Assign(model, row.Get<Key>(index));

        std::apply(
            [&](const auto&... column) {
                (column.Assign(
                     model,
                     row.Get<typename std::remove_cvref_t<decltype(column)>::Value>(++index)),
                 ...);
            },
            columns_);
        return model;
    }

    /**
     * @brief Append one typed comparison to a SQL filter.
     * @tparam Field Type of the compared column.
     * @param sql Destination SQL string.
     * @param term Predicate whose value will be bound after preparation.
     */
    template <class Field>
    void AppendPredicate(std::string& sql, const Predicate<Model, Field>& term) const {
        sql += ColumnName(term.accessor_);
        sql += Detail::ComparisonSql(term.comparison_);
        sql += '?';
    }

    /**
     * @brief Append a parameterized IN list, including SQLite's empty-list case.
     * @tparam Field Type of the compared column.
     * @param sql Destination SQL string.
     * @param term Member and values used in the comparison.
     */
    template <class Field>
    void AppendPredicate(std::string& sql, const Membership<Model, Field>& term) const {
        sql += ColumnName(term.first) + " IN (";
        for (std::size_t index = 0; index < term.second.size(); ++index) {
            sql += index == 0 ? "?" : ", ?";
        }
        sql += ')';
    }

    /**
     * @brief Append a parenthesized logical group.
     * @tparam UseOr True to join its terms using OR.
     * @tparam Terms Types of the nested predicates.
     * @param sql SQL in which the group is embedded.
     * @param group Group containing the nested predicates.
     */
    template <bool UseOr, class... Terms>
    void AppendPredicate(std::string& sql, const PredicateGroup<UseOr, Terms...>& group) const {
        sql += '(';
        std::apply(
            [&](const auto&... term) { AppendPredicates(sql, UseOr ? " OR " : " AND ", term...); },
            group.terms_);
        sql += ')';
    }

    /**
     * @brief Append predicates separated by a fixed logical operator.
     * @tparam Terms Predicate or group types.
     * @param sql Destination SQL string.
     * @param separator Trusted SQL conjunction or disjunction.
     * @param terms Predicates to append.
     */
    template <class... Terms>
    void AppendPredicates(std::string& sql, std::string_view separator, const Terms&... terms)
        const {
        std::string_view next;
        const auto       append = [&](const auto& term) {
            sql += next;
            AppendPredicate(sql, term);
            next = separator;
        };
        (append(terms), ...);
    }

    /**
     * @brief Bind one predicate to its generated SQL parameter.
     * @tparam Field Type of the compared column.
     * @param statement Prepared SQL with positional parameters.
     * @param index Last bound index, advanced after binding.
     * @param term Predicate with the owned input value.
     */
    template <class Field>
    static void
    BindPredicate(Statement& statement, int& index, const Predicate<Model, Field>& term) {
        statement.Bind(++index, term.value_);
    }

    /**
     * @brief Bind each candidate in a membership comparison.
     * @tparam Field Type of the compared column.
     * @param statement Prepared SQL accepting the candidates in list order.
     * @param index Last bound index, advanced for each candidate.
     * @param term Member and values used in the comparison.
     */
    template <class Field>
    static void
    BindPredicate(Statement& statement, int& index, const Membership<Model, Field>& term) {
        for (const auto& value : term.second) {
            statement.Bind(++index, value);
        }
    }

    /**
     * @brief Bind nested predicates in their SQL order.
     * @tparam UseOr Whether the group uses disjunction.
     * @tparam Terms Types in the nested group.
     * @param statement Prepared SQL with positional parameters.
     * @param index Last bound index, advanced for each term.
     * @param group Predicates whose values to bind.
     */
    template <bool UseOr, class... Terms>
    static void
    BindPredicate(Statement& statement, int& index, const PredicateGroup<UseOr, Terms...>& group) {
        std::apply(
            [&](const auto&... term) { (BindPredicate(statement, index, term), ...); },
            group.terms_);
    }

    /**
     * @brief Update a named non-key column with bound values and filters.
     * @tparam Field Type to bind.
     * @tparam Terms Predicate or group types combined with AND.
     * @param column Quoted column identifier.
     * @param value Replacement value.
     * @param terms Conditions selecting rows to update.
     * @return The affected row count.
     */
    template <class Field, class... Terms>
    [[nodiscard]] std::int64_t
    UpdateColumn(std::string column, const Field& value, const Terms&... terms) const {
        if (column == key_name_) {
            throw std::invalid_argument("Cannot replace the mapped SQLite primary key");
        }
        auto statement =
            PrepareFilter("UPDATE " + name_ + " SET " + column + " = ?", {}, 1, terms...);
        statement.Bind(1, value);
        statement.Execute();
        return database_.Changes();
    }

    /**
     * @brief Prepare an ordered scan, reusing the complete SQL when no filters are supplied.
     * @tparam Terms Predicate or group types combined with AND.
     * @param terms Optional record filters.
     * @return Prepared and bound statement.
     */
    template <class... Terms>
    [[nodiscard]] Statement PreparePrimaryScan(const Terms&... terms) const {
        if constexpr (sizeof...(Terms) == 0) {
            return database_.PrepareCached(scan_sql_);
        } else {
            return PrepareFilter(select_sql_, primary_order_, 0, terms...);
        }
    }

    /**
     * @brief Prepare SQL and bind its conditions before other optional parameters.
     * @tparam Terms Predicate or group types combined with AND.
     * @param sql Statement prefix.
     * @param suffix Statement clauses after the filters.
     * @param index Number of parameters before the filter.
     * @param terms Filter values whose positions follow predicate order.
     * @return Parameterized statement with its conditions bound.
     */
    template <class... Terms>
    [[nodiscard]] Statement PrepareFilter(
        std::string          sql,
        std::string_view     suffix,
        [[maybe_unused]] int index,
        const Terms&... terms) const {
        if constexpr (sizeof...(Terms) != 0) {
            sql += " WHERE ";
            AppendPredicates(sql, " AND ", terms...);
        }
        sql += suffix;
        auto statement = database_.PrepareCached(sql);
        (BindPredicate(statement, index, terms), ...);
        return statement;
    }

    /**
     * @brief Connection borrowed by the table, with its lifetime managed by the caller.
     */
    Database& database_;

    /**
     * @brief Quoted table identifier, primary key mapping, and remaining columns.
     */
    std::string                                 name_;
    ColumnMapping<Model, Key>                   key_;
    std::tuple<ColumnMapping<Model, Fields>...> columns_;

    /**
     * @brief Quoted key, select prefix, and ordering suffix shared by generated queries.
     */
    std::string key_name_;
    std::string select_sql_;
    std::string primary_order_;

    /**
     * @brief SQL compiled on demand for the most common table operations.
     */
    std::string find_sql_;
    std::string scan_sql_;
    std::string insert_sql_;
    std::string update_sql_;
    std::string upsert_sql_;
    std::string remove_sql_;
};

/**
 * @brief Bind the mapping to this database without opening or creating a table yet.
 * @tparam Model Object containing the mapped fields.
 * @tparam Key Type of the primary key.
 * @tparam Fields Types of the remaining columns.
 * @param name Table identifier.
 * @param key Primary key column mapping.
 * @param columns Other columns in mapping order.
 * @return The table bound to this database.
 */
template <class Model, class Key, class... Fields>
[[nodiscard]] auto Database::MapTable(
    std::string_view          name,
    ColumnMapping<Model, Key> key,
    ColumnMapping<Model, Fields>... columns) & {
    return Table<Model, Key, Fields...>(*this, name, std::move(key), std::move(columns)...);
}

/**
 * @brief Bind the table schema and member mappings to a connection.
 * @tparam Model Object containing the mapped fields.
 * @tparam Key Type of the primary key.
 * @tparam Fields Types of the additional column values.
 * @param database Borrowed connection that must outlive the mapping.
 * @param name Table identifier.
 * @param key Primary key column.
 * @param columns Other columns in their mapping order.
 * @return A typed table with schema and data access methods.
 */
template <class Model, class Key, class... Fields>
[[nodiscard]] auto MakeTable(
    Database&                 database,
    std::string_view          name,
    ColumnMapping<Model, Key> key,
    ColumnMapping<Model, Fields>... columns) {
    return database.MapTable(name, std::move(key), std::move(columns)...);
}

}  // namespace XOS::Db

#endif  // SQLite API

#endif
