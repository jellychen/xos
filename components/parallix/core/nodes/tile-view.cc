/**
 * @file tile-view.cc
 * @brief Lower static views and overlap-safe tile operations to shared word accesses.
 */

#include "tile-view.h"

#include "float16-access.h"
#include "linear-access.h"
#include "random.h"
#include "tile-planes.h"
#include "tile-access.h"
#include "tile-write.h"
#include "../dispatch.h"
#include "../ir/recording.h"

#include <algorithm>
#include <array>
#include <bit>
#include <memory>
#include <optional>
#include <utility>
#include <stdexcept>

namespace XOS::Parallix {

namespace {

/**
 * @brief A write identity shared by the lanes published in a single assignment.
 */
using Origin = std::pair<std::shared_ptr<const Value>, int>;

/**
 * @brief Source lane to seed lane, with negative entries for overwritten words.
 */
using Route = std::array<int, kGroupSize>;

/**
 * @brief A non-owning layout over shared words allocated in the current recording.
 */
struct Layout {
    /**
     * @brief Shared word at logical coordinate zero.
     */
    int base_;

    /**
     * @brief Positive extents in logical order.
     */
    TileShape shape_;

    /**
     * @brief Signed word distances between successive coordinates.
     */
    TileShape strides_;

    /**
     * @brief Encoding of each element.
     */
    TileType type_;

    /**
     * @brief First shared word of the original allocation, before slicing.
     */
    int start_;

    /**
     * @brief Latest producer of each allocation word, shared across all aliases.
     */
    std::shared_ptr<std::vector<Origin>> origins_;

