/**
 * @file pp-scan.h
 * @brief Reads borrowed shader source buffers while tracking logical line, column and filename
 * state.
 */

#ifndef TSCC_PP_SCAN_H
#define TSCC_PP_SCAN_H

#include "pp-source-location.h"
#include "pp-versions.h"

namespace XOS::TSCC::PP {

const int EndOfInput = -1;

/**
 * @brief Reads borrowed shader source buffers while tracking logical line, column and filename
 * state.
 */
class TInputScanner {
public:

    /**
     * @brief Borrows source arrays and creates per-source logical location records.
     *
     * Source-pointer and length arrays are borrowed for the entire scanner lifetime. Filename
     * strings are copied to the active pool. Per-source location records and copied names are owned
     * by the active pool scope.
     *
     * @param n Number of physical source strings; must be at least one.
     * @param s Borrowed array of n source pointers; each buffer must remain readable for its
     * corresponding length.
     * @param L Borrowed array of n byte lengths; must outlive this scanner.
     * @param names Optional array of n borrowed filenames; individual entries may be null.
     * @param b Bias subtracted from physical source indices, allowing built-in preamble strings to
     * have negative logical indices.
     * @param f Number of trailing wrapper strings excluded from the reported user source location;
     * must be less than n.
     * @param single Whether all physical strings share one logical source location.
     */
    TInputScanner(
        int                n,
        const char* const  s[],
        size_t             L[],
        const char* const* names  = nullptr,
        int                b      = 0,
        int                f      = 0,
        bool               single = false)
        : num_sources_(n),

          sources_(reinterpret_cast<const unsigned char* const*>(s)),
          lengths_(L),
          current_source_(0),
          current_char_(0),
          string_bias_(b),
          finale_(f),
          single_logical_(single),
          end_of_file_reached_(false) {
        void* locationMemory = GetThreadPoolAllocator().Allocate(sizeof(TSourceLoc) * num_sources_);
        loc_                 = new (locationMemory) TSourceLoc[num_sources_];
        for (int i = 0; i < num_sources_; ++i) {
            loc_[i].Init(i - string_bias_);
        }
        if (names != nullptr) {
            for (int i = 0; i < num_sources_; ++i) {
                loc_[i].name_ = names[i] != nullptr ? NewPoolTString(names[i]) : nullptr;
            }
        }
        loc_[current_source_].line_ = 1;
        logical_source_loc_.Init(1);
        logical_source_loc_.name_ = loc_[0].name_;
    }

    /**
     * @brief Ends the scanner lifetime; pooled locations and borrowed source arrays are not freed.
     */
    virtual ~TInputScanner() {
        /*
         * Location records and their names are reclaimed by the active pool scope.
         */
    }

    /**
     * @brief Consumes one physical byte and advances the scanner location.
     *
     * @return Unsigned source character code, or EndOfInput when no character remains.
     */
    int Get() {
        if (current_source_ < num_sources_ && lengths_[current_source_] == 0) {
            AdvanceSource();
        }
        if (current_source_ >= num_sources_) {
            end_of_file_reached_ = true;
            return EndOfInput;
        }

        const auto source = current_source_;
        auto&      loc    = loc_[source];
        const int  byte   = sources_[source][current_char_++];
        if (byte == '\n') {
            ++loc.line_;
            ++logical_source_loc_.line_;
            loc.column_                 = 0;
            logical_source_loc_.column_ = 0;
        } else {
            ++loc.column_;
            ++logical_source_loc_.column_;
        }
        if (current_char_ == lengths_[source]) {
            AdvanceSource();
        }

        return byte;
    }

    /**
     * @brief Skips ordinary comment bytes in contiguous blocks and updates columns once.
     *
     * The next character is left to Get so newline normalization, continuation handling and
     * advancement to the next physical string still use the normal scanner path.
     * @param checkContinuation Whether backslashes can start a line continuation.
     */
    void SkipLineCommentBytes(bool checkContinuation) noexcept;

