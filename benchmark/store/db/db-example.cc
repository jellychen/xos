/**
 * @file db-example.cc
 * @brief Uses typed SQLite operations without handwritten SQL.
 */

#include <components/store/db/table.h>

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

/**
 * @brief Record stored by the notes table.
 */
struct Note {
    /**
     * @brief Generated row ID and the note's content.
     */
    std::int64_t id_ = 0;
    std::string  text_;
};

}  // namespace

/**
 * @brief Initialize a database, insert a note, and print the matching record.
 * @return Zero after reading the note, or one if SQLite reports an error.
 */
int main() {
    using namespace XOS::Db;
    try {
        auto       db = Database::OpenMemory();
        const auto notes =
            db.MapTable("notes", Column("id", &Note::id_), Column("text", &Note::text_).Unique());
        db.InitializeTables(notes);

        std::vector<std::int64_t> ids;
        db.InWriteTransaction([&](Database&) {
            ids = notes.InsertMany({Note{.text_ = "hello SQLite"}, Note{.text_ = "next"}});
        });
        const auto found = notes.FindMany(ids);
        if (const auto& note = found.front()) {
            std::cout << note->id_ << ' ' << note->text_ << '\n';
            return 0;
        }
        return 1;
    } catch (const SqlError& error) {
        std::cerr << error.what() << " (" << error.ExtendedCode() << ")\n";
        return 1;
    }
}
