/**
 * @file step-assembly.cc
 * @brief Resolves STEP products and placements without replicating solid boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-space.h"

#include <algorithm>
#include <unordered_set>
#include <glm/gtc/matrix_inverse.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using View  = std::string_view;
using Index = std::unordered_map<unsigned, unsigned>;
using Keys  = std::unordered_set<std::uint64_t>;

/**
 * @brief Ordered representation references and their optional positioning operator.
 */
struct Relation {
    /**
     * @brief Representation IDs in declared order. A zero operator denotes a plain link.
     */
    unsigned first_, second_, op_ = 0;
};

/**
 * @brief Packs a pair of STEP record numbers into one lookup key.
 * @param group Connected representation group.
 * @param item Listed entity.
 * @return Collision-free ordered key.
 */
std::uint64_t Key(unsigned group, unsigned item) noexcept {
    return (std::uint64_t(group) << 32) | item;
}

/**
 * @brief Finds the representative of plain shape links with path halving.
 * @param groups Parent table containing every known representation.
 * @param rep Checked representation identifier.
 * @return Canonical group identifier.
 */
unsigned Group(Index& groups, unsigned rep) {
    while (groups.at(rep) != rep) {
        auto& parent = groups.at(rep);
        parent       = groups.at(parent);
        rep          = parent;
    }
    return rep;
}

/**
 * @brief Consumes a possibly omitted description and its following comma.
 * @param input Cursor at a description.
 * @return True for a quoted string or an omitted value.
 */
bool Description(StepCursor& input) noexcept {
    return (input.Take("$") && input.Take(",")) || input.Label();
}

/**
 * @brief Copies a quoted STEP label and restores doubled apostrophes.
 * @param input Cursor at the label.
 * @param value Destination owned by the product structure.
 * @return True on a complete quoted field followed by another field.
 */
bool Label(StepCursor& input, std::string& value) {
    const auto label = input.Next();
    if (!label.starts_with('\'') || !input.Take(",")) {
        return false;
    }
    value.clear();
    for (std::size_t i = 1; i + 1 < label.size(); ++i) {
        value.push_back(label[i]);
        if (label[i] == '\'') {
            ++i;
        }
    }
    return true;
}

/**
 * @brief Reads the represented object of a property or shape definition.
 * @param model Borrowed STEP exchange.
 * @param id Property entity ID.
 * @param object Referenced definition or occurrence.
 * @return True on a complete association.
 */
bool Property(const StepModel& model, unsigned id, unsigned& object) {
    const auto row = model.Get(id);
    StepCursor input(row.fields_);
    return (row.type_ == "PRODUCT_DEFINITION_SHAPE" || row.type_ == "PROPERTY_DEFINITION") &&
           input.Label() && Description(input) && input.Reference(object) && input.Done();
}

/**
 * @brief Resolves a product name through its formation.
 * @param model Borrowed STEP exchange.
 * @param id Product definition ID.
 * @param name Destination for the product name.
 * @return False for broken definition, formation or product references.
 */
bool Product(const StepModel& model, unsigned id, std::string& name) {
    StepCursor definition(model.Get(id).fields_);
    unsigned   formation, product;
    if (!definition.Label() || !Description(definition) || !definition.Reference(formation)) {
        return false;
    }
    const auto row = model.Get(formation);
    StepCursor fields(row.fields_);
    if ((row.type_ != "PRODUCT_DEFINITION_FORMATION" &&
         row.type_ != "PRODUCT_DEFINITION_FORMATION_WITH_SPECIFIED_SOURCE") ||
        !fields.Label() || !Description(fields) || !fields.Reference(product)) {
        return false;
    }
    auto source = model.Args(product, "PRODUCT");
    return source.Label() && Label(source, name);
}

/**
 * @brief Extracts simple and complex relationships and their optional transformation.
 * @param row Relationship entity.
 * @param link Destination for the two ordered sides and operator.
 * @return True only for complete relationships.
 */