    /**
     * @brief Returns the next source character without advancing the scanner.
     *
     * @return Unsigned source character code, or EndOfInput when no character remains.
     */
    int Peek() {
        if (current_source_ >= num_sources_) {
            end_of_file_reached_ = true;
            return EndOfInput;
        }

        int    sourceToRead = current_source_;
        size_t charToRead   = current_char_;
        while (charToRead >= lengths_[sourceToRead]) {
            charToRead = 0;
            sourceToRead += 1;
            if (sourceToRead >= num_sources_) {
                return EndOfInput;
            }
        }

        return sources_[sourceToRead][charToRead];
    }

    /**
     * @brief Moves back one source character unless end-of-input has already been committed.
     */
    void Unget() {
        if (end_of_file_reached_) {
            return;
        }

        if (current_char_ > 0) {
            --current_char_;
            --loc_[current_source_].column_;
            --logical_source_loc_.column_;
            if (loc_[current_source_].column_ < 0) {
                size_t chIndex = current_char_;
                while (chIndex > 0) {
                    if (sources_[current_source_][chIndex] == '\n') {
                        break;
                    }
                    --chIndex;
                }
                logical_source_loc_.column_   = (int)(current_char_ - chIndex);
                loc_[current_source_].column_ = (int)(current_char_ - chIndex);
            }
        } else {
            do {
                --current_source_;
            } while (current_source_ > 0 && lengths_[current_source_] == 0);
            if (lengths_[current_source_] == 0) {
                current_char_ = 0;
            } else {
                current_char_ = lengths_[current_source_] - 1;
            }
        }
        if (Peek() == '\n') {
            --loc_[current_source_].line_;
            --logical_source_loc_.line_;
        }
    }

    /**
     * @brief Overrides the logical line number used for subsequent source locations.
     *
     * @param newLine Logical line number to assign to subsequent scanner locations.
     * @param sourceIndex Physical source index to update; negative selects the current source.
     */
    void SetLine(int newLine, int sourceIndex = -1) {
        const int index = sourceIndex < 0 ? GetLastValidSourceIndex() : sourceIndex;
        if (single_logical_ || index == GetLastValidSourceIndex()) {
            logical_source_loc_.line_ = newLine;
        }
        loc_[index].line_ = newLine;
    }

    /**
     * @brief Assigns a pooled filename to a logical source location.
     *
     * @param filename Non-null NUL-terminated filename copied into pool storage.
     */
    void SetFile(const char* filename) {
        TString* fn_tstr                      = NewPoolTString(filename);
        logical_source_loc_.name_             = fn_tstr;
        loc_[GetLastValidSourceIndex()].name_ = fn_tstr;
    }

    /**
     * @brief Assigns a pooled filename to a logical source location.
     *
     * @param filename Non-null NUL-terminated filename copied into pool storage.
     * @param i Physical source index in [0, num_sources_); the corresponding location is updated.
     */
    void SetFile(const char* filename, int i) {
        TString* fn_tstr = NewPoolTString(filename);
        if (i == GetLastValidSourceIndex()) {
            logical_source_loc_.name_ = fn_tstr;
        }
        loc_[i].name_ = fn_tstr;
    }

    /**
     * @brief Overrides the logical source-string number and clears its descriptive filename.
     *
     * @param newString Logical source-string number; assigning it clears the current filename.
     * @param sourceIndex Physical source index receiving the new number; negative selects the
     * current source.
     */
    void SetString(int newString, int sourceIndex = -1) {
        const int index = sourceIndex < 0 ? GetLastValidSourceIndex() : sourceIndex;
        for (int i = index; i <= GetLastValidSourceIndex(); ++i) {
            loc_[i].string_ = newString + (i - index);
            loc_[i].name_   = nullptr;
        }
        logical_source_loc_.string_ = newString;
        logical_source_loc_.name_   = nullptr;
    }

    /**
     * @brief Overrides the logical column used for the current source.
     *
     * @param col Logical column number to assign to the current source position.
     */
    void SetColumn(int col) {
        logical_source_loc_.column_             = col;
        loc_[GetLastValidSourceIndex()].column_ = col;
    }

