/**
 * @file db-tests.cc
 * @brief Exercises SQLite typing, transaction recovery, and persistence.
 */

#include "../../../components/store/db/database.h"
#include "../../../common/functional/scope-exit.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <future>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

#include <sqlite3.h>

/**
 * @brief Exercise typed table operations and the public database lifecycle.
 */
void TestStoreOrm();

namespace {

using XOS::Db::Blob;
using XOS::Db::Database;
using XOS::Db::MapRow;
using XOS::Db::OpenMode;
using XOS::Db::OpenOptions;
using XOS::Db::SqlError;
using XOS::Db::Statement;

/**
 * @brief Sample result with nullable text and binary data.
 */
struct Item {
    /**
     * @brief Row ID selected by SQLite.
     */
    int id_;

    /**
     * @brief Optional item label.
     */
    std::optional<std::string> label_;

    /**
     * @brief Binary payload stored with the item.
     */
    Blob data_;
};

/**
 * @brief Check an invariant regardless of the build mode.
 * @param condition Whether the assertion holds.
 * @param message Diagnostic for a failed test.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Require a call to report a specific error type.
 * @tparam Error Expected C++ exception type.
 * @tparam Work Callable to run.
 * @param work Operation that should fail.
 * @return The exception captured by the assertion.
 */
template <class Error, class Work>
Error RequireThrows(Work&& work) {
    try {
        std::forward<Work>(work)();
    } catch (const Error& error) {
        return error;
    }
    throw std::runtime_error("Expected SQLite operation to fail");
}

/**
 * @brief Extract a scalar INTEGER result using the streaming statement interface.
 * @param row Current result row.
 * @return The first result column.
 */
std::int64_t Integer(const Statement& row) {
    return row.Get<std::int64_t>(0);
}

/**
 * @brief Exercise prepared statements and owning, typed result mapping.
 */
void TestBindingsAndQueries() {
    auto database = Database::OpenMemory();
    database.Execute("CREATE TABLE items(id INTEGER PRIMARY KEY, label TEXT, data BLOB NOT NULL)");
    const Blob        payload{std::byte{0}, std::byte{255}};
    const std::string text("a\0b", 3);
    database.Execute("INSERT INTO items(label, data) VALUES (?, ?)", text, payload);
    Require(
        database.LastInsertRowId() == 1 && database.Changes() == 1, "Incorrect insert metadata");

    auto insert = database.Prepare("INSERT INTO items(label, data) VALUES (:label, :data)");
    insert.Bind(":label", std::optional<std::string>{});
    insert.Bind(":data", Blob{});
    insert.Execute();
    Require(!insert.Step(), "A completed statement ran again");
    RequireThrows<std::logic_error>([&] { insert.Execute(); });
    insert.Reset();
    insert.BindAll(std::string_view{}, std::as_bytes(std::span(text)));
    insert.Execute();

    const auto map   = MapRow(&Item::id_, &Item::label_, &Item::data_);
    const auto items = database.Query("SELECT id, label, data FROM items ORDER BY id", map);
    Require(items.size() == 3, "Unexpected query row count");
    Require(items[0].label_ == text && items[0].data_ == payload, "Lost embedded NUL or BLOB data");
    Require(!items[1].label_ && items[1].data_.empty(), "NULL and empty BLOB lost their types");
    Require(items[2].label_ == "" && items[2].data_.size() == 3, "Empty TEXT became NULL");
    Require(
        !database.QueryOne("SELECT id, label, data FROM items WHERE id = ?", map, -1),
        "Missing row returned a value");
    RequireThrows<std::logic_error>(
        [&] { static_cast<void>(database.QueryOne("SELECT id FROM items", Integer)); });

    int count = 0;
    database.ForEach("SELECT label FROM items ORDER BY id", [&](const Statement& row) {
        Require(row.IsNull(0) == (count == 1), "Wrong NULL classification");
        ++count;
    });
    Require(count == 3, "Streaming query omitted rows");
    Require(
        database.QueryOne("SELECT ?; /* trailing comment */ -- end", Integer, true) == 1,
        "Boolean binding or trailing SQL comment failed");
    Require(
        database.QueryOne(
            "SELECT ?", [](const Statement& row) { return row.Get<double>(0); }, 3.5) == 3.5,
        "REAL value did not round-trip");

    const auto literal = std::string_view("x'); DROP TABLE items; --");
    database.Execute("UPDATE items SET label = ? WHERE id = ?", literal, 1);
    Require(
        database.QueryOne("SELECT id, label, data FROM items WHERE id = ?", map, 1)->label_ ==
            literal,
        "SQL-looking text was not stored literally");
}

/**
 * @brief Verify contract violations and database errors have distinct diagnostics.
 */
void TestErrors() {
    auto database = Database::OpenMemory();
    database.Execute("CREATE TABLE items(id INTEGER PRIMARY KEY, name TEXT UNIQUE)");
    RequireThrows<std::invalid_argument>([&] { database.Execute("-- empty"); });
    RequireThrows<std::invalid_argument>([&] { database.Execute("SELECT 1; DROP TABLE items"); });
    RequireThrows<std::invalid_argument>(
        [&] { database.Execute("INSERT INTO items VALUES (?, ?)"); });
    RequireThrows<std::logic_error>(
        [&] { database.Execute("INSERT INTO items VALUES (1, 'a') RETURNING id"); });
    Require(
        database.QueryOne("SELECT count(*) FROM items", Integer) == 0,
        "Invalid Execute applied a RETURNING write");

    auto insert = database.Prepare("INSERT INTO items VALUES (?, ?)");
    RequireThrows<std::invalid_argument>([&] { insert.Bind(":unknown", 1); });
    Require(
        RequireThrows<SqlError>([&] { insert.Bind(3, 1); }).Code() == SQLITE_RANGE,
        "Out of range binding lost the SQLite error code");
    insert.BindAll(1, "a");
    insert.Execute();
    insert.Reset();
    insert.BindAll(2, "a");
    const auto error = RequireThrows<SqlError>([&] { insert.Execute(); });
    Require(
        error.Code() == SQLITE_CONSTRAINT && error.ExtendedCode() == SQLITE_CONSTRAINT_UNIQUE &&
            error.Operation() == "Step SQL",
        "Constraint error lost its subtype or context");
    insert.Reset();
    RequireThrows<std::out_of_range>(
        [&] { insert.BindAll(2, std::numeric_limits<std::uint64_t>::max()); });
    RequireThrows<std::logic_error>([&] { insert.Execute(); });
    insert.Reset();
    insert.BindAll(2, "b");
    insert.Execute();

    auto query = database.Prepare("SELECT 1000, 'b', NULL");
    RequireThrows<std::logic_error>([&] { static_cast<void>(query.Get<int>(0)); });
    Require(query.Step(), "Expected a row");
    RequireThrows<std::out_of_range>([&] { static_cast<void>(query.Get<std::uint8_t>(0)); });
    RequireThrows<std::out_of_range>([&] { static_cast<void>(query.Get<int>(3)); });
    RequireThrows<std::domain_error>([&] { static_cast<void>(query.Get<int>(1)); });
    Require(!query.Get<std::optional<int>>(2), "NULL could not be read as optional");
    Require(!query.Step(), "Expected exactly one row");
    RequireThrows<std::logic_error>([&] { static_cast<void>(query.Get<int>(0)); });
}

/**
 * @brief Verify nested savepoints, deferred constraints, and implicit rollback recovery.
 */
void TestTransactions() {
    auto database = Database::OpenMemory();
    database.Execute("CREATE TABLE parents(id INTEGER PRIMARY KEY)");
    database.Execute(
        "CREATE TABLE children(id INTEGER REFERENCES parents DEFERRABLE INITIALLY DEFERRED)");

    database.InTransaction([](Database& outer) {
        outer.Execute("INSERT INTO parents VALUES (1)");
        const auto error = RequireThrows<SqlError>([&] {
            outer.InTransaction([](Database& inner) {
                inner.Execute("INSERT INTO parents VALUES (2)");
                inner.Execute("INSERT INTO parents VALUES (2)");
            });
        });
        Require(error.Code() == SQLITE_CONSTRAINT, "Nested callback error was lost");
        outer.Execute("INSERT INTO parents VALUES (3)");
    });
    Require(
        database.Query("SELECT id FROM parents ORDER BY id", Integer) ==
            std::vector<std::int64_t>{1, 3},
        "Nested rollback changed its parent savepoint");

    const auto error = RequireThrows<SqlError>([&] {
        database.InTransaction(
            [](Database& transaction) { transaction.Execute("INSERT INTO children VALUES (99)"); });
    });
    Require(
        error.ExtendedCode() == SQLITE_CONSTRAINT_FOREIGNKEY &&
            database.QueryOne("SELECT count(*) FROM children", Integer) == 0,
        "Failed commit kept the violating row");

    auto pending = database.Prepare("INSERT INTO parents VALUES (5)");
    RequireThrows<std::logic_error>([&] {
        database.InTransaction([&](Database& transaction) {
            transaction.Execute("INSERT INTO parents VALUES (4)");
            RequireThrows<SqlError>(
                [&] { transaction.Execute("INSERT OR ROLLBACK INTO parents VALUES (1)"); });
            RequireThrows<std::logic_error>([&] { pending.Execute(); });
        });
    });
    pending.Execute();
    Require(
        database.Query("SELECT id FROM parents ORDER BY id", Integer) ==
            std::vector<std::int64_t>{1, 3, 5},
        "Implicit rollback let writes escape");
}

/**
 * @brief Ensure manual transaction SQL cannot escape a managed rollback.
 */
void TestManagedTransactionControl() {
    auto database = Database::OpenMemory();
    database.Execute("CREATE TABLE ledger(id INTEGER PRIMARY KEY)");
    auto earlyCommit = database.Prepare("/* prepared before the scope */ END TRANSACTION");
    RequireThrows<std::logic_error>([&] {
        database.InTransaction([&](Database& transaction) {
            transaction.Execute("INSERT INTO ledger VALUES (1)");
            earlyCommit.Execute();
        });
    });
    Require(
        database.QueryOne("SELECT count(*) FROM ledger", Integer) == 0,
        "A precompiled COMMIT escaped the managed transaction");

    database.InTransaction([](Database& outer) {
        outer.Execute("INSERT INTO ledger VALUES (2)");
        RequireThrows<std::logic_error>([&] {
            outer.InTransaction([](Database& inner) {
                inner.Execute("INSERT INTO ledger VALUES (3)");
                inner.Execute("/* manual savepoint release */ release nxr_store_transaction");
            });
        });
        outer.Execute("INSERT INTO ledger VALUES (4)");
    });
    Require(
        database.Query("SELECT id FROM ledger ORDER BY id", Integer) ==
            std::vector<std::int64_t>{2, 4},
        "A raw savepoint command changed the parent transaction");

    // The same prepared SQL is still valid when the caller owns the whole transaction.
    database.Execute("BEGIN");
    database.Execute("INSERT INTO ledger VALUES (5)");
    earlyCommit.Execute();
    Require(
        database.QueryOne("SELECT count(*) FROM ledger", Integer) == 3,
        "Manual transaction control stopped working outside managed scopes");

    RequireThrows<std::logic_error>([&] {
        database.Initialize(1, [](Database& migration, int) {
            migration.Execute("CREATE TABLE cancelled(id INTEGER PRIMARY KEY)");
            migration.Execute("COMMIT");
        });
    });
    Require(
        database.QueryOne("PRAGMA user_version", Integer) == 0 &&
            database.QueryOne(
                "SELECT count(*) FROM sqlite_schema WHERE name = 'cancelled'", Integer) == 0,
        "An early migration commit left schema changes without a version");
}

/**
 * @brief Verify that a prepared statement can keep a connection alive.
 */
void TestLifetime() {
    auto statement = [] {
        auto database = Database::OpenMemory();
        return database.Prepare("SELECT 42");
    }();
    auto moved = std::move(statement);
    RequireThrows<std::logic_error>([&] { static_cast<void>(statement.Step()); });
    Require(moved.Step() && moved.Get<int>(0) == 42, "Moving a cursor lost the connection");
}

/**
 * @brief Verify read-then-write reservation, savepoints, and WAL read snapshots.
 * @param file Path to a new database under the current test directory.
 */
void TestWriteTransactions(const std::filesystem::path& file) {
    Database writer(file, OpenOptions{.wal_ = true});
    Database contender(file, OpenOptions{.busy_timeout_ = std::chrono::milliseconds(0)});
    writer.Execute("CREATE TABLE balances(id INTEGER PRIMARY KEY, label TEXT, data BLOB)");
    writer.Execute("INSERT INTO balances VALUES (1, 'original', X'01')");

    const auto oldSnapshot = RequireThrows<SqlError>([&] {
        writer.InTransaction([&](Database& transaction) {
            static_cast<void>(transaction.QueryOne("SELECT id FROM balances", Integer));
            contender.Execute("UPDATE balances SET label = 'other'");
            transaction.Execute("UPDATE balances SET label = 'stale'");
        });
    });
    Require(
        oldSnapshot.ExtendedCode() == SQLITE_BUSY_SNAPSHOT,
        "Deferred transaction did not expose the stale WAL snapshot");

    writer.InWriteTransaction([&](Database& transaction) {
        bool       entered = false;
        const auto busy    = RequireThrows<SqlError>(
            [&] { contender.InWriteTransaction([&](Database&) { entered = true; }); });
        Require(
            busy.Code() == SQLITE_BUSY && !entered,
            "Competing write callback ran before obtaining its writer reservation");
        RequireThrows<std::runtime_error>([&] {
            transaction.InWriteTransaction([](Database& nested) {
                nested.Execute("INSERT INTO balances VALUES (2, 'nested', X'02')");
                throw std::runtime_error("rollback nested write");
            });
        });
        Require(
            contender.QueryOne("SELECT count(*) FROM balances", Integer) == 1,
            "A WAL reader could not read committed data while a writer was reserved");
        transaction.Execute("UPDATE balances SET label = 'committed'");
    });
    Require(
        contender.QueryOne("SELECT count(*) FROM balances WHERE label = 'committed'", Integer) ==
                1 &&
            contender.QueryOne("SELECT count(*) FROM balances", Integer) == 1,
        "Immediate transaction lost its write or committed a nested failure");

    RequireThrows<std::runtime_error>([&] {
        writer.InWriteTransaction([](Database& transaction) {
            transaction.Execute("DELETE FROM balances");
            throw std::runtime_error("rollback immediate write");
        });
    });
    contender.InWriteTransaction([](Database& transaction) {
        Require(
            transaction.QueryOne("SELECT count(*) FROM balances", Integer) == 1,
            "Immediate rollback did not restore the deleted row");
    });

    Database   reader(file, OpenOptions{.mode_ = OpenMode::READ_ONLY});
    bool       entered  = false;
    const auto readOnly = RequireThrows<SqlError>(
        [&] { reader.InWriteTransaction([&](Database&) { entered = true; }); });
    Require(
        readOnly.Code() == SQLITE_READONLY && !entered,
        "A read-only connection entered a write transaction callback");
}

/**
 * @brief Verify on-disk persistence, lock errors, and read-only connections on a Unicode path.
 */
void TestFile() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("nxr-store-db-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root), "Could not reserve a temporary directory");
    const XOS::Common::ScopeExit cleanup([&root]() noexcept {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    });
    const auto file = root / std::filesystem::path(u8"\u5B58\u50A8-\U0001F4BE.sqlite");
    TestWriteTransactions(root / "write-scope.sqlite");

    OpenOptions options;
    options.mode_         = OpenMode::READ_WRITE;
    options.busy_timeout_ = std::chrono::milliseconds(0);
    Require(
        RequireThrows<SqlError>([&] { const Database missing(file, options); }).Code() ==
            SQLITE_CANTOPEN,
        "Opening a missing database unexpectedly created a file");
    {
        Database writer(file);
        Database contender(file, options);
        writer.Execute("CREATE TABLE values_to_keep(value INTEGER)");
        writer.InTransaction([&](Database& transaction) {
            transaction.Execute("INSERT INTO values_to_keep VALUES (7)");
            const auto busy = RequireThrows<SqlError>(
                [&] { contender.Execute("INSERT INTO values_to_keep VALUES (8)"); });
            Require(busy.Code() == SQLITE_BUSY, "Lock contention lost its retry category");
        });
        contender.Execute("INSERT INTO values_to_keep VALUES (8)");
    }

    options.mode_ = OpenMode::READ_ONLY;
    const Database reader(file, options);
    Require(
        reader.Query("SELECT value FROM values_to_keep ORDER BY value", Integer) ==
            std::vector<std::int64_t>{7, 8},
        "Persisted rows were lost after closing");
    Require(
        RequireThrows<SqlError>([&] { reader.Execute("DELETE FROM values_to_keep"); }).Code() ==
            SQLITE_READONLY,
        "Read-only mode allowed changes");
}

/**
 * @brief Ensure concurrent file connections apply each schema migration once.
 */
void TestConcurrentMigration() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("nxr-store-migration-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root), "Could not reserve migration test directory");
    const XOS::Common::ScopeExit cleanup([&root]() noexcept {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    });
    const auto                   file = root / "migration.sqlite";
    {
        const Database initialized(file);
    }

    std::atomic<int> executions = 0;
    const auto       upgrade    = [&] {
        Database connection(file);
        connection.Initialize(1, [&](Database& migration, int previous) {
            Require(previous == 0, "Migration received the wrong previous version");
            ++executions;
            migration.Execute("CREATE TABLE installed(id INTEGER PRIMARY KEY)");
            migration.Execute("INSERT INTO installed VALUES (1)");
        });
    };
    auto first  = std::async(std::launch::async, upgrade);
    auto second = std::async(std::launch::async, upgrade);
    first.get();
    second.get();

    const Database reader(file);
    Require(
        executions == 1 && reader.QueryOne("PRAGMA user_version", Integer) == 1 &&
            reader.QueryOne("SELECT count(*) FROM installed", Integer) == 1,
        "Concurrent connections repeated a migration or left a partial schema");
}

}  // namespace

/**
 * @brief Run the module's SQLite regression suite.
 * @return Zero when all tests pass or one on failure.
 */
int main() {
    try {
        Require(
            XOS::Db::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED,
            "Native SQLite capability missing");
        TestBindingsAndQueries();
        TestErrors();
        TestTransactions();
        TestManagedTransactionControl();
        TestLifetime();
        TestFile();
        TestConcurrentMigration();
        TestStoreOrm();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
