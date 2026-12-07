/**
 * @file orm-tests.cc
 * @brief Exercises typed CRUD, filtered queries, and the database lifecycle.
 */

#include "../../../components/store/db/table.h"
#include "../../../common/functional/scope-exit.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <sqlite3.h>

namespace {

using namespace XOS::Db;

/**
 * @brief Record type used to exercise typed table operations.
 */
struct Task {
    /**
     * @brief Row ID, unique title, and optional completion label.
     */
    int                        id_ = 0;
    std::string                title_;
    std::optional<std::string> label_ = std::nullopt;
};

/**
 * @brief Text-keyed record whose foreign key points to a task.
 */
class Tag {
public:

    /**
     * @brief Construct a tag for SQLite to populate through its setters.
     */
    Tag() = default;

    /**
     * @brief Construct a named tag assigned to a task.
     * @param name Tag key.
     * @param taskId Parent task row ID.
     */
    Tag(std::string name, std::int64_t taskId) : name_(std::move(name)), task_id_(taskId) {
    }

    /**
     * @brief Retrieve the tag key.
     * @return Borrowed tag name.
     */
    [[nodiscard]] const std::string& Name() const noexcept {
        return name_;
    }

    /**
     * @brief Set the tag key during row mapping.
     * @param name Owned tag name.
     */
    void SetName(std::string name) {
        name_ = std::move(name);
    }

    /**
     * @brief Read the parent task row ID.
     * @return The task ID.
     */
    [[nodiscard]] std::int64_t TaskId() const noexcept {
        return task_id_;
    }

    /**
     * @brief Set the parent task ID during row mapping.
     * @param taskId The parent key.
     */
    void SetTaskId(std::int64_t taskId) noexcept {
        task_id_ = taskId;
    }

private:

