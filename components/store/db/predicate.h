/**
 * @file predicate.h
 * @brief Declares bound comparisons and logical groups for typed table queries.
 */

#ifndef NXR_COMPONENTS_STORE_DB_PREDICATE_H
#define NXR_COMPONENTS_STORE_DB_PREDICATE_H

#include "column.h"

#include <initializer_list>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::Db {

/**
 * @brief Comparison operators available for mapped columns.
 */
enum class Comparison {
    EQUAL,          ///< Null-aware equality.
    NOT_EQUAL,      ///< Null-aware inequality.
    LESS,           ///< Strictly less than.
    LESS_EQUAL,     ///< Less than or equal.
    GREATER,        ///< Strictly greater than.
    GREATER_EQUAL,  ///< Greater than or equal.
    LIKE,           ///< SQLite LIKE pattern comparison.
};

/**
 * @brief Stores a comparison and its bound value.
 * @tparam Model Object owning the compared member.
 * @tparam Field Mapped column type.
 */
template <class Model, class Field>
struct Predicate {
    /**
     * @brief Member, comparison operator and owned input value.
     */
    ColumnAccessor<Model, Field> accessor_;
    Comparison                   comparison_;
    Field                        value_;
};

/**
 * @brief Groups comparisons without handing raw SQL fragments to the caller.
 * @tparam UseOr True for a disjunction, false for a conjunction.
 * @tparam Terms Comparisons or other predicate groups.
 */
template <bool UseOr, class... Terms>
class PredicateGroup {
public:

    /**
     * @brief Stored terms in SQL binding order.
     */
    std::tuple<Terms...> terms_;
};

/**
 * @brief Build a typed comparison against one mapped column.
 * @tparam Model Object owning the member.
 * @tparam Field Column type.
 * @tparam Value Type of the comparison input.
 * @param member Member corresponding to the column to compare.
 * @param comparison Comparison to apply.
 * @param value Input copied or moved into the predicate for safe reuse.
 * @return A predicate accepted by the typed table API.
 */
template <class Model, class Field, class Value>
[[nodiscard]] auto Match(Field Model::* member, Comparison comparison, Value&& value) {
    return Predicate<Model, Field>{member, comparison, Field{std::forward<Value>(value)}};
}

/**
 * @brief Build a null-aware equality comparison.
 * @tparam Model Object owning the member.
 * @tparam Field Column type.
 * @tparam Value Type of the comparison input.
 * @param member Member corresponding to the column to compare.
 * @param value Value to match, including an empty optional for SQL NULL.
 * @return A predicate accepted by the typed table API.
 */
template <class Model, class Field, class Value>
[[nodiscard]] auto Equal(Field Model::* member, Value&& value) {
    return Match(member, Comparison::EQUAL, std::forward<Value>(value));
}

/**
 * @brief Build a comparison against a mapped class property or data member.
 * @tparam Model Object owning the column.
 * @tparam Field Column type.
 * @tparam Value Type of the comparison input.
 * @param column Mapping of the compared property.
 * @param comparison Comparison to apply.
 * @param value Input copied or moved into the predicate.
 * @return A typed predicate.
 */
template <class Model, class Field, class Value>
[[nodiscard]] auto
Match(const ColumnMapping<Model, Field>& column, Comparison comparison, Value&& value) {
    return Predicate<Model, Field>{column.accessor_, comparison, Field{std::forward<Value>(value)}};
}

/**
 * @brief Build a null-aware equality condition against a column mapping.
 * @tparam Model Object owning the column.
 * @tparam Field Column type.
 * @tparam Value Type of the comparison input.
 * @param column Mapping of the compared property.
 * @param value Value to match.
 * @return A typed predicate.
 */
template <class Model, class Field, class Value>
[[nodiscard]] auto Equal(const ColumnMapping<Model, Field>& column, Value&& value) {
    return Match(column, Comparison::EQUAL, std::forward<Value>(value));
}

/**
 * @brief Holds a mapped member and an owned list of values to match.
 */
template <class Model, class Field>
using Membership = std::pair<ColumnAccessor<Model, Field>, std::vector<Field>>;

/**
 * @brief Match a field against a list of bound values.
 * @tparam Model Object owning the member.
 * @tparam Field Type of the column values.
 * @param member Mapped column to compare.
 * @param values Candidate values copied into the predicate.
 * @return A membership predicate. An empty list matches no rows.
 */
template <class Model, class Field>
[[nodiscard]] Membership<Model, Field> In(
    Field Model::*                               member,
    std::span<const std::type_identity_t<Field>> values) {
    return {member, std::vector<Field>(values.begin(), values.end())};
}

/**
 * @brief Match a field against an inline list of values.
 * @tparam Model Object owning the member.
 * @tparam Field Type of the column values.
 * @param member Mapped column to compare.
 * @param values Candidate values copied into the predicate.
 * @return A membership predicate. An empty list matches no rows.
 */
template <class Model, class Field>
[[nodiscard]] Membership<Model, Field> In(
    Field Model::*                                     member,
    std::initializer_list<std::type_identity_t<Field>> values) {
    return {member, std::vector<Field>(values)};
}

/**
 * @brief Match a mapped property against a list of bound values.
 * @tparam Model Object owning the column.
 * @tparam Field Type of the column values.
 * @param column Mapping of the compared property.
 * @param values Candidate values copied into the predicate.
 * @return A membership predicate. An empty list matches no rows.
 */
template <class Model, class Field>
[[nodiscard]] Membership<Model, Field> In(
    const ColumnMapping<Model, Field>&           column,
    std::span<const std::type_identity_t<Field>> values) {
    return {column.accessor_, std::vector<Field>(values.begin(), values.end())};
}

/**
 * @brief Match a mapped property against an inline list of bound values.
 * @tparam Model Object owning the column.
 * @tparam Field Type of the column values.
 * @param column Mapping of the compared property.
 * @param values Candidate values copied into the predicate.
 * @return A membership predicate. An empty list matches no rows.
 */
template <class Model, class Field>
[[nodiscard]] Membership<Model, Field> In(
    const ColumnMapping<Model, Field>&                 column,
    std::initializer_list<std::type_identity_t<Field>> values) {
    return In(column, std::span<const Field>(values.begin(), values.size()));
}

/**
 * @brief Group one or more conditions with OR.
 * @tparam Terms Predicates or groups.
 * @param terms Conditions to combine.
 * @return A reusable disjunction.
 */
template <class... Terms>
    requires(sizeof...(Terms) > 0)
[[nodiscard]] auto AnyOf(Terms... terms) {
    return PredicateGroup<true, Terms...>{std::tuple<Terms...>(std::move(terms)...)};
}

/**
 * @brief Group one or more conditions with AND.
 * @tparam Terms Predicates or groups.
 * @param terms Conditions to combine.
 * @return A reusable conjunction.
 */
template <class... Terms>
    requires(sizeof...(Terms) > 0)
[[nodiscard]] auto AllOf(Terms... terms) {
    return PredicateGroup<false, Terms...>{std::tuple<Terms...>(std::move(terms)...)};
}

}  // namespace XOS::Db

#endif