    /**
     * @brief Dense order used when checking a transposed alias for reshape.
     */
    bool column_major_ = false;
};

/**
 * @brief Count elements while checking the capacity before each multiplication.
 * @param shape Logical extents.
 * @return Element count in the closed interval from one to the group size.
 * @throws std::invalid_argument For invalid or oversized dimensions.
 */
int Size(const TileShape& shape) {
    int count = 1;
    for (const int dimension : shape) {
        if (dimension < 1 || dimension > static_cast<int>(kGroupSize) / count) {
            throw std::invalid_argument("A tile must contain 1 to 64 elements");
        }
        count *= dimension;
    }
    return count;
}

/**
 * @brief Build compact row-major word strides.
 * @param shape Previously validated dimensions.
 * @return One stride per dimension, from slowest to fastest.
 */
TileShape Dense(const TileShape& shape) {
    TileShape strides(shape.size(), 1);
    for (auto i = shape.size(); i > 1; --i) {
        strides[i - 2] = strides[i - 1] * shape[i - 1];
    }
    return strides;
}

/**
 * @brief Resolve the encoding of one register element.
 * @param value Scalar node.
 * @return Matching tile representation.
 * @throws std::logic_error For unsupported elements or invalid handles.
 */
TileType Encoding(Value value) {
    if (Detail::IsBinary16(value)) {
        return TileType::F16;
    }
    const auto& type = Detail::Recording::Current().Resolve(value).type_;
    if (type == "f32") {
        return TileType::F32;
    }
    if (type == "u32") {
        return TileType::U32;
    }
    throw std::logic_error("Tile elements must be f16, f32 or u32");
}

/**
 * @brief Keep static layout metadata in the current builder.
 * @param layout Allocated tile or checked alias.
 * @return Handle valid only in the current uniform region.
 * @throws std::logic_error For divergent or invalid graph construction.
 */
Value Keep(const Layout& layout) {
    auto& recording = Detail::Recording::Current();
    recording.RequireUniform();
    return recording.Keep(layout, UInt(layout.base_));
}

/**
 * @brief Convert a packed lane to an address in a strided tile.
 * @param layout Target word layout.
 * @param lane In-range logical index.
 * @return Shared memory word index.
 * @throws std::logic_error For invalid graph operands.
 */
Value Address(const Layout& layout, Value lane) {
    auto address = UInt(layout.base_);
    if (layout.strides_ == Dense(layout.shape_)) {
        return address + lane;
    }

    /*
     * A reversed axis has a negative stride. The checked end points keep
     * the final unsigned modular sum inside the original allocation.
     */
    for (auto i = layout.shape_.size(); i > 0; --i) {
        if (layout.shape_[i - 1] > 1) {
            const auto width      = UInt(layout.shape_[i - 1]);
            const auto coordinate = i == 1 ? lane : lane % width;
            address =
                address + coordinate * UInt(static_cast<std::uint32_t>(layout.strides_[i - 1]));
            if (i > 1) {
                lane = lane / width;
            }
        }
    }
    return address;
}

/**
 * @brief Locate the original storage slot for a static view coordinate.
 * @param layout Checked layout, possibly strided or reversed.
 * @param lane Row-major logical element.
 * @return Relative word index in the allocation.
 */
int Slot(const Layout& layout, int lane) {
    int offset = layout.base_ - layout.start_;
    for (auto axis = layout.shape_.size(); axis > 0; --axis) {
        const auto width = layout.shape_[axis - 1];
        offset += (lane % width) * layout.strides_[axis - 1];
        lane /= width;
    }
    return offset;
}

/**
 * @brief Transpose a static lane permutation or broadcast.
 * @param seed Incoming register gradient.
 * @param route Output lane serving each producer, or -1 for an inactive producer.
 * @return One gradient per original lane.
 * @throws std::logic_error For nonuniform exchange or invalid precision.
 */
Value RouteSeed(Value seed, const Route& route) {
    /*
     * Dense reshape and squeeze are identities. Collapse each surviving
     * contiguous run into one range test and avoid exchanges for masks.
     */
    bool identity = true, local = true;
    for (int i = 0; i < static_cast<int>(kGroupSize); ++i) {
        identity &= route[i] == i;
        local &= route[i] < 0 || route[i] == i;
    }
    if (identity) {
        return seed;
    }
    const auto lane  = TileLane();
    auto       index = UInt(kGroupSize);
    for (int i = 0; i < static_cast<int>(kGroupSize);) {
        if (route[i] < 0) {
            ++i;
            continue;
        }
        int       end = i + 1;
        const int step =
            end < static_cast<int>(kGroupSize) && route[end] >= 0 ? route[end] - route[i] : 0;
        while (end < static_cast<int>(kGroupSize) && route[end] >= 0 &&
               route[end] == route[i] + (end - i) * step) {
            ++end;
        }
        const auto position = lane - UInt(i);
        const auto target =
            step ? UInt(route[i]) + position * UInt(static_cast<unsigned>(step)) : UInt(route[i]);
        index = Select(position < UInt(end - i), target, index);
        i     = end;
    }
    if (local) {
        return Select(index < UInt(kGroupSize), seed, Detail::FloatLike(seed, 0));
    }
    const bool half   = Detail::IsBinary16(seed);
    const auto result = TileExtract(half ? Float(seed) : seed, index);
    return half ? Float16(result) : result;
}

/**
 * @brief Freeze the producers visible through a view at this exact read.
 * @param layout Source layout before any subsequent assignment.
 * @param output Newly read register or sum along one axis.
 * @param axis Eliminated sum axis, or -1 for an ordinary read.
 * @param index Optional source coordinate for a direct shared gather.
 * @return Snapshot with a reverse rule for each live written region.
 * @throws std::logic_error For invalid snapshots or uninitialized gradient paths.
 */
Value Snapshot(
    const Layout&        layout,
    Value                output,
    int                  axis  = -1,
    std::optional<Value> index = std::nullopt) {
    if (layout.type_ == TileType::U32) {
        return output;
    }
    std::vector<const Value*> writers;
    std::vector<Value>        inputs;
    std::vector<Route>        routes;
    const auto                count = Size(layout.shape_);
    const int                 width = axis < 0 ? 1 : layout.shape_[axis];
    const int                 inner = axis < 0 ? 1 : Dense(layout.shape_)[axis];
    for (int i = 0; i < count; ++i) {
        const auto& [source, from] = layout.origins_->at(Slot(layout, i));
        if (!source) {
            throw std::logic_error("Shared tile read before initialization");
        }
        const auto at = std::find(writers.begin(), writers.end(), source.get()) - writers.begin();
        if (static_cast<std::size_t>(at) == writers.size()) {
            writers.push_back(source.get());
            inputs.push_back(*source);
            routes.emplace_back().fill(-1);
        }
        routes[at][from] = i / (width * inner) * inner + i % inner;
    }
    return Detail::Recording::Current().WithPullbacks(
        inputs, output, [routes = std::move(routes), index](Value seed) {
            if (index) {
                seed = Detail::TileGatherAdjoint(*index, seed);
            }
            std::vector<Value> slopes;
            slopes.reserve(routes.size());
            for (const auto& route : routes) {
                slopes.push_back(RouteSeed(seed, route));
            }
            return slopes;
        });
}

/**
 * @brief Store a packed register tile and publish it to all lanes.
 * @param dst Checked shared destination.
 * @param value Scalar per lane with the destination encoding.
 * @param publish Fence the last independent component store before any reader.
 * @throws std::logic_error For invalid or divergent operations.
 */
void Write(const Layout& dst, Value value, bool publish = true) {
    auto&      recording = Detail::Recording::Current();
    const auto lane      = TileLane();
    const auto word      = dst.type_ == TileType::F32   ? AsUInt(value)
                           : dst.type_ == TileType::F16 ? Bits16(value)
                                                        : value;
    const auto store     = [&] {
        const auto address = Address(dst, lane);
        recording.Append(Op::GROUP_STORE, "void", std::array{address, word}, 0);
    };
    const auto count = Size(dst.shape_);
    if (dst.type_ != TileType::U32) {
        const auto writer = std::make_shared<const Value>(value);
        for (int i = 0; i < count; ++i) {
            dst.origins_->at(Slot(dst, i)) = {writer, i};
        }
    }
    if (count == static_cast<int>(kGroupSize)) {
        store();
    } else {
        If(lane < UInt(count), store);
    }
    if (publish) {
        recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
    }
}

/**
 * @brief Resolve shared storage or promote a register input once.
 * @param value Tile handle or scalar per lane.
 * @return A layout with valid shared storage.
 * @throws std::logic_error For invalid graph operations.
 */
Layout Shared(Value value) {
    auto& recording = Detail::Recording::Current();
    recording.RequireGroup();
    if (!Detail::IsTile(value)) {
        value = TileFromLanes({kGroupSize}, value);
    }
    return recording.Recall<Layout>(value);
}

/**
 * @brief Derive a checked rectangular alias without touching device data.
 * @param source Source tile.
 * @param offset Starting coordinates, one per dimension.
 * @param shape Positive output extents.
 * @param step Optional signed strides in source coordinates.
 * @return Alias with adjusted base word and strides.
 * @throws std::invalid_argument For invalid ranks, extents, steps or coordinates.
 */
Layout
Window(Layout source, const TileShape& offset, const TileShape& shape, const TileShape& step) {
    const auto rank = source.shape_.size();
    if (offset.size() != rank || shape.size() != rank || (!step.empty() && step.size() != rank)) {
        throw std::invalid_argument("Tile view rank mismatch");
    }
    (void)Size(shape);
    for (std::size_t i = 0; i < rank; ++i) {
        const auto start  = offset[i];
        const auto stride = step.empty() ? 1 : step[i];
        const auto end    = start + std::int64_t(shape[i] - 1) * stride;
        if (!stride || start < 0 || start >= source.shape_[i] || end < 0 ||
            end >= source.shape_[i]) {
            throw std::invalid_argument("Tile view outside source or zero step");
        }
        source.base_ += start * source.strides_[i];
        if (shape[i] > 1) {
            source.strides_[i] *= stride;
        }
    }
    source.shape_ = shape;
    return source;
}

/**
 * @brief Record a component group without introducing a device-side descriptor.
 * @param rows Vector length or matrix height.
 * @param columns Matrix width or zero for a vector.
 * @param tiles Owned component handles in row-major order.
 * @return Scoped handle to the complete group.
 * @throws std::logic_error Outside a uniform recording.
 */
Value KeepPlanes(std::size_t rows, std::size_t columns, std::vector<Value>&& tiles) {
    const auto planes = std::make_shared<const Detail::TilePlanes>(
        Detail::TilePlanes{rows, columns, std::move(tiles)});
    return Detail::Recording::Current().Keep(planes, UInt(0));
}

/**
 * @brief Apply the same aliasing operation to every plane without moving its data.
 * @param planes Component group borrowed during recording.
 * @param view Scalar view operation called once per component.
 * @return A tile retaining the original element shape.
 * @throws std::logic_error For an invalid view or scope.
 */
Value PlaneView(const Detail::TilePlanes& planes, const auto& view) {
    std::vector<Value> result;
    result.reserve(planes.tiles_.size());
    for (auto plane : planes.tiles_) {
        result.push_back(view(plane));
    }
    return KeepPlanes(planes.rows_, planes.columns_, std::move(result));
}

/**
 * @brief Reconstruct an element from the corresponding scalar snapshots.
 * @param planes Element shape and component handles.
 * @param index Optional flat lane index. Omit to read each thread's own element.
 * @return Plain vector or matrix with independent derivative paths.
 * @throws std::logic_error For invalid reads or scope.
 */
Value ReadPlanes(const Detail::TilePlanes& planes, std::optional<Value> index = std::nullopt) {
    std::vector<Value> values;
    values.reserve(planes.tiles_.size());
    for (auto plane : planes.tiles_) {
        values.push_back(index ? Detail::ExtractView(plane, *index) : TileRead(plane));
    }
    return Detail::PackLinear(planes.rows_, planes.columns_, std::move(values));
}

}  // namespace

/**
 * @brief Materialize a per-lane result in fresh storage with a fixed shape.
 * @param shape One to five positive extents with at most 64 elements.
 * @param value Scalar, FP32 vector or FP32 matrix per lane. Only the logical lanes contribute.
 * @return New shared tile.
 * @throws std::logic_error For invalid operations or exhausted shared storage.
 */
Value TileFromLanes(const TileShape& shape, Value value) {
    auto& recording = Detail::Recording::Current();
    if (Detail::IsLinear(value)) {
        const auto data = Detail::ReadLinear(value);
        if (data->kind_ != Detail::LinearKind::PLAIN ||
            Encoding(data->elements_.front()) != TileType::F32) {
            throw std::invalid_argument("Expected an FP32 vector or matrix tile element");
        }

        /*
         * Each component owns disjoint storage. A single publication barrier
         * is sufficient for all planes, including partially occupied groups.
         */
        std::vector<Value> planes;
        planes.reserve(data->elements_.size());
        for (auto element : data->elements_) {
            const auto plane = TileEmpty(shape);
            planes.push_back(plane);
            Write(
                recording.Recall<Layout>(plane), element, planes.size() == data->elements_.size());
        }
        return KeepPlanes(data->rows_, data->columns_, std::move(planes));
    }
    const auto result = TileEmpty(shape, Encoding(value));
    Write(recording.Recall<Layout>(result), value);
    return result;
}

/**
 * @brief Allocate uninitialized shared storage for one workgroup.
 * @param shape One to five positive extents with at most 64 elements in total.
 * @param type Element representation.
 * @return Mutable handle. Assign every element before its first read.
 * @throws std::logic_error For invalid shape, type, capacity or recording scope.
 */
Value TileEmpty(const TileShape& shape, TileType type) {
    if (shape.empty() || shape.size() > 5 ||
        (type != TileType::F32 && type != TileType::F16 && type != TileType::U32)) {
        throw std::invalid_argument("Invalid tile rank or type");
    }
    const auto base  = Detail::Recording::Current().ReserveGroup(Size(shape));
    const auto start = static_cast<int>(base);
    auto       origins =
        type == TileType::U32 ? nullptr : std::make_shared<std::vector<Origin>>(Size(shape));
    return Keep({start, shape, Dense(shape), type, start, std::move(origins)});
}

/**
 * @brief Fill a shaped tile from the designated workgroup lane.
 * @param shape One to five positive dimensions with a product up to 64.
 * @param value Floating value in each lane.
 * @param index Uniform unsigned lane to broadcast.
 * @return Shared tile containing the selected value in every element.
 * @throws std::logic_error For invalid shapes, types or nonuniform participation.
 */
Value TileFromThread(const TileShape& shape, Value value, Value index) {
    return TileFromLanes(shape, TileFromThread(value, index));
}

/**
 * @brief Inspect the shape at recording time.
 * @param tile Shared tile or distributed register.
 * @return Logical dimensions. A register tile is a vector of 64 elements.
 * @throws std::logic_error For invalid tile operands.
 */
TileShape TileShapeOf(Value tile) {
    auto& recording = Detail::Recording::Current();
    recording.RequireUniform();
    if (const auto planes = Detail::PlanesOf(tile)) {
        return TileShapeOf(planes->tiles_.front());
    }
    if (Detail::IsTile(tile)) {
        return recording.Recall<Layout>(tile).shape_;
    }
    recording.RequireGroup();
    (void)Encoding(tile);
    return {kGroupSize};
}

/**
 * @brief Read a snapshot into consecutive lanes in logical order.
 * @param tile Shared tile, view or distributed register.
 * @return One scalar, vector or matrix per lane, padded with zeros after the final element.
 * @throws std::logic_error For invalid tile operands or divergent participation.
 */
Value TileRead(Value tile) {
    auto& recording = Detail::Recording::Current();
    recording.RequireGroup();
    if (const auto planes = Detail::PlanesOf(tile)) {
        return ReadPlanes(*planes);
    }
    if (!Detail::IsTile(tile)) {
        (void)Encoding(tile);
        return tile;
    }

    /*
     * Unused lanes must not touch another tile or any uninitialized
     * padding. A later assignment fences all outstanding readers.
     */
    const auto layout = recording.Recall<Layout>(tile);
    const auto count  = Size(layout.shape_);
    const auto lane   = TileLane();
    const auto load   = [&] {
        const auto address = Address(layout, lane);
        return recording.Append(Op::GROUP_LOAD, "u32", std::array{address}, 0);
    };
    auto word = UInt(0);
    if (count == static_cast<int>(kGroupSize)) {
        word = load();
    } else {
        const auto result = Local(word);
        If(lane < UInt(count), [&] { result.Set(load()); });
        word = result.Get();
    }
    if (layout.type_ == TileType::U32) {
        return word;
    }
    return Snapshot(layout, layout.type_ == TileType::F16 ? AsFloat16(word) : AsFloat(word));
}

/**
 * @brief Reinterpret a dense tile in row-major order without changing its element count.
 * @param tile Shared tile or distributed register promoted to a new shared allocation.
 * @param shape One to five dimensions. One dimension may be inferred using -1.
 * @return Mutable alias of the shared storage.
 * @throws std::logic_error For incompatible size, noncontiguous layout or invalid operands.
 */
Value TileReshape(Value tile, const TileShape& shape) {
    if (const auto planes = Detail::PlanesOf(tile)) {
        return PlaneView(*planes, [&](Value plane) { return TileReshape(plane, shape); });
    }
    auto source   = Shared(tile);
    auto expected = Dense(source.shape_);
    if (source.column_major_) {
        int stride = 1;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            expected[i] = stride;
            stride *= source.shape_[i];
        }
    }
    if (shape.empty() || shape.size() > 5 || source.strides_ != expected) {
        throw std::invalid_argument("TileReshape requires a dense tile and rank 1 through 5");
    }
    const auto count      = Size(source.shape_);
    auto       dimensions = shape;
    const auto inferred   = std::find(dimensions.begin(), dimensions.end(), -1);
    if (inferred != dimensions.end()) {
        *inferred = 1;
        *inferred = count / Size(dimensions);
    }
    if (Size(dimensions) != count) {
        throw std::invalid_argument("TileReshape changes the number of elements");
    }
    /*
     * Reshape aliases dense physical storage, including column-major
     * transpose views. The destination receives compact row-major strides.
     */
    source.column_major_ = false;
    source.shape_        = dimensions;
    source.strides_      = Dense(dimensions);
    return Keep(source);
}

