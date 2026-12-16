/**
 * @file lineage-graph.cc
 * @brief Compare the production merge base against full transitive closure on unordered DAGs.
 */

#include "backend.h"

#include <components/strata/fs/branches.h>
#include <components/strata/fs/container.h>

#include <array>
#include <bitset>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>

namespace {

using namespace XOS::Strata;
using namespace XOS::Strata::Detail;

/**
 * @brief Keep the complete reference closure in memory, independent of the production traversal.
 */
constexpr std::size_t kNodes = 96;
using Bits                   = std::bitset<kNodes>;

/**
 * @brief Stop before losing the test seed or the failing index.
 * @param valid Required property.
 * @param line Source location.
 */
void Require(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Lineage graph failure at line %d\n", line);
        std::abort();
    }
}

#define GRAPH_CHECK(condition) Require((condition), __LINE__)

/**
 * @brief Allocate sparse, monotonically increasing revision ids with gaps for file edits.
 * @param index Zero-based reference index.
 * @return Positive public version id.
 */
Number Version(std::size_t index) {
    return index == kNodes ? 0 : static_cast<Number>(index * 13 + 7);
}

/**
 * @brief Exhaustively check a seeded graph twice, with and without expired snapshot markers.
 * @param path Private workspace file.
 * @param seed Reproducible graph generator seed.
 * @param layers Add a chain of publications whose trees alias existing commits.
 */
