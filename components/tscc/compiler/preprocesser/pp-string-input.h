/**
 * @file pp-string-input.h
 * @brief Scans source text while normalizing comments and permitted line continuations.
 */

#ifndef TSCC_PP_STRING_INPUT_H
#define TSCC_PP_STRING_INPUT_H

#include "pp-input.h"

namespace XOS::TSCC::PP {

/**
 * @brief Scans source text while normalizing comments and permitted line continuations.
 */
class TPPContext::TStringInput final : public TInput {
public:

    /**
     * @brief Binds character scanning to a borrowed source scanner.
     *
     * @param pp Non-null borrowed preprocessing context that owns the surrounding input stack.
     * @param i Borrowed source scanner; must outlive every input object referring to it.
     */
    TStringInput(TPPContext* pp, TInputScanner& i) : TInput(pp), input_(&i) {
    }

    /**
     * @brief Scans one source token, handling comments, literals and line continuations.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    virtual int Scan(TPpToken* ppToken) override;

    /**
     * @brief Checks whether this input reads directly from shader source text.
     *
     * @return True for an input that scans physical shader characters; false for token replay
     * inputs.
     */
    bool IsStringInput() override {
        return true;
    }

    /**
     * @brief Reads a source character through the active input implementation.
     *
     * @return Unsigned source character code, or EndOfInput when no character remains.
     */
    int Getch() override {
        const int ch = input_->Get();
        return ch == '\\' || ch == '\r' ? NormalizeSpecialCharacter(ch) : ch;
    }

    /**
     * @brief Pushes back one character through the active input implementation.
     */
    void Ungetch() override {
        input_->Unget();
        if (pp_->parse_context_.disable_line_continuations_) {
            return;
        }

        do {
            int ch = input_->Peek();
            if (ch == '\r' || ch == '\n') {
                if (ch == '\n') {
                    input_->Unget();
                    if (input_->Peek() != '\r') {
                        input_->Get();
                    }
                }

                input_->Unget();
                if (input_->Peek() == '\\') {
                    input_->Unget();
                } else {
                    input_->Get();
                    break;
                }
            } else {
                break;
            }
        } while (true);
    }

private:

    /**
     * @brief Handles the less common carriage return and continuation cases.
     * @param ch Carriage return or backslash already read by Getch.
     * @return Next normalized character, or EndOfInput when the source is exhausted.
     */
    int NormalizeSpecialCharacter(int ch);

    /**
     * @brief Validates and records a floating-point token's spelling.
     * @param len Number of bytes already written to the token.
     * @param ch First unrecorded character.
     * @param ppToken Token receiving the recorded spelling.
     * @return Floating-point token code selected by its suffix.
     */
    int ScanFloat(int len, int ch, TPpToken* ppToken);

    /**
     * @brief Borrowed physical source scanner. Must outlive this string input.
     */
    TInputScanner* input_;
};

}  // namespace XOS::TSCC::PP

#endif