/**
 * @brief Alias a strided window or index leading axes of a shared tile.
 * @param tile Source tile. A register input is promoted to new shared storage.
 * @param offset Nonnegative starting coordinates.
 * @param shape Output extents. Omit to index leading axes and retain the remaining axes.
 * @param step Optional nonzero signed steps for an explicit window.
 * @return Mutable alias, including reversed windows for negative steps.
 * @throws std::logic_error For rank, stride, bounds or scope errors.
 */
Value TileView(Value tile, const TileShape& offset, const TileShape& shape, const TileShape& step) {
    if (const auto planes = Detail::PlanesOf(tile)) {
        return PlaneView(
            *planes, [&](Value plane) { return TileView(plane, offset, shape, step); });
    }
    auto source = Shared(tile);
    if (!shape.empty()) {
        return Keep(Window(std::move(source), offset, shape, step));
    }
    if (!step.empty() || offset.size() >= source.shape_.size()) {
        throw std::invalid_argument("TileView requires at least one remaining axis");
    }
    for (std::size_t i = 0; i < offset.size(); ++i) {
        if (offset[i] < 0 || offset[i] >= source.shape_[i]) {
            throw std::invalid_argument("Invalid tile coordinate");
        }
        source.base_ += offset[i] * source.strides_[i];
    }
    source.shape_.erase(source.shape_.begin(), source.shape_.begin() + offset.size());
    source.strides_.erase(source.strides_.begin(), source.strides_.begin() + offset.size());
    return Keep(source);
}