void Exercise(const std::filesystem::path& path, unsigned seed, bool layers) {
    Engine     engine;
    auto&      db    = engine.db_;
    int        fresh = 0;
    const auto file  = path.u8string();
    GRAPH_CHECK(
        db.Open(
            reinterpret_cast<const char*>(file.c_str()),
            RegisterContainer(),
            TestOptions(),
            fresh) &&
        fresh);
    engine.branched_ = true;
    engine.layers_   = layers;
    std::array<std::size_t, kNodes> tree{}, layer{};
    std::size_t                     priorLayer = 0;
    std::mt19937                    random(seed);
    std::array<Bits, kNodes>        ancestors{};
    std::array<unsigned, kNodes>    depth{};
    for (std::size_t i = 0; i < kNodes; ++i) {
        /*
         * Two roots, equal-depth siblings and two opposing merges make the
         * disconnected and equal-rank cases deterministic for every seed.
         */
        std::size_t first = kNodes, second = kNodes;
        if (i == 2 || i == 3) {
            first = 0;
        } else if (i == 4 || i == 5) {
            first  = i - 2;
            second = 5 - first;
        } else if (i > 5) {
            first = random() % i;
            if (random() % 4) {
                second = (first + 1 + random() % (i - 1)) % i;
            }
        }
        const bool publish = layers && i % 11 == 7;
        if (publish) {
            first      = priorLayer;
            second     = i - 1;
            priorLayer = i;
        }
        tree[i]  = publish ? second : i;
        depth[i] = publish ? 0 : first == kNodes ? 1 : depth[first] + 1;
        ancestors[i].set(i);
        for (auto parent : {first, second}) {
            if (parent != kNodes) {
                ancestors[i] |= ancestors[parent];
            }
        }
        /*
         * Compute the newest layer by scanning the entire closure, without
         * using the production parent hints or the merge base comparator.
         */
        for (std::size_t j = 0; j <= i; ++j) {
            if (ancestors[i][j] && tree[j] != j) {
                layer[i] = j;
            }
        }
        const Data key(Table::PARENTS, Version(i));
        if (publish) {
            db.Put(key, Data(Version(first), Version(second), Version(i), Version(i)));
            db.Put(Data(Table::PUBLICATION, Version(i), Version(second)), Data(Version(i)));
        } else {
            if (layer[i]) {
                db.Put(key, Data(Version(first), Version(second), Version(layer[i])));
            } else {
                db.Put(key, Data(Version(first), Version(second)));
            }
            db.Put(Data(Table::SNAPSHOT, Version(i)), Data(1, "test", ""));
        }
        GRAPH_CHECK(!db.error_);
    }
    Bits visible;
    visible.set();
    for (unsigned expired = 0; expired <= 1; ++expired) {
        if (expired) {
            for (std::size_t i = 2; i < kNodes; i += 7) {
                if (tree[i] == i) {
                    db.Erase(Data(Table::SNAPSHOT, Version(i)));
                    visible.reset(i);
                }
            }
        }

        unsigned pairs = 0, disconnected = 0, competing = 0, hidden = 0, prioritized = 0;
        for (std::size_t left = 0; left < kNodes; ++left) {
            for (std::size_t right = 0; right < kNodes; ++right) {
                if (!visible[tree[left]] || !visible[tree[right]]) {
                    continue;
                }
                /*
                 * Remove the strict ancestors of all shared nodes in one
                 * set operation per candidate. Ties keep the smallest id.
                 */
                const auto common = ancestors[left] & ancestors[right];
                Bits       dominated;
                for (std::size_t i = 0; i < kNodes; ++i) {
                    if (common[i]) {
                        auto older = ancestors[i];
                        dominated |= older.reset(i);
                    }
                }
                const auto  maximal = common & ~dominated;
                std::size_t best    = kNodes;
                for (std::size_t i = 0; i < kNodes; ++i) {
                    if (maximal[i] && (best == kNodes || layer[i] > layer[best] ||
                                       (layer[i] == layer[best] && depth[i] > depth[best]))) {
                        best = i;
                    }
                }
                ++pairs;
                disconnected += common.none();
                competing += maximal.count() > 1;
                if (maximal.count() > 1) {
                    for (std::size_t i = 0; i < kNodes; ++i) {
                        if (maximal[i] && layer[i] < layer[best] &&
                            (depth[i] > depth[best] || (depth[i] == depth[best] && i < best))) {
                            ++prioritized;
                            break;
                        }
                    }
                }
                if (best != kNodes && !visible[tree[best]]) {
                    ++hidden;
                    best = kNodes;
                }
                Number     node     = 0;
                const auto expected = best == kNodes ? 0 : Version(tree[best]);
                const auto result   = MergeBase(engine, Version(left), Version(right), &node);
                if (db.error_ || result != expected || node != Version(best)) {
                    std::fprintf(
                        stderr,
                        "seed=%u expired=%u left=%zu right=%zu actual=%lld expected=%lld "
                        "error=%d\n",
                        seed,
                        expired,
                        left,
                        right,
                        static_cast<long long>(result),
                        static_cast<long long>(expected),
                        db.error_);
                    std::abort();
                }
            }
        }
        GRAPH_CHECK(competing && disconnected && (!expired || hidden));
        std::printf("%u,%u,%u,%u,%u,%u", seed, expired, pairs, disconnected, competing, hidden);
        if (layers) {
            std::printf(",%u", prioritized);
        }
        std::putchar('\n');
    }
    GRAPH_CHECK(db.End(false) == SQLITE_OK);
    db.Close();
}

}

/**
 * @brief Create independent metadata stores without touching the caller's workspaces.
 * @param argc Argument count.
 * @param argv Optional layers mode and number of independent graphs.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    const bool layers = argc == 3 && std::string_view(argv[1]) == "layers";
    const int  count  = argc > 1 ? std::atoi(argv[argc - 1]) : 3;
    GRAPH_CHECK((argc <= 2 || layers) && count >= 1 && count <= 4096);
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-graph-" + std::to_string(std::random_device{}()));
    GRAPH_CHECK(std::filesystem::create_directory(root));
    std::puts(
        layers ? "seed,pruned,pairs,disconnected,competing,unavailable,publication_priority"
               : "seed,pruned,pairs,disconnected,competing,unavailable");
    for (int i = 0; i < count; ++i) {
        Exercise(root / std::to_string(i), 80409 + i, layers);
    }
    GRAPH_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