bool Relationship(const StepRecord& row, Relation& link) {
    View fields = row.fields_;
    if (row.type_.empty()) {
        View op;
        if (!row.Part("REPRESENTATION_RELATIONSHIP", fields)) {
            return false;
        }
        if (row.Part("REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION", op)) {
            StepCursor input(op);
            if (!input.Reference(link.op_) || !input.Done()) {
                return false;
            }
        }
    }
    StepCursor input(fields);
    return input.Label() && Description(input) && input.Reference(link.first_) &&
           input.Link(link.second_) &&
           (row.type_ != "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION" ||
            input.Link(link.op_)) &&
           input.Done();
}

/**
 * @brief Resolves a child frame in the parent's space using the units of each side.
 * @param model Borrowed STEP records.
 * @param link Ordered relationship.
 * @param firstChild True when the child is the first representation.
 * @param groups Canonical representation groups.
 * @param listed Frame membership by group.
 * @param scales Per-representation length factors.
 * @param result Receives the child-to-parent map.
 * @return False on a missing placement or singular frame.
 */
bool Position(
    const StepModel&                            model,
    const Relation&                             link,
    bool                                        firstChild,
    const Index&                                groups,
    const Keys&                                 listed,
    const std::unordered_map<unsigned, double>& scales,
    glm::dmat4&                                 result) {
    const StepSpace second(model, scales.at(link.second_));
    if (model.Get(link.op_).type_ != "ITEM_DEFINED_TRANSFORMATION") {
        return second.Frame(link.op_, result);
    }
    auto     fields = model.Args(link.op_, "ITEM_DEFINED_TRANSFORMATION");
    unsigned a, b;
    if (!fields.Label() || !Description(fields) || !fields.Reference(a) || !fields.Link(b) ||
        !fields.Done()) {
        return false;
    }

    /*
     * Some exporters reverse the two items. Only exclusive membership can
     * disambiguate them. A common origin listed by both groups says nothing.
     */
    const auto side = [&](unsigned item) {
        const auto x = listed.contains(Key(groups.at(link.first_), item));
        const auto y = listed.contains(Key(groups.at(link.second_), item));
        return x == y ? 0 : x ? 1 : 2;
    };
    const auto left = side(a), right = side(b);
    if ((left == 2 && right != 2) || (right == 1 && left != 1)) {
        std::swap(a, b);
    }
    glm::dmat4 firstFrame, secondFrame;
    if (!StepSpace(model, scales.at(link.first_)).Frame(a, firstFrame) ||
        !second.Frame(b, secondFrame)) {
        return false;
    }
    result = firstChild ? secondFrame * glm::affineInverse(firstFrame)
                        : firstFrame * glm::affineInverse(secondFrame);
    return true;
}
}

/**
 * @brief Collects product definitions, representation groups and occurrence placements.
 * @param scales Millimeters per representation unit, resolved before decoding shapes.
 * @param assembly Receives the product graph. Only a complete graph can be published.
 * @return Rejection for broken references, orphaned shapes or ambiguous placements.
 */