/**
 * @brief Remove unit axes without changing the surviving strides.
 * @param tile Source tile. A register input is promoted to new shared storage.
 * @param axes Optional axes, counting negative indices from the end. Empty removes all unit axes.
 * @return Mutable alias of the input storage.
 * @throws std::logic_error For invalid axes, nonunit extents or invalid operands.
 */
Value TileSqueeze(Value tile, const TileShape& axes) {
    if (const auto planes = Detail::PlanesOf(tile)) {
        return PlaneView(*planes, [&](Value plane) { return TileSqueeze(plane, axes); });
    }
    auto                source = Shared(tile);
    const auto          rank   = static_cast<int>(source.shape_.size());
    std::array<bool, 5> remove{};
    for (auto axis : axes) {
        if (axis < 0) {
            axis += rank;
        }
        if (axis < 0 || axis >= rank || source.shape_[axis] != 1) {
            throw std::invalid_argument("TileSqueeze requires a singleton axis");
        }
        remove[axis] = true;
    }
    for (int i = rank - 1; i >= 0; --i) {
        if (remove[i] || (axes.empty() && source.shape_[i] == 1)) {
            source.shape_.erase(source.shape_.begin() + i);
            source.strides_.erase(source.strides_.begin() + i);
        }
    }
    return Keep(source);
}

