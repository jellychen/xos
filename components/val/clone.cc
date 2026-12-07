/**
 * @file clone.cc
 * @brief Implements independent copies of packed trees without recursive calls.
 */

#include "value.h"

#include "payload.h"

#include <array>
#include <memory>
#include <vector>

namespace XOS::Val {
namespace {

/** @brief Nesting levels tracked on the stack before allocating traversal scratch space. */
constexpr std::size_t kInlineDepth = 32;

/**
 * @brief Tracks the next child of one ancestor during a depth-first copy.
 */
struct CloneFrame {
    /** @brief Original container. */
    const Value* source_;
    /** @brief Newly allocated container being populated. */
    Value* destination_;
    /** @brief Next array or object entry to visit. */
    std::size_t index_;
};

}  // namespace

/**
 * @brief Copy the node and its inline children, postponing separate child allocations.
 * @param deferred Output flag set when any child needs another pass.
 * @return Independently owned data for this node.
 * @throws std::bad_alloc If the node cannot be allocated.
 */
Value Value::CloneNode(bool& deferred) const {
    if (!HasPayload()) {
        return *this;
    }
    if (type_ == Type::STRING) {
        Value result(*GetString());
        result.read_only_ = read_only_;
        return result;
    }
    if (type_ == Type::BUFFER) {
        auto result       = Buffer(*GetBuffer());
        result.read_only_ = read_only_;
        return result;
    }
    if (type_ == Type::OBJECT) {
        Value result(Type::OBJECT, data_.payload_->CopyObject(&deferred));
        result.read_only_ = read_only_;
        return result;
    }

    const auto size = data_.payload_->size_;
    auto* payload = Detail::Payload::Allocate(Type::ARRAY, Detail::PackedSize(size, sizeof(Value)));
    auto* items   = payload->Data<Value>();
    const auto* source = data_.payload_->Elements();
    for (std::size_t index = 0; index < size; ++index) {
        if (source[index].HasPayload()) {
            std::construct_at(items + index);
            deferred = true;
        } else {
            std::construct_at(items + index, source[index]);
        }
    }
    payload->size_ = size;
    Value result(Type::ARRAY, payload);
    result.read_only_ = read_only_;
    return result;
}

/**
 * @brief Traverse original and destination together, filling each owned child slot once.
 * @return Independent tree with all descendant data copied.
 * @throws std::bad_alloc If a payload or traversal stack cannot be allocated.
 */
Value Value::Clone() const {
    bool  deferred = false;
    Value result   = CloneNode(deferred);
    if (!deferred) {
        return result;
    }

    // Ordinary message depths need no traversal allocations. The overflow stack stays on the heap.
    std::array<CloneFrame, kInlineDepth> frames;
    std::vector<CloneFrame>              overflow;
    frames[0]         = {this, &result, 0};
    std::size_t depth = 1;

    while (depth != 0) {
        auto& frame  = depth <= frames.size() ? frames[depth - 1] : overflow.back();
        auto* output = frame.destination_->data_.payload_;
        if (frame.index_ == output->size_) {
            if (depth > frames.size()) {
                overflow.pop_back();
            }
            --depth;
            continue;
        }

        const auto   index   = frame.index_++;
        const auto*  source  = frame.source_;
        const bool   isArray = source->type_ == Type::ARRAY;
        const Value& child   = isArray ? source->data_.payload_->Elements()[index]
                                       : source->data_.payload_->Members()[index].value_;
        if (!child.HasPayload()) {
            continue;
        }
        Value& destination =
            isArray ? output->Data<Value>()[index] : output->Members()[index].value_;
        deferred    = false;
        destination = child.CloneNode(deferred);

        // Only containers with heap-backed descendants require another traversal frame.
        if (deferred) {
            const CloneFrame next{&child, &destination, 0};
            if (depth < frames.size()) {
                frames[depth] = next;
            } else {
                overflow.push_back(next);
            }
            ++depth;
        }
    }
    return result;
}

}  // namespace XOS::Val