ReadStatus StepModel::Products(
    const std::unordered_map<unsigned, double>& scales,
    Assembly&                                   assembly) const {
    Index                                  groups, definitions, bodyIndices, placements;
    std::unordered_map<unsigned, Relation> links;
    std::vector<unsigned>                  products, uses, shapes, contexts, reps;
    Keys                                   listed, owns;
    std::unordered_set<unsigned>           transforms, mapped, positioned;
    for (unsigned i = 0; i < roots_.size(); ++i) {
        bodyIndices.emplace(roots_[i].first, i);
    }
    for (const auto& [rep, scale] : scales) {
        groups.emplace(rep, rep);
        reps.push_back(rep);
    }

    /*
     * Plain relationships link a part's named representation with the shape
     * holding its B-reps. Do not join the two sides of a placement.
     */
    for (const auto& [id, row] : records_) {
        const auto type = row.type_;
        View       fields;
        if (type == "PRODUCT_DEFINITION" ||
            type == "PRODUCT_DEFINITION_WITH_ASSOCIATED_DOCUMENTS") {
            products.push_back(id);
        } else if (
            type == "NEXT_ASSEMBLY_USAGE_OCCURRENCE" || type == "ASSEMBLY_COMPONENT_USAGE" ||
            type == "SPECIFIED_HIGHER_USAGE_OCCURRENCE") {
            uses.push_back(id);
        } else if (type == "SHAPE_DEFINITION_REPRESENTATION") {
            shapes.push_back(id);
        } else if (type == "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION") {
            contexts.push_back(id);
        } else if (type == "ITEM_DEFINED_TRANSFORMATION") {
            transforms.insert(id);
        } else if (type == "MAPPED_ITEM") {
            mapped.insert(id);
        } else if (
            type == "REPRESENTATION_RELATIONSHIP" || type == "SHAPE_REPRESENTATION_RELATIONSHIP" ||
            type == "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION" ||
            (type.empty() && row.Part("REPRESENTATION_RELATIONSHIP", fields))) {
            Relation link;
            if (!Relationship(row, link) || !groups.contains(link.first_) ||
                !groups.contains(link.second_)) {
                return ReadStatus::INVALID;
            }
            if (link.op_) {
                positioned.insert(id);
            } else {
                const auto a = Group(groups, link.first_), b = Group(groups, link.second_);
                groups[a] = b;
            }
            links.emplace(id, link);
        }
    }
    if (products.empty() || products.size() > 100000 || uses.size() > 100000) {
        return products.empty() ? ReadStatus::INVALID : ReadStatus::LIMIT;
    }
    for (const auto rep : reps) {
        groups[rep] = Group(groups, rep);
    }

    /*
     * Follow the ordered entity table used by the reference reader even when
     * declarations precede their targets or arrive in reverse order.
     */
    std::ranges::sort(products);
    std::ranges::sort(uses);
    std::ranges::sort(shapes);
    std::ranges::sort(reps);
    auto& parts = assembly.parts_;
    parts.reserve(products.size());
    std::size_t nameBudget = kMaxBytes;
    for (const auto id : products) {
        definitions.emplace(id, unsigned(parts.size()));
        if (!Product(*this, id, parts.emplace_back().name_)) {
            return ReadStatus::INVALID;
        }
        if (parts.back().name_.size() > nameBudget) {
            return ReadStatus::LIMIT;
        }
        nameBudget -= parts.back().name_.size();
    }
    std::unordered_map<unsigned, std::vector<unsigned>> owners;
    for (const auto id : shapes) {
        StepCursor input(Get(id).fields_);
        unsigned   property, rep, definition;
        if (!input.Reference(property) || !input.Link(rep) || !input.Done() ||
            !Property(*this, property, definition)) {
            return ReadStatus::INVALID;
        }
        if (definitions.contains(definition)) {
            if (!groups.contains(rep)) {
                return ReadStatus::UNSUPPORTED;
            }
            const auto group = groups.at(rep);
            if (owns.insert(Key(group, definition)).second) {
                owners[group].push_back(definitions.at(definition));
            }
        }
    }
    for (const auto id : contexts) {
        StepCursor input(Get(id).fields_);
        unsigned   rel, property, use;
        if (!input.Reference(rel) || !input.Link(property) || !input.Done() ||
            !links.contains(rel) || !Property(*this, property, use) ||
            !placements.emplace(use, rel).second) {
            return ReadStatus::INVALID;
        }
    }

    /*
     * A mapped representation may have no product definition of its own.
     * Give each map source one reusable local definition. Mapping an origin
     * to a target has the same effect as placing that definition as a child.
     */
    Index                 sources;
    std::vector<unsigned> mapOrder(mapped.begin(), mapped.end());
    std::ranges::sort(mapOrder);
    for (const auto item : mapOrder) {
        auto     input = Args(item, "MAPPED_ITEM");
        unsigned map, origin, rep;
        if (!input.Label() || !input.Reference(map)) {
            return ReadStatus::INVALID;
        }
        auto fields = Args(map, "REPRESENTATION_MAP");
        if (!fields.Reference(origin) || !fields.Link(rep) || !fields.Done() ||
            !groups.contains(rep)) {
            return ReadStatus::INVALID;
        }
        const auto group = groups.at(rep);
        if (sources.emplace(group, unsigned(parts.size())).second) {
            owners[group].push_back(unsigned(parts.size()));
            parts.emplace_back();
        }
    }
    std::size_t budget = kMaxRecords;
    for (const auto rep : reps) {
        StepCursor fields(Get(rep).fields_);
        View       items;
        if (!fields.Label() || !fields.Group(items)) {
            return ReadStatus::INVALID;
        }
        const auto group = groups.at(rep);
        StepCursor list(items);
        do {
            unsigned item;
            if (!list.Reference(item)) {
                return ReadStatus::INVALID;
            }
            if (Get(item).type_ == "AXIS2_PLACEMENT_3D") {
                listed.insert(Key(group, item));
                continue;
            }
            const auto& targets = owners[group];
            if (targets.empty() || targets.size() > budget) {
                return targets.empty() ? ReadStatus::INVALID : ReadStatus::LIMIT;
            }
            budget -= targets.size();
            if (const auto body = bodyIndices.find(item); body != bodyIndices.end()) {
                for (const auto target : targets) {
                    parts[target].bodies_.push_back(body->second);
                }
                continue;
            }
            if (!mapped.erase(item)) {
                return ReadStatus::INVALID;
            }
            auto       input = Args(item, "MAPPED_ITEM");
            Occurrence use;
            unsigned   map, target, origin, source;
            if (!Label(input, use.name_) || !input.Reference(map) || !input.Link(target) ||
                !input.Done()) {
                return ReadStatus::INVALID;
            }
            auto       fieldsMap = Args(map, "REPRESENTATION_MAP");
            glm::dmat4 from, to;
            if (!fieldsMap.Reference(origin) || !fieldsMap.Link(source) || !fieldsMap.Done() ||
                !StepSpace(*this, scales.at(source)).Frame(origin, from) ||
                !StepSpace(*this, scales.at(rep)).Frame(target, to)) {
                return ReadStatus::INVALID;
            }
            use.part_      = sources.at(groups.at(source));
            use.transform_ = to * glm::affineInverse(from);
            if (use.name_.size() > nameBudget / targets.size()) {
                return ReadStatus::LIMIT;
            }
            nameBudget -= use.name_.size() * targets.size();
            for (const auto owner : targets) {
                parts[owner].children_.push_back(use);
            }
        } while (list.Take(","));
    }
    for (const auto id : uses) {
        StepCursor input(Get(id).fields_);
        Occurrence use;
        unsigned   parent, child;
        if (!Label(input, use.name_) || !input.Label() || !Description(input) ||
            !input.Reference(parent) || !input.Link(child) || !definitions.contains(parent) ||
            !definitions.contains(child)) {
            return ReadStatus::INVALID;
        }
        use.part_ = definitions.at(child);
        if (const auto p = placements.find(id); p != placements.end()) {
            const auto& link  = links.at(p->second);
            const auto  first = groups.at(link.first_), second = groups.at(link.second_);
            const bool  forward =
                owns.contains(Key(first, child)) && owns.contains(Key(second, parent));
            const bool reverse =
                owns.contains(Key(second, child)) && owns.contains(Key(first, parent));
            if ((!forward && !reverse) ||
                (link.op_ &&
                 !Position(*this, link, forward, groups, listed, scales, use.transform_))) {
                return ReadStatus::INVALID;
            }
            positioned.erase(p->second);
            transforms.erase(link.op_);
            placements.erase(p);
        }
        parts[definitions.at(parent)].children_.push_back(std::move(use));
    }
    if (!placements.empty() || !mapped.empty() || !transforms.empty() || !positioned.empty() ||
        !assembly.IsValid(roots_.size())) {
        return ReadStatus::INVALID;
    }
    return ReadStatus::SUCCESS;
}
}

}