/**
 * @brief Copy a tile into a checked destination window with snapshot semantics.
 * @param destination Mutable shared tile or alias.
 * @param source Tile of matching rank and element type.
 * @param offset Starting coordinates in the destination, defaulting to the origin.
 * @throws std::logic_error For invalid types, layouts, bounds or graph operations.
 */
void TileAssign(Value destination, Value source, const TileShape& offset) {
    auto& recording = Detail::Recording::Current();
    if (const auto target = Detail::PlanesOf(destination)) {
        const auto input = Detail::PlanesOf(source);
        if (!input || input->rows_ != target->rows_ || input->columns_ != target->columns_) {
            throw std::invalid_argument("TileAssign requires matching component shapes");
        }

        /*
         * Views preserve component order and never alias another plane.
         * Overlapping regions within a plane use the ordinary snapshot rule.
         */
        for (std::size_t i = 0; i < target->tiles_.size(); ++i) {
            TileAssign(target->tiles_[i], input->tiles_[i], offset);
        }
        return;
    }
    const auto dst   = recording.Recall<Layout>(destination);
    const auto shape = TileShapeOf(source);
    const auto window =
        Window(dst, offset.empty() ? TileShape(shape.size(), 0) : offset, shape, {});
    const auto value = TileRead(source);
    if (Encoding(value) != dst.type_) {
        throw std::invalid_argument("TileAssign requires matching element types");
    }

    /*
     * Finish all prior reads before writing the first word, including
     * overlapping windows of the same allocation. Write publishes the result.
     */
    recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
    Write(window, value);
}

/**
 * @brief Convert every tile element to the requested scalar representation.
 * @param tile Shared or register tile.
 * @param type Target type. Unsigned conversion uses ToUInt saturation.
 * @return Converted tile of the same shape, with independent shared storage for views.
 * @throws std::logic_error For invalid operands or unsupported types.
 */
Value TileAsType(Value tile, TileType type) {
    if (type != TileType::F32 && type != TileType::F16 && type != TileType::U32) {
        throw std::invalid_argument("Unsupported tile type");
    }
    auto       value   = TileRead(tile);
    const auto current = Encoding(value);
    if (current != type) {
        const auto real = current == TileType::F32 ? value : Float(value);
        value = type == TileType::F16 ? Float16(real) : type == TileType::F32 ? real : ToUInt(real);
    }
    return Detail::IsTile(tile) ? TileFromLanes(TileShapeOf(tile), value) : value;
}