    /**
     * @brief Marks the source scanner exhausted and prevents further character reads.
     */
    void SetEndOfInput() {
        end_of_file_reached_ = true;
        current_source_      = num_sources_;
    }

    /**
     * @brief Checks whether an end-of-input read has exhausted the scanner.
     *
     * @return True after the scanner commits end-of-input or setEndOfInput is called.
     */
    bool AtEndOfInput() const {
        return end_of_file_reached_;
    }

    /**
     * @brief Returns the current physical or unified logical source location.
     *
     * @return Borrowed location reference valid while the scanner remains alive.
     */
    const TSourceLoc& GetSourceLoc() const {
        if (single_logical_) {
            return logical_source_loc_;
        } else {
            return loc_[std::max(0, std::min(current_source_, num_sources_ - finale_ - 1))];
        }
    }

    /**
     * @brief Reports the physical source count, including any internal preamble.
     * @return Number of entries in the borrowed source arrays.
     */
    int GetSourceCount() const {
        return num_sources_;
    }

    /**
     * @brief Returns the last usable physical source-string index.
     *
     * @return Last physical source index, clamped to num_sources_ - 1.
     */
    int GetLastValidSourceIndex() const {
        return std::min(current_source_, num_sources_ - 1);
    }

    /**
     * @brief Skips source whitespace and records whitespace other than spaces or tabs.
     *
     * @param foundNonSpaceTab Flag set when skipped whitespace contains a character other than
     * space or tab.
     */
    void ConsumeWhiteSpace(bool& foundNonSpaceTab);

    /**
     * @brief Consumes one line or block comment when a comment starts at the current position.
     *
     * @return True if a line or block comment was consumed; false if the cursor did not start a
     * comment.
     */
    bool ConsumeComment();

    /**
     * @brief Skips alternating whitespace and comments before a version probe.
     *
     * @param foundNonSpaceTab Flag set when skipped whitespace contains a character other than
     * space or tab.
     */
    void ConsumeWhitespaceComment(bool& foundNonSpaceTab);

    /**
     * @brief Probes source text for a version directive without expanding macros.
     *
     * @param version Output numeric language version parsed from source.
     * @param profile Output language profile parsed from the version directive.
     * @param notFirstToken Output flag set when significant source precedes the version directive.
     * @return True if the version directive is not at the initial permitted position; version is
     * zero when no directive is found.
     */
    bool ScanVersion(int& version, EProfile& profile, bool& notFirstToken);

protected:

    /**
     * @brief Moves to the next nonempty physical string and initializes crossed locations.
     */
    void AdvanceSource() noexcept;

    /**
     * @brief Number of physical source strings. Recommended range: positive.
     */
    int num_sources_;

    /**
     * @brief Borrowed source-byte pointer array; entries and array must outlive the scanner.
     */
    const unsigned char* const* sources_;

    /**
     * @brief Byte lengths corresponding to the source-string pointers.
     */
    const size_t* lengths_;

    /**
     * @brief Index of the physical source string currently being scanned.
     */
    int current_source_;

    /**
     * @brief Byte offset within the current physical source string.
     */
    size_t current_char_;

    /**
     * @brief Pool-owned array of num_sources_ physical source locations, valid for this request.
     */
    TSourceLoc* loc_;

    /**
     * @brief Offset used to map internal source strings to user-visible source numbers.
     */
    int string_bias_;

    /**
     * @brief Number of trailing internal source strings excluded from user source locations.
     */
    int finale_;

    /**
     * @brief Location used when all physical strings are treated as one logical source.
     */
    TSourceLoc logical_source_loc_;

    /**
     * @brief Whether physical source strings share a single logical source location.
     */
    bool single_logical_;

    /**
     * @brief Physical source last checked for carriage returns and continuation characters.
     */
    int comment_source_ = -1;

    /**
     * @brief Whether the checked source permits scanning comment text for linefeed alone.
     */
    bool comments_lf_only_ = false;

    /**
     * @brief Whether end of input has been observed and unget must no longer rewind.
     */
    bool end_of_file_reached_;
};

}  // namespace XOS::TSCC::PP

#endif
