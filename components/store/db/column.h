/**
 * @file column.h
 * @brief Maps C++ members to SQLite columns and optional constraints.
 */

#ifndef NXR_COMPONENTS_STORE_DB_COLUMN_H
#define NXR_COMPONENTS_STORE_DB_COLUMN_H

#include <concepts>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace XOS::Db {

/**
 * @brief Identifies the member or const getter that represents a column.
 */
template <class Model, class Field>
using ColumnAccessor =
    std::variant<Field Model::*, Field (Model::*)() const, const Field& (Model::*)() const>;

/**
 * @brief Describes one SQL column and the C++ member that holds its value.
 * @tparam Model Object containing the member.
 * @tparam Field Value stored in the column, optionally nullable.
 */
template <class Model, class Field>
struct ColumnMapping {
    /**
     * @brief C++ type of a single mapped value.
     */
    using Value = Field;

    /**
     * @brief SQL identifier before quoting.
     */
    std::string name_;

    /**
     * @brief Object member or const getter read during writes.
     */
    ColumnAccessor<Model, Field> accessor_;

    /**
     * @brief Setter used during row mapping when the column has no public data member.
     */
    std::function<void(Model&, Field&&)> setter_;

    /**
     * @brief Whether schema creation enforces uniqueness.
     */
    bool unique_ = false;

    /**
     * @brief Optional foreign-key table and column names.
     */
    std::string parent_table_;
    std::string parent_column_;

    /**
     * @brief Apply an operation to the value supplied by a member or getter.
     * @tparam Reader Callable consuming a field value or reference.
     * @param model Object to read.
     * @param read Consumer invoked while the original value is valid.
     * @return The value produced by the consumer.
     */
    template <class Reader>
    decltype(auto) WithValue(const Model& model, Reader&& read) const {
        return std::visit(
            [&](auto accessor) -> decltype(auto) {
                return std::invoke(read, std::invoke(accessor, model));
            },
            accessor_);
    }

    /**
     * @brief Assign a value decoded from a row.
     * @param model Object to populate.
     * @param value Owned field value to transfer to the object.
     */
    void Assign(Model& model, Field&& value) const {
        if (const auto pointer = std::get_if<Field Model::*>(&accessor_)) {
            model.*(*pointer) = std::move(value);
        } else {
            setter_(model, std::move(value));
        }
    }

    /**
     * @brief Mark this column unique while building a table mapping.
     * @return The adjusted mapping.
     */
    [[nodiscard]] ColumnMapping Unique() const {
        auto result    = *this;
        result.unique_ = true;
        return result;
    }

    /**
     * @brief Declare a foreign key to a parent table.
     * @param table Parent table identifier.
     * @param column Parent column identifier.
     * @return The adjusted mapping.
     */
    [[nodiscard]] ColumnMapping References(std::string_view table, std::string_view column) const {
        if (table.empty() || column.empty()) {
            throw std::invalid_argument("SQLite reference requires a table and a column");
        }
        auto result           = *this;
        result.parent_table_  = table;
        result.parent_column_ = column;
        return result;
    }
};

/**
 * @brief Associate a SQL name with a C++ member.
 * @tparam Model Object that owns the member.
 * @tparam Field Type of the member.
 * @param name SQL column identifier.
 * @param member Member that holds the value.
 * @return A column mapping for MakeTable.
 */
template <class Model, class Field>
[[nodiscard]] ColumnMapping<Model, Field> Column(std::string_view name, Field Model::* member) {
    if (member == nullptr) {
        throw std::invalid_argument("SQLite column requires a member");
    }
    return {std::string(name), member, {}, false, {}, {}};
}

/**
 * @brief Map a class property through a const getter and a setter.
 * @tparam Model Object that owns the property.
 * @tparam Result Getter result, returned by value or const reference.
 * @tparam Setter Member function that accepts the decoded value.
 * @param name SQL column identifier.
 * @param getter Const getter returning the field value.
 * @param setter Setter invoked while reconstructing the model.
 * @return A property mapping for MakeTable and typed filters.
 */
template <class Model, class Result, class Setter>
    requires(
        std::invocable<Setter, Model&, std::remove_cvref_t<Result>> &&
        std::is_member_function_pointer_v<Setter>)
[[nodiscard]] auto Column(std::string_view name, Result (Model::*getter)() const, Setter setter) {
    using Field = std::remove_cvref_t<Result>;
    if (getter == nullptr || setter == nullptr) {
        throw std::invalid_argument("SQLite property requires a getter and setter");
    }
    return ColumnMapping<Model, Field>{std::string(name), getter, setter, false, {}, {}};
}

}  // namespace XOS::Db

#endif
