/**
 * @file step-model.h
 * @brief Indexes Part 21 body records and their length contexts by entity identifier.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_STEP_MODEL_H
#define TS_SOLID_IO_STEP_MODEL_H

#include "step-cursor.h"

#include <unordered_map>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Unowned STEP record. Complex records have an empty type and named components.
 */
struct StepRecord {
    /**
     * @brief Entity type and attributes excluding the enclosing parentheses.
     */
    std::string_view type_, fields_;

    /**
     * @brief Retrieves the matching part of a simple or complex record.
     * @param key Requested entity name.
     * @param args Borrowed fields, valid only during decoding.
     * @return True for exactly one well-formed occurrence.
     */
    [[nodiscard]] bool Part(std::string_view key, std::string_view& args) const noexcept;
};

/**
 * @brief Temporary Part 21 table shared by every planar body in a single exchange.
 */
class StepModel {
public:

    /**
     * @brief Reads the exchange structure and resolves representation units.
     * @param bytes Borrowed complete file.
     * @param assembly Candidate product graph in body order.
     * @return Whole-table status before topology conversion.
     */
    [[nodiscard]] ReadStatus Parse(std::string_view bytes, Assembly& assembly);

    /**
     * @brief Looks up the exact record for a reference.
     * @param id STEP identifier.
     * @return A borrowed descriptor, empty when missing.
     */
    [[nodiscard]] StepRecord Get(unsigned id) const noexcept;

    /**
     * @brief Checks candidate split-edge IDs against all original records.
     * @param id Proposed shell-local identity.
     * @return True for any reserved record, including complex entities.
     */
    [[nodiscard]] bool Contains(unsigned id) const noexcept {
        return records_.contains(id);
    }

    /**
     * @brief Opens a fresh cursor only if the record has the expected simple type.
     * @param id STEP identifier.
     * @param type Required record type.
     * @return An empty cursor on a missing or mismatched record.
     */
    [[nodiscard]] StepCursor Args(unsigned id, std::string_view type) const noexcept;

    /**
     * @brief Returns supported solid and surface models in file order.
     * @return Root identifiers and scales to millimeters, borrowed from this table.
     */
    [[nodiscard]] std::span<const std::pair<unsigned, double>> Roots() const noexcept {
        return roots_;
    }

    /**
     * @brief Supplies open shell IDs to detect unconsumed sheet geometry.
     * @return Identifiers borrowed for the lifetime of this table.
     */
    [[nodiscard]] std::span<const unsigned> OpenShells() const noexcept {
        return open_shells_;
    }

    /**
     * @brief Returns the plane angle scale of one representation.
     * @param root Body or sheet identifier.
     * @return Radians per native angle, defaulting to one.
     */
    [[nodiscard]] double AngleScale(unsigned root) const noexcept {
        const auto it = angles_.find(root);
        return it == angles_.end() ? 1. : it->second;
    }

    /**
     * @brief Returns the last distance uncertainty applicable to a body context.
     * @param root Solid or sheet identifier.
     * @return Positive millimeters or zero when no length uncertainty applies.
     */
    [[nodiscard]] double Uncertainty(unsigned root) const noexcept {
        const auto it = uncertainty_.find(root);
        return it == uncertainty_.end() ? 0. : it->second;
    }

    /**
     * @brief Lists tensor, conical and cylindrical supports requiring a consumed face reference.
     * @return IDs borrowed for the duration of this exchange.
     */
    [[nodiscard]] std::span<const unsigned> Patches() const noexcept {
        return patches_;
    }

private:

    /**
     * @brief Validates the model representation references and associates length scales.
     * @param representations Candidate representations.
     * @param assembly Non-null for an instanced product.
     * @return Complete mapping status.
     */
    [[nodiscard]] ReadStatus Resolve(std::span<const unsigned> representations, Assembly* assembly);

    /**
     * @brief Associates shape definitions, mapped items and relative occurrences with body indices.
     * @param scales Millimeters per unit for each representation.
     * @param assembly Receives a verified graph in the candidate document.
     * @return Status before the independent shells are decoded.
     */
    [[nodiscard]] ReadStatus Products(
        const std::unordered_map<unsigned, double>& scales,
        Assembly&                                   assembly) const;

    /**
     * @brief Unique typed records and ordered root identifiers paired with unit factors.
     */
    std::unordered_map<unsigned, StepRecord> records_;
    std::unordered_map<unsigned, double>     angles_, uncertainty_;
    std::vector<std::pair<unsigned, double>> roots_;
    std::vector<unsigned>                    open_shells_, patches_;
};
}

}

#endif