    /**
     * @brief Encapsulated text key and parent task row ID.
     */
    std::string  name_;
    std::int64_t task_id_ = 0;
};

/**
 * @brief Check an ORM test condition in all build modes.
 * @param condition Result to check.
 * @param message Diagnostic reported on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check that an operation fails with a specific C++ exception.
 * @tparam Error Expected exception type.
 * @tparam Work Function to exercise.
 * @param work Operation that should throw.
 * @return Captured exception.
 */
template <class Error, class Work>
Error RequireThrows(Work&& work) {
    try {
        std::forward<Work>(work)();
    } catch (const Error& error) {
        return error;
    }
    throw std::runtime_error("Expected ORM operation to fail");
}

/**
 * @brief Verify typed CRUD, indexes, predicates, and atomic batch writes.
 */
void TestTable() {
    auto db    = Database::OpenMemory();
    auto tasks = MakeTable(
        db,
        "work \"items\"",
        Column("id", &Task::id_),
        Column("title", &Task::title_).Unique(),
        Column("label", &Task::label_));
    const auto tagName = Column("name", &Tag::Name, &Tag::SetName);
    const auto tagTask =
        Column("task_id", &Tag::TaskId, &Tag::SetTaskId).References("work \"items\"", "id");
    auto tags  = MakeTable(db, "tags", tagName, tagTask);
    auto other = Database::OpenMemory();
    RequireThrows<std::invalid_argument>([&] { other.InitializeTables(tasks); });
    db.InitializeTables(tasks, tags);
    tasks.CreateIndex("task_label_title", false, &Task::label_, &Task::title_);

    const auto id   = tasks.Insert(Task{.title_ = "add tests"});
    const auto keys = tasks.InsertMany(
        std::array{
            Task{  .title_ = "ship", .label_ = "done"},
            Task{.title_ = "review", .label_ = "next"},
            Task{.title_ = "deploy", .label_ = "next"},
    });
    Require(id == 1 && keys == std::vector<int>{2, 3, 4}, "Incorrect generated keys");
    Require(tasks.Find(id)->title_ == "add tests" && !tasks.Find(999), "Primary-key lookup failed");
    Require(
        tags.Insert(Tag{"tag", id}) == "tag" && tags.Find("tag")->TaskId() == id,
        "Text key or foreign-key read failed");
    Require(
        RequireThrows<SqlError>([&] {
            static_cast<void>(tags.Insert(Tag{"bad", 999}));
        }).ExtendedCode() == SQLITE_CONSTRAINT_FOREIGNKEY,
        "ORM did not enforce foreign keys");

    Require(
        tags.Exists(Equal(tagName, "tag")) &&
            tags.SelectOrdered(tagTask, {}).front().Name() == "tag",
        "Accessor mappings could not filter or order private properties");
    Require(
        tasks.Count(In(&Task::id_, keys)) == 3 && !tasks.Exists(In(&Task::id_, {})) &&
            tags.Count(In(tagName, {"tag", "other"})) == 1,
        "Membership predicates did not bind all values");

    const auto criteria = AnyOf(
        Equal(&Task::label_, std::nullopt),
        AllOf(Equal(&Task::label_, "next"), Match(&Task::title_, Comparison::LIKE, "r%")));
    const auto results = tasks.Select(criteria);
    Require(
        results.size() == 2 && results[0].id_ == id && results[1].id_ == keys[1],
        "Nested filters did not respect grouping or binding order");
    const auto page = tasks.SelectOrdered(
        &Task::title_, Selection{.limit_ = 1, .offset_ = 1, .descending_ = true});
    Require(page.size() == 1 && page[0].title_ == "review", "Ordering or pagination failed");
    Require(
        tasks.UpdateWhere(&Task::label_, "done", Equal(&Task::id_, id)) == 1 &&
            tasks.Count(Equal(&Task::label_, "done")) == 2,
        "Filtered updates were incorrect");
    Require(tasks.Update(Task{.id_ = keys[2], .title_ = "deploy now"}), "Update missed its row");
    tasks.Upsert(Task{.id_ = keys[2], .title_ = "deployed", .label_ = "done"});
    tasks.Upsert(Task{.id_ = 10, .title_ = "document"});
    Require(
        tasks.Exists(Equal(&Task::title_, "deployed")) && tasks.Find(10), "Upsert was incorrect");

    RequireThrows<SqlError>([&] {
        static_cast<void>(tasks.InsertMany(
            std::array{
                Task{.title_ = "temp"},
                Task{.title_ = "deployed"},
            }));
    });
    Require(!tasks.Exists(Equal(&Task::title_, "temp")), "Batch left a partial insert");

    Require(tags.Remove("tag") && tasks.Remove(id) && !tasks.Remove(id), "Delete by key failed");
    Require(
        tasks.RemoveWhere(Equal(&Task::label_, "done")) == 2 && tasks.Clear() == 2,
        "Bulk deletion did not report the affected rows");
    static_cast<void>(tasks.Insert(Task{.id_ = std::numeric_limits<int>::max(), .title_ = "last"}));
    RequireThrows<std::out_of_range>(
        [&] { static_cast<void>(tasks.Insert(Task{.title_ = "out of range"})); });
    Require(tasks.Count() == 1, "An out-of-range generated key left a partial insert");
}

/**
 * @brief Exercise reusable statements through nested reads, failures, schema changes, and close.
 */
void TestStatementReuse() {
    auto       db    = Database::OpenMemory();
    const auto table = db.MapTable(
        "tasks",
        Column("id", &Task::id_),
        Column("title", &Task::title_).Unique(),
        Column("label", &Task::label_));
    db.InitializeTables(table);
    const auto ids = table.InsertMany({Task{.title_ = "first"}, Task{.title_ = "second"}});
    Require(ids == std::vector<int>{1, 2}, "Inline batch generated unexpected keys");
    Require(
        table.First()->id_ == 1 && !table.First(Equal(&Task::title_, "missing")),
        "First did not honor primary-key order or a missing match");

    int visited = 0;
    table.ForEach([&](const Task& task) {
        ++visited;
        // A second execution of the same SQL needs a separate cursor while the outer row is live.
        Require(table.Select().size() == 2, "Nested scan interfered with an active cursor");
        return task.id_ != 1;
    });
    Require(visited == 1 && table.Select().size() == 2, "Early stop kept a cursor active");

    RequireThrows<std::runtime_error>(
        [&] { table.ForEach([](const Task&) { throw std::runtime_error("Stop visiting"); }); });
    RequireThrows<SqlError>([&] { static_cast<void>(table.Insert(Task{.title_ = "first"})); });
    const auto inserted = table.Insert(Task{.title_ = "third"});
    Require(table.Find(inserted)->title_ == "third", "Retry reused invalid statement state");
    Require(!table.Find(99) && table.Find(1)->title_ == "first", "Reused Find retained a binding");

    // Each membership arity produces different SQL and eventually exercises cache eviction.
    for (int size = 1; size <= 24; ++size) {
        const std::vector<int> keys(static_cast<std::size_t>(size), 1);
        Require(table.Count(In(&Task::id_, keys)) == 1, "Eviction changed a query result");
    }
    Require(table.Find(2)->title_ == "second", "Could not prepare a lookup after eviction");
    db.Execute("DROP TABLE tasks");
    table.Create();
    Require(!table.Find(2), "A cached lookup observed rows from a dropped table");
    Require(
        table.Insert(Task{.title_ = "recreated"}) == 1 && table.Find(1)->title_ == "recreated",
        "Cached SQL did not recompile after a schema change");
    db.Close();
    Require(!db.IsOpen(), "Idle cached statements prevented closing the connection");
}

/**
 * @brief Verify batched reads across statement boundaries and SQLite key collations.
 */
void TestBatchLookup() {
    auto       db    = Database::OpenMemory();
    const auto tasks = db.MapTable(
        "requested",
        Column("id", &Task::id_),
        Column("title", &Task::title_),
        Column("label", &Task::label_));
    tasks.Create();
    static_cast<void>(
        tasks.InsertMany({Task{.title_ = "one"}, Task{.title_ = "two"}, Task{.title_ = "three"}}));
    Require(tasks.FindMany({}).empty(), "Empty lookup produced result rows");
    const auto one = tasks.FindMany({2});
    Require(one.size() == 1 && one[0] && one[0]->title_ == "two", "Single-key lookup failed");

    std::vector<int> keys;
    for (int index = 0; index < 5001; ++index) {
        keys.push_back(index % 4 + 1);
    }
    const auto matches = tasks.FindMany(keys);
    Require(matches.size() == keys.size(), "Batched lookup changed the number of result slots");
    for (std::size_t index = 0; index < keys.size(); ++index) {
        if (keys[index] == 4) {
            Require(!matches[index], "Batched lookup filled a missing key");
        } else {
            Require(
                matches[index] && matches[index]->id_ == keys[index],
                "Batched lookup lost order or duplicate keys");
        }
    }

    db.Execute("CREATE TABLE tags_by_name(name TEXT COLLATE NOCASE PRIMARY KEY, task_id INTEGER)");
    const auto tags = db.MapTable(
        "tags_by_name",
        Column("name", &Tag::Name, &Tag::SetName),
        Column("task_id", &Tag::TaskId, &Tag::SetTaskId));
    static_cast<void>(tags.Insert(Tag("One", 7)));
    const std::array names{std::string("ONE"), std::string("one"), std::string("missing")};
    const auto       byName = tags.FindMany(names);
    Require(
        byName[0] && byName[0]->Name() == "One" && byName[1] && byName[1]->TaskId() == 7 &&
            !byName[2],
        "Batched lookup did not honor the mapped key's collation");

    db.Execute("CREATE TABLE bad_keys(id INTEGER, title TEXT, label TEXT)");
    db.Execute("INSERT INTO bad_keys VALUES (2, 'one', NULL), (2, 'two', NULL)");
    const auto malformed = db.MapTable(
        "bad_keys",
        Column("id", &Task::id_),
        Column("title", &Task::title_),
        Column("label", &Task::label_));
    const std::array mixed{1, 2};
    RequireThrows<std::logic_error>([&] { static_cast<void>(malformed.FindMany(mixed)); });
}

/**
 * @brief Verify file initialization, atomic migration failure, flushing, and safe removal.
 */
void TestLifecycle() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("nxr-sqlite-lifecycle-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root), "Could not reserve lifecycle test directory");
    const XOS::Common::ScopeExit cleanup([&root]() noexcept {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    });
    const auto                   file = root / "tasks.sqlite";

    Database db;
    Require(!db.IsOpen() && !Database::Destroy(file), "Unexpected initial database state");
    RequireThrows<std::logic_error>([&] { db.Flush(); });
    db.Open(file, OpenOptions{.busy_timeout_ = {}, .wal_ = true});
    Require(db.IsOpen(), "Database did not open");
    RequireThrows<std::logic_error>([&] { db.Open(file); });
    db.Initialize(1, [](Database& database, int) {
        database.Execute("CREATE TABLE config (value TEXT)");
        database.Execute("INSERT INTO config VALUES ('initialized')");
    });
    db.Initialize(1, [](Database&, int) {
        throw std::runtime_error("Already applied initialization ran again");
    });
    RequireThrows<std::runtime_error>([&] {
        db.Initialize(2, [](Database& database, int previous) {
            Require(previous == 1, "Migration did not receive the current version");
            database.Execute("ALTER TABLE config ADD COLUMN marker INTEGER");
            throw std::runtime_error("Interrupt migration");
        });
    });
    {
        auto cursor = db.Prepare("SELECT value FROM config");
        Require(cursor.Step(), "Migration rollback lost existing records");
        RequireThrows<std::logic_error>([&] { db.Close(); });
    }
    Require(
        RequireThrows<SqlError>([&] {
            static_cast<void>(db.Prepare("SELECT marker FROM config"));
        }).Code() == SQLITE_ERROR,
        "Migration left partially applied schema changes");

    db.Initialize(2, [](Database& database, int previous) {
        Require(previous == 1, "Failed migration changed schema version");
        database.Execute("ALTER TABLE config ADD COLUMN marker INTEGER");
    });
    RequireThrows<std::logic_error>([&] { db.Initialize(1, [](Database&, int) {}); });
    db.InTransaction([&](Database&) { RequireThrows<std::logic_error>([&] { db.Flush(); }); });
    {
        const Database reader(file);
        auto           cursor = reader.Prepare("SELECT value FROM config");
        Require(cursor.Step(), "Could not hold the old WAL read snapshot");
        db.Execute("INSERT INTO config VALUES ('after snapshot', 1)");
        Require(
            RequireThrows<SqlError>([&] { db.Flush(); }).Code() == SQLITE_BUSY,
            "WAL checkpoint hid a blocked reader");
    }
    db.Flush();
    Require(
        RequireThrows<SqlError>([&] { static_cast<void>(Database::Destroy(file)); }).Code() ==
            SQLITE_BUSY,
        "Destroy removed a file held open by this process");
    db.Close();
    db.Close();

    db.Open(file);
    const auto count = db.QueryOne(
        "SELECT count(*) FROM config", [](const Statement& row) { return row.Get<int>(0); });
    Require(count == 2, "Flushed SQLite rows were lost after reopening");
    db.Close();
    Require(
        Database::Destroy(file) && !Database::Destroy(file), "Destroy did not remove SQLite file");

    const auto other = root / "not-a-db.txt";
    std::ofstream(other) << "Keep this file";
    RequireThrows<SqlError>([&] { static_cast<void>(Database::Destroy(other)); });
    Require(std::filesystem::exists(other), "Destroy removed a non-database file");
}

}  // namespace

/**
 * @brief Run the ORM and lifecycle regression tests.
 */
void TestStoreOrm() {
    TestTable();
    TestStatementReuse();
    TestBatchLookup();
    TestLifecycle();
}