/**
 * @brief Apply a pure unary expression to every element.
 * @param tile Input register or shared tile.
 * @param operation Scalar function called during recording.
 * @return Independent result of the same shape.
 * @throws std::logic_error For an empty callback, invalid result or invalid operands.
 */
Value TileMap(Value tile, const std::function<Value(Value)>& operation) {
    if (!operation) {
        throw std::invalid_argument("Missing tile map operation");
    }
    const auto result = operation(TileRead(tile));
    (void)Encoding(result);
    return Detail::IsTile(tile) ? TileFromLanes(TileShapeOf(tile), result) : result;
}

/**
 * @brief Apply a pure binary expression element by element.
 * @param left First input tile.
 * @param right Second input of identical shape.
 * @param operation Scalar function called during recording.
 * @return Independent result of the same shape.
 * @throws std::logic_error For an empty callback, shape mismatch or invalid operands.
 */
Value TileMap(Value left, Value right, const std::function<Value(Value, Value)>& operation) {
    const auto shape = TileShapeOf(left);
    if (!operation || shape != TileShapeOf(right)) {
        throw std::invalid_argument("TileMap requires a binary operation and equal shapes");
    }
    const auto a      = TileRead(left);
    const auto b      = TileRead(right);
    const auto result = operation(a, b);
    (void)Encoding(result);
    return Detail::IsTile(left) || Detail::IsTile(right) ? TileFromLanes(shape, result) : result;
}

/**
 * @brief Apply a variadic map to three through eight tiles of identical shape.
 * @param tiles Input tiles in argument order, borrowed only during recording.
 * @param operation Scalar function invoked once with borrowed register snapshots.
 * @return Register result or independent shared tile when any argument is shared.
 * @throws std::logic_error For incompatible shapes, argument count, callback or result.
 */
Value TileMap(
    std::span<const Value>                              tiles,
    const std::function<Value(std::span<const Value>)>& operation) {
    if (!operation || tiles.size() < 3 || tiles.size() > 8) {
        throw std::invalid_argument(
            "Variadic TileMap requires a function and three to eight tiles");
    }
    const auto           shape = TileShapeOf(tiles.front());
    std::array<Value, 8> elements;
    bool                 shared = false;

    /*
     * Validate every shape before taking shared snapshots. The callback
     * cannot see a partial argument list if a later input has a bad rank.
     */
    for (auto tile : tiles) {
        if (TileShapeOf(tile) != shape) {
            throw std::invalid_argument("TileMap requires equal shapes");
        }
        shared |= Detail::IsTile(tile);
    }
    std::ranges::transform(tiles, elements.begin(), TileRead);
    const auto result = operation(std::span(elements).first(tiles.size()));
    (void)Encoding(result);
    return shared ? TileFromLanes(shape, result) : result;
}

/**
 * @brief Apply an inline variadic map to three through eight tiles of identical shape.
 * @param tiles Input tiles in argument order, borrowed only during recording.
 * @param operation Scalar function invoked once with borrowed register snapshots.
 * @return Register result or independent shared tile when any argument is shared.
 * @throws std::logic_error For incompatible shapes, argument count, callback or result.
 */
Value TileMap(
    std::initializer_list<Value>                        tiles,
    const std::function<Value(std::span<const Value>)>& operation) {
    return TileMap(std::span<const Value>(tiles), operation);
}

namespace {
/**
 * @brief Reduce one dimension of a tile without including padding.
 * @param tile Shared or register tile.
 * @param axis Zero-based axis in logical order.
 * @param combine Pure associative expression preserving the element type.
 * @param sum Attach a broadcast rule only for the built-in sum.
 * @return A shared tile with the reduced axis removed, or a one-element vector for rank one.
 * @throws std::logic_error For invalid axis, function, result type or tile operands.
 */
Value ReduceAxis(
    Value                                     tile,
    int                                       axis,
    const std::function<Value(Value, Value)>& combine,
    bool                                      sum) {
    auto& recording = Detail::Recording::Current();
    auto  layout    = Shared(tile);
    if (!combine || axis < 0 || static_cast<std::size_t>(axis) >= layout.shape_.size()) {
        throw std::invalid_argument("Invalid tile reduction axis or operation");
    }

    /*
     * Each output lane walks one strided line. Clamp idle lanes to a
     * valid line so every shared read stays inside the allocation.
     */
    const auto original = layout;
    const auto count    = layout.shape_[axis];
    const auto stride   = layout.strides_[axis];
    layout.shape_.erase(layout.shape_.begin() + axis);
    layout.strides_.erase(layout.strides_.begin() + axis);
    const auto lane = TileLane();
    const auto base = Address(layout, Select(lane < UInt(Size(layout.shape_)), lane, UInt(0)));
    const auto load = [&](Value address) {
        const auto word = recording.Append(Op::GROUP_LOAD, "u32", std::array{address}, 0);
        return layout.type_ == TileType::F16   ? AsFloat16(word)
               : layout.type_ == TileType::F32 ? AsFloat(word)
                                               : word;
    };
    const auto result = Local(load(base));
    if (count > 1) {
        ForRange(UInt(count - 1), [&](Value i) {
            const auto address = base + (i + UInt(1)) * UInt(static_cast<std::uint32_t>(stride));
            const auto next    = combine(result.Get(), load(address));
            if (Encoding(next) != layout.type_) {
                throw std::invalid_argument("TileReduce must preserve the element type");
            }
            result.Set(next);
        });
    }
    if (layout.shape_.empty()) {
        layout.shape_.push_back(1);
    }
    const auto reduced = result.Get();
    return TileFromLanes(layout.shape_, sum ? Snapshot(original, reduced, axis) : reduced);
}

}  // namespace

