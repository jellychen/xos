/**
 * @file database.cc
 * @brief Differential checks for the embedded B-tree and the metadata log.
 */

#include "../../components/strata/fs/container.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <random>

using namespace XOS::Strata;
using namespace XOS::Strata::Detail;

namespace {

using Model = std::map<std::string, std::string, std::less<>>;

/**
 * @brief Terminate before persisting an unexpected test state.
 * @param condition Expected result.
 * @param line Assertion source line.
 */
void Verify(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "storage mismatch at %d\n", line);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Verify((expr), __LINE__)

/**
 * @brief Open the standalone pager without mounting a volume.
 * @param db Disconnected test database.
 * @param file Path to the private B-tree file.
 * @param expected Expected fresh state.
 * @param backend Explicit volume format.
 */
void Start(Database& db, const std::string& file, bool expected, MetadataBackend backend) {
    int     fresh = 0;
    Options options{.metadata_backend_ = backend, .log_wal_ = false};
    STRATA_CHECK(db.Open(file.c_str(), RegisterContainer(), options, fresh));
    STRATA_CHECK(static_cast<bool>(fresh) == expected);
}

/**
 * @brief Compare both inclusive and exclusive neighbors and exact matches.
 * @param db Current transaction.
 * @param model Ordered reference entries.
 * @param key Arbitrary binary probe.
 */
void CheckBounds(Database& db, const Model& model, View key) {
    for (int direction = -2; direction <= 2; ++direction) {
        auto expected = model.find(key);
        if (direction > 0) {
            expected = direction == 1 ? model.lower_bound(key) : model.upper_bound(key);
        }
        if (direction < 0) {
            auto after = direction == -1 ? model.upper_bound(key) : model.lower_bound(key);
            expected   = after == model.begin() ? model.end() : std::prev(after);
        }
        Row  row;
        bool found = db.Read(key, row, direction);
        STRATA_CHECK(!db.error_ && found == (expected != model.end()));
        if (found) {
            STRATA_CHECK(row.Key() == expected->first && row.Value() == expected->second);
        }
    }
}

/**
 * @brief Verify parent-page entries and overflow cells as well as leaves.
 * @param db Open writer or reader.
 * @param model Expected sorted key-value pairs.
 */
void Compare(Database& db, const Model& model) {
    auto next = model.begin();
    db.Scan(View("\x01", 1), [&](const Row& row) {
        STRATA_CHECK(
            next != model.end() && next->first == row.Key() && next->second == row.Value());
        ++next;
        return true;
    });
    STRATA_CHECK(!db.error_ && next == model.end());
}
}

/**
 * @brief Exercise varint boundaries, nested scans, page splits, rollback and vacuum.
 * @param backend Explicit storage backend tested against the same seed.
 */
void Exercise(MetadataBackend backend) {
    auto dir = std::filesystem::temp_directory_path() /
               ("strata-btree-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(dir));
    auto     file = (dir / "tree").string();
    Database db;
    Start(db, file, true, backend);
    std::mt19937 rng(57);
    Model        model;

    /*
     * Include empty BLOBs, one-byte and multi-byte serial types and multi-page cells.
     */
    constexpr std::size_t kLengths[] = {0, 1, 57, 58, 64, 128, 1024, 2048, 4096, 8200};
    for (unsigned i = 0; i < 12000; ++i) {
        auto id  = rng() % 2000;
        auto key = std::string(View(Data(Table::CONFIG, id)));
        if (id % 11 == 0) {
            key.append(61, '\0');
        }
        if (rng() % 5) {
            auto        size = kLengths[rng() % std::size(kLengths)];
            std::string value(size, static_cast<char>(rng()));
            db.Put(key, value);
            model[key] = std::move(value);
        } else {
            db.Erase(key);
            model.erase(key);
        }
        CheckBounds(db, model, key);
        if (i % 300 == 299) {
            /*
             * Repeated replacements and nested deletes must undo without
             * losing any mutations preceding the statement boundary.
             */
            STRATA_CHECK(db.Mark() == SQLITE_OK);
            db.Put(key, "temporary");
            db.Erase(key);
            db.Put(key, {});
            db.Put(Data(Table::CONFIG, 9090), "new");
            STRATA_CHECK(!db.error_ && db.Unmark(false) == SQLITE_OK);
            CheckBounds(db, model, key);
            CheckBounds(db, model, Data(Table::CONFIG, 9090));
        }
    }
    Compare(db, model);
    STRATA_CHECK(db.End(true) == SQLITE_OK);
    db.Close();
    Start(db, file, false, backend);
    Compare(db, model);

    /*
     * Erase through a nested visitor, then verify rollback restores every overflow page.
     */
    for (int pass = 0; pass < 2; ++pass) {
        db.Scan(Data(Table::CONFIG), [&](const Row& row) {
            db.Erase(row.Key());
            return true;
        });
        STRATA_CHECK(!db.error_ && (backend == MetadataBackend::LOG || db.FreePages() > 0));
        STRATA_CHECK(db.Vacuum(pass ? 0 : 12) == SQLITE_OK);
        STRATA_CHECK(db.End(pass != 0) == SQLITE_OK);
        db.Close();
        Start(db, file, false, backend);
        if (pass) {
            model.clear();
        }
        Compare(db, model);
    }
    db.Close();
    std::filesystem::remove_all(dir);
}

/**
 * @brief Test both independent implementations against identical ordered records.
 * @return Zero if all scans, neighbors, savepoints and reopen checks match.
 */
int main() {
#ifndef STRATA_NO_SQLITE
    Exercise(MetadataBackend::SQLITE);
#endif
#ifndef STRATA_NO_METADATA
    Exercise(MetadataBackend::LOG);
#endif
    return 0;
}