/**
 * @brief Reduce one dimension of a tile without including padding.
 * @param tile Shared or register tile.
 * @param axis Zero-based axis in logical order.
 * @param combine Pure associative expression preserving the element type.
 * @return A shared tile with the reduced axis removed, or a one-element vector for rank one.
 * @throws std::logic_error For invalid axis, function, result type or tile operands.
 */
Value TileReduce(Value tile, int axis, const std::function<Value(Value, Value)>& combine) {
    return ReduceAxis(tile, axis, combine, false);
}

/**
 * @brief Sum along an axis and propagate each output weight to its entire source line.
 * @param tile Shared or register tile.
 * @param axis Zero-based reduction dimension.
 * @return A shared tile with the axis removed.
 * @throws std::logic_error For an invalid axis, scope or storage type.
 */
Value TileSum(Value tile, int axis) {
    return ReduceAxis(tile, axis, [](Value a, Value b) { return a + b; }, true);
}

/**
 * @brief Gather an element, matrix row or component by multidimensional coordinates.
 * @param tile Shared tile with matching rank.
 * @param coordinates Unsigned tile coordinates followed by optional element indices.
 * @return Selected element or zero outside the tile.
 * @throws std::logic_error For invalid rank, index type or recording scope.
 */
Value TileExtract(Value tile, std::span<const Value> coordinates) {
    if (const auto planes = Detail::PlanesOf(tile)) {
        const auto rank = TileShapeOf(tile).size();
        if (coordinates.size() < rank || coordinates.size() > rank + (planes->columns_ ? 2 : 1) ||
            coordinates.size() > 6 || (coordinates.size() == 6 && rank != 4)) {
            throw std::invalid_argument("Invalid number of tile element indices");
        }

        /*
         * Keep the tile address separate from the component coordinates.
         * An overflowing row or column must never select a neighboring lane.
         */
        const auto index  = Detail::TileIndex(tile, coordinates.first(rank));
        auto       result = ReadPlanes(*planes, index);
        for (auto axis : coordinates.subspan(rank)) {
            result = Detail::LinearIndex(result, axis);
        }
        return result;
    }
    return TileExtract(tile, Detail::TileIndex(tile, coordinates));
}

namespace Detail {

/**
 * @brief Replace all elements of a shared view from a packed register snapshot.
 * @param tile Mutable shared destination.
 * @param value Matching scalar expression per lane.
 * @throws std::logic_error For an invalid handle, type or divergent call.
 */
void WriteTileLanes(Value tile, Value value) {
    auto& recording = Recording::Current();
    recording.RequireGroup();
    const auto dst = recording.Recall<Layout>(tile);
    if (Encoding(value) != dst.type_) {
        throw std::invalid_argument("Tile write requires matching element types");
    }
    recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
    Write(dst, value);
}

/**
 * @brief Gather directly from published shared storage without re-publishing a copy.
 * @param tile FP32 or U32 tile or alias.
 * @param index Packed logical coordinate within the view.
 * @return Selected value, or positive zero outside the logical extent.
 * @throws std::logic_error For invalid scope, index type or storage.
 */
Value ExtractView(Value tile, Value index) {
    auto& graph = Recording::Current();
    graph.RequireGroup();
    if (const auto planes = PlanesOf(tile)) {
        return ReadPlanes(*planes, index);
    }
    const auto source = graph.Recall<Layout>(tile);
    if (source.type_ == TileType::F16 || graph.Resolve(index).type_ != "u32") {
        throw std::invalid_argument("Expected a 32-bit tile and unsigned index");
    }
    /*
     * Select is eager. Clamp the address before reading, then send
     * inactive weights to the invalid lane during the reverse sweep.
     */
    const auto valid = index < UInt(Size(source.shape_));
    const auto safe  = Address(source, Select(valid, index, UInt(0)));
    const auto word  = graph.Append(Op::GROUP_LOAD, "u32", std::array{safe}, 0);
    if (source.type_ == TileType::U32) {
        return Select(valid, word, UInt(0));
    }
    const auto result = Select(valid, AsFloat(word), Constant(0));
    return Snapshot(source, result, -1, Select(valid, index, UInt(kGroupSize)));
}

/**
 * @brief Exchange the axes and strides without moving shared words.
 * @param tile Rank-two shared tile.
 * @return Mutable alias with both axes reversed in order.
 * @throws std::invalid_argument For a rank other than two.
 * @throws std::logic_error For invalid graph scope.
 */
Value TransposeView(Value tile) {
    if (const auto planes = Detail::PlanesOf(tile)) {
        return PlaneView(*planes, [&](Value plane) { return TransposeView(plane); });
    }
    auto source = Recording::Current().Recall<Layout>(tile);
    if (source.shape_.size() != 2) {
        throw std::invalid_argument("TileTranspose expects a matrix");
    }
    std::swap(source.shape_[0], source.shape_[1]);
    std::swap(source.strides_[0], source.strides_[1]);
    source.column_major_ = !source.column_major_;
    return Keep(source);
}

/**
 * @brief Recognize a shared tile without confusing it with a tagged scalar.
 * @param value Candidate graph operand.
 * @return True for a shared tile or alias.
 * @throws std::logic_error Outside a recording.
 */
bool IsTile(Value value) {
    const auto& graph = Recording::Current();
    return graph.Holds<Layout>(value) || graph.Holds<PlaneRef>(value);
}

/**
 * @brief Identify a tile with vector or matrix elements.
 * @param tile Candidate graph value.
 * @return Immutable recording metadata or null for scalar elements and other values.
 * @throws std::logic_error For inaccessible component handles.
 */
PlaneRef PlanesOf(Value tile) {
    auto& graph = Recording::Current();
    return graph.Holds<PlaneRef>(tile) ? graph.Recall<PlaneRef>(tile) : nullptr;
}

/**
 * @brief Convert checked axis coordinates to a row-major lane.
 * @param tile Source of the logical shape.
 * @param coordinates One unsigned expression per axis.
 * @return A lane in range or the group size for an invalid coordinate.
 * @throws std::logic_error For a rank or type mismatch.
 */
Value TileIndex(Value tile, std::span<const Value> coordinates) {
    const auto shape = TileShapeOf(tile);
    if (coordinates.empty() || coordinates.size() != shape.size()) {
        throw std::invalid_argument("Expected one coordinate per tile dimension");
    }
    /*
     * Track overflow separately so no invalid outer coordinate can wrap
     * back into the tile. Power-of-two extents pack adjacent bit fields.
     * A single final predicate guards the packed lane for every rank.
     */
    auto index   = UInt(0);
    auto invalid = UInt(0);
    for (std::size_t i = 0; i < shape.size(); ++i) {
        const auto width = static_cast<unsigned>(shape[i]);
        const auto coord = coordinates[i];
        if (std::has_single_bit(width)) {
            invalid = invalid | (coord & UInt(0u - width));
            index   = (index << UInt(std::countr_zero(width))) | coord;
        } else {
            invalid = Select(coord < UInt(width), invalid, UInt(1));
            index   = index * UInt(width) + coord;
        }
    }
    return Select(invalid < UInt(1), index, UInt(kGroupSize));
}

/**
 * @brief Lower supported tile operators to scalar maps preserving logical shape.
 * @param op Operator requested by the C++ expression.
 * @param args One or two operands in evaluation order.
 * @return Independent shared tile.
 * @throws std::logic_error For unsupported operations or mismatched shapes.
 */
Value TileOp(Op op, std::initializer_list<Value> args) {
    const auto* v = args.begin();
    if (args.size() == 1 && op == Op::NEG) {
        return TileMap(v[0], [](Value x) { return -x; });
    }
    if (args.size() != 2 || (op != Op::ADD && op != Op::SUB && op != Op::MUL && op != Op::DIV &&
                             op != Op::BIT_OR && op != Op::BIT_XOR && op != Op::BIT_AND)) {
        throw std::invalid_argument("Unsupported shared tile operation");
    }
    if (IsTile(v[0]) && IsTile(v[1])) {
        return TileMap(v[0], v[1], [op](Value a, Value b) { return Emit(op, {a, b}); });
    }
    if (op != Op::MUL && op != Op::DIV) {
        throw std::invalid_argument("Expected two shared tiles");
    }
    const bool left   = IsTile(v[0]);
    const auto scalar = v[left ? 1 : 0];
    return TileMap(v[left ? 0 : 1], [=](Value x) {
        return left ? Emit(op, {x, scalar}) : Emit(op, {scalar, x});
    });
}

}  // namespace Detail

/**
 * @brief Sample a uniform signed integer per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandI(const TileShape& shape, Value state) {
    return TileFromLanes(shape, TileRandI(state));
}

/**
 * @brief Sample a bounded signed integer per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandI(const TileShape& shape, Value state, Value low, Value high) {
    return TileFromLanes(shape, TileRandI(state, low, high));
}

/**
 * @brief Sample a uniform float per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandF(const TileShape& shape, Value state) {
    return TileFromLanes(shape, TileRandF(state));
}

/**
 * @brief Sample a bounded float per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandF(const TileShape& shape, Value state, Value low, Value high) {
    return TileFromLanes(shape, TileRandF(state, low, high));
}

}  // namespace XOS::Parallix
