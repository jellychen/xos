/**
 * @file pp-strings.h
 * @brief Preprocessor spellings, formats and diagnostics.
 */

#ifndef TSCC_PP_STRINGS_H
#define TSCC_PP_STRINGS_H

namespace XOS::TSCC::PP::Text {

/**
 * @brief Null-terminated constants shared by the scanner and directive handlers.
 */
inline constexpr char k16BitBinaryLiteral[]           = "16-bit binary literal";
inline constexpr char k16BitHexadecimalLiteral[]      = "16-bit hexadecimal literal";
inline constexpr char k16BitLiteral[]                 = "16-bit literal";
inline constexpr char k16BitOctalLiteral[]            = "16-bit octal literal";
inline constexpr char k64BitBinaryLiteral[]           = "64-bit binary literal";
inline constexpr char k64BitHexadecimalLiteral[]      = "64-bit hexadecimal literal";
inline constexpr char k64BitLiteral[]                 = "64-bit literal";
inline constexpr char k64BitOctalLiteral[]            = "64-bit octal literal";
inline constexpr char kAfter[]                        = "after";
inline constexpr char kAll[]                          = "all";
inline constexpr char kAllOnlyAllowsWarnOrDisable[]   = "all only allows warn or disable";
inline constexpr char kAllowedPunctuation[]           = ". +-/\n*%<>[](){}^|&~=!:;,?";
inline constexpr char kApostrophe[]                   = "\'";
inline constexpr char kBackslash[]                    = "\\";
inline constexpr char kBadArgument[]                  = "bad argument";
inline constexpr char kBadCharacterInFloatExponent[]  = "bad character in float exponent";
inline constexpr char kBadDigitInBinaryLiteral[]      = "bad digit in binary literal";
inline constexpr char kBadDigitInHexadecimalLiteral[] = "bad digit in hexadecimal literal";
inline constexpr char kBadExpression[]                = "bad expression";
inline constexpr char kBadProfileNameUseEsCoreOrCompatibility[] =
    "bad profile name; use es, core, or compatibility";
inline constexpr char kBadTokensFollowingProfileExpectedNewline[] =
    "bad tokens following profile -- expected newline";
inline constexpr char kBefore[]                           = "before";
inline constexpr char kBehaviorForExtensionNotSpecified[] = "behavior for extension not specified";
inline constexpr char kBinaryLiteralTooBig[]              = "binary literal too big";
inline constexpr char kBinaryLiteralTooLong[]             = "binary literal too long";
inline constexpr char kBooleanLiteralsAreNotPermittedInIntegerExpressions[] =
    "boolean literals are not permitted in integer expressions";
inline constexpr char kBuiltinFile[]    = "__FILE__";
inline constexpr char kBuiltinLine[]    = "__LINE__";
inline constexpr char kBuiltinVersion[] = "__VERSION__";
inline constexpr char kCanBePrecededInItsLineOnlyBy[] =
    "(#) can be preceded in its line only by spaces or horizontal tabs";
inline constexpr char kCanOnlyBeFollowedByASingleMacro[] =
    "can only be followed by a single macro name";
inline constexpr char kCanTEvaluateExpression[] = "can't evaluate expression";
inline constexpr char kCannotUseInPreprocessorExpressionWhenExpandedFrom[] =
    "cannot use in preprocessor expression when expanded from macros";
inline constexpr char kCharacterFormat[]                 = "%c";
inline constexpr char kCharacterLiteralsNotSupported[]   = "character literals not supported";
inline constexpr char kColon[]                           = ":";
inline constexpr char kCombinedTokenIsInvalid[]          = "combined token is invalid";
inline constexpr char kCombinedTokensAreTooLong[]        = "combined tokens are too long";
inline constexpr char kComment[]                         = "comment";
inline constexpr char kCompatibility[]                   = "compatibility";
inline constexpr char kConflictingMeshShaderExtensions[] = "conflicting mesh shader extensions";
inline constexpr char kCore[]                            = "core";
inline constexpr char kCouldNotProcessIncludeDirective[] = "Could not process include directive";
inline constexpr char kCouldNotReadIncludeFile[]         = "Could not read include file: ";
inline constexpr char kDecimalFormat[]                   = "%d";
inline constexpr char kDefineGlCompatibilityProfile[]    = "#define GL_compatibility_profile 1\n";
inline constexpr char kDefineGlCoreProfile[]             = "#define GL_core_profile 1\n";
inline constexpr char kDefineGlEs[]                      = "#define GL_ES 1\n";
inline constexpr char kDefineGlFragmentPrecisionHigh[]   = "#define GL_FRAGMENT_PRECISION_HIGH 1\n";
inline constexpr char kDefineGlGoogleCppStyleLineDirective[] =
    "#define GL_GOOGLE_cpp_style_line_directive 1\n";
inline constexpr char kDefineGlGoogleIncludeDirective[] = "#define GL_GOOGLE_include_directive 1\n";
inline constexpr char kDefineGlSpirv[]                  = "#define GL_SPIRV 100\n";
inline constexpr char kDefinePrefix[]                   = "#define ";
inline constexpr char kDefineVulkan[]                   = "#define VULKAN 100\n";
inline constexpr char kDefined[]                        = "defined";
inline constexpr char kDefinedCanTBeUnDefined[]         = "\"defined\" can't be (un)defined:";
inline constexpr char kDefinedIsUnDefined[]             = "\"defined\" is (un)defined:";
inline constexpr char kDirectiveDefine[]                = "#define";
inline constexpr char kDirectiveElif[]                  = "#elif";
inline constexpr char kDirectiveElifAfterElse[]         = "#elif after #else";
inline constexpr char kDirectiveElse[]                  = "#else";
inline constexpr char kDirectiveElseAfterElse[]         = "#else after #else";
inline constexpr char kDirectiveEndif[]                 = "#endif";
inline constexpr char kDirectiveError[]                 = "#error";
inline constexpr char kDirectiveExtension[]             = "#extension";
inline constexpr char kDirectiveExtensionMeshShader[]   = "#extension mesh shader";
inline constexpr char kDirectiveIf[]                    = "#if";
inline constexpr char kDirectiveIfIfdefIfndef[]         = "#if/#ifdef/#ifndef";
inline constexpr char kDirectiveIfdef[]                 = "#ifdef";
inline constexpr char kDirectiveIfndef[]                = "#ifndef";
inline constexpr char kDirectiveInclude[]               = "#include";
inline constexpr char kDirectiveLine[]                  = "#line";
inline constexpr char kDirectiveMustEndWithANewline[]   = "directive must end with a newline";
inline constexpr char kDirectivePermitsOnlySpacesOrHorizontalTabs[] =
    "directive permits only spaces or horizontal tabs";
inline constexpr char kDirectivePragma[]              = "#pragma";
inline constexpr char kDirectiveUndef[]               = "#undef";
inline constexpr char kDirectiveVersion[]             = "#version";
inline constexpr char kDisable[]                      = "disable";
inline constexpr char kDivisionBy0[]                  = "division by 0";
inline constexpr char kDoubleFloatingPointSuffix[]    = "double floating-point suffix";
inline constexpr char kDoubleUnderscore[]             = "__";
inline constexpr char kDuplicateMacroParameter[]      = "duplicate macro parameter";
inline constexpr char kEmpty[]                        = "";
inline constexpr char kEnable[]                       = "enable";
inline constexpr char kEnabledSuffix[]                = " 1\n";
inline constexpr char kEndOfInputInComment[]          = "End of input in comment";
inline constexpr char kEndOfInputInMacro[]            = "End of input in macro";
inline constexpr char kEndOfLineInMacroSubstitution[] = "End of line in macro substitution:";
inline constexpr char kEndOfLineInString[]            = "End of line in string";
inline constexpr char kErrorLabel[]                   = "ERROR: ";
inline constexpr char kErrorPrefix[]                  = "#error ";
inline constexpr char kEs[]                           = "es";
inline constexpr char kEsVersionDeclarationRequiresAPhysicalNewline[] =
    "ES version declaration requires a physical newline";
inline constexpr char kEsVersionMustBeDeclaredOnTheFirst[] =
    "ES version must be declared on the first physical line without comments";
inline constexpr char kExpected[]                         = "expected";
inline constexpr char kExpectedHexValueInEscapeSequence[] = "Expected hex value in escape sequence";
inline constexpr char kExpectedCloseParen[]               = "expected ')'";
inline constexpr char kExpectedIdentifier[]               = "expected identifier";
inline constexpr char kExpectedInf[]                      = "expected 'INF'";
inline constexpr char kExpectedNewlineAfterHeaderName[]   = "expected newline after header name:";
inline constexpr char kExpressionNestingLimitExceeded[]   = "expression nesting limit exceeded";
inline constexpr char kExtensionDirectiveMustOccurBeforeNonPreprocessorTokens[] =
    "extension directive must occur before non-preprocessor tokens";
inline constexpr char kExtensionIsNotSupported[] = "extension is not supported";
inline constexpr char kExtensionIsUnavailableForSpirVTargets[] =
    "extension is unavailable for SPIR-V targets";
inline constexpr char kExtensionNameExpected[]     = "extension name expected";
inline constexpr char kExtensionNameNotSpecified[] = "extension name not specified";
inline constexpr char kExtensionPrefix[]           = "#extension ";
inline constexpr char kExtensionRequiresANewerSpirVTarget[] =
    "extension requires a newer SPIR-V target";
inline constexpr char kExtensionRequiresASpirVTarget[] = "extension requires a SPIR-V target";
inline constexpr char kExtensionSeparator[]            = " : ";
inline constexpr char kExtensionUsed[]                 = "extension used";
inline constexpr char kExternalMacroIsProtectedFromRedefinition[] =
    "external macro is protected from redefinition";
inline constexpr char kExternalMacroIsProtectedFromUndefinition[] =
    "external macro is protected from undefinition";
inline constexpr char kExtraContentAfterHeaderName[] = "extra content after header name:";
inline constexpr char kExtraTokensExpectedNewline[]  = "extra tokens -- expected newline";
inline constexpr char kFalse[]                       = "false";
inline constexpr char kFilenameBasedFile[]           = "filename-based __FILE__";
inline constexpr char kFilenameBasedLine[]           = "filename-based #line";
inline constexpr char kFloatLiteralNeedsADecimalPointOrExponent[] =
    "float literal needs a decimal point or exponent";
inline constexpr char kFloatLiteralTooLong[]       = "float literal too long";
inline constexpr char kFloatingPointSuffix[]       = "floating-point suffix";
inline constexpr char kFor[]                       = "for";
inline constexpr char kForHeaderNameS[]            = "for header name: %s";
inline constexpr char kHalfFloatingPointSuffix[]   = "half floating-point suffix";
inline constexpr char kHash[]                      = "#";
inline constexpr char kHeaderNameTooLong[]         = "header name too long";
inline constexpr char kHexadecimalLiteralTooBig[]  = "hexadecimal literal too big";
inline constexpr char kHexadecimalLiteralTooLong[] = "hexadecimal literal too long";
inline constexpr char kIf[]                        = "if";
inline constexpr char kIncludeDirectivesAreDisabledByConfiguration[] =
    "include directives are disabled by configuration";
inline constexpr char kIncludeFileContainsNulBytes[] = "Include file contains NUL bytes: ";
inline constexpr char kIncorrectDirectiveExpectedIdentifier[] =
    "incorrect directive, expected identifier";
inline constexpr char kInvalidCharacterInOutputToken[] = "invalid character in output token";
inline constexpr char kInvalidDirective[]              = "invalid directive";
inline constexpr char kInvalidDirectiveLabel[]         = "invalid directive:";
inline constexpr char kInvalidEscapeSequence[]         = "Invalid escape sequence";
inline constexpr char kInvalidExtensionBehavior[]      = "invalid extension behavior";
inline constexpr char kInvalidIntegerConstantInExpression[] =
    "invalid integer constant in expression";
inline constexpr char kInvalidPreprocessorCommand[] = "invalid preprocessor command";
inline constexpr char kL[]                          = "l";
inline constexpr char kLabelSeparator[]             = ": ";
inline constexpr char kLanguageVersionDoesNotSupportThisShaderStage[] =
    "language version does not support this shader stage";
inline constexpr char kLanguageVersionOrProfileDoesNotSupportThis[] =
    "language version or profile does not support this SPIR-V target";
inline constexpr char kLineBreaks[]           = "\r\n";
inline constexpr char kLineContinuation[]     = "line continuation";
inline constexpr char kLineNumberOutOfRange[] = "line number out of range";
inline constexpr char kLinePrefix[]           = "#line ";
inline constexpr char kLl[]                   = "ll";
inline constexpr char kLlu[]                  = "llu";
inline constexpr char kLogicalSourceLineExceedsImplementationRange[] =
    "logical source line exceeds implementation range";
inline constexpr char kLu[]                               = "lu";
inline constexpr char kMacroExpansion[]                   = "macro expansion";
inline constexpr char kMacroExpansionDepthLimitExceeded[] = "macro expansion depth limit exceeded";
inline constexpr char kMacroRedefinedDifferentArgumentNames[] =
    "Macro redefined; different argument names:";
inline constexpr char kMacroRedefinedDifferentNumberOfArguments[] =
    "Macro redefined; different number of arguments:";
inline constexpr char kMacroRedefinedDifferentSubstitutions[] =
    "Macro redefined; different substitutions:";
inline constexpr char kMacroRedefinedFunctionLikeVersusObjectLike[] =
    "Macro redefined; function-like versus object-like:";
inline constexpr char kMaximumIncludeDepthExceededPossibleIncludeCycle[] =
    "Maximum include depth exceeded (possible include cycle)";
inline constexpr char kMaximumNestingDepthExceeded[] = "maximum nesting depth exceeded";
inline constexpr char kMeshExtensionIsUnavailableInThisShaderStage[] =
    "mesh extension is unavailable in this shader stage";
inline constexpr char kMismatchedStatements[]          = "mismatched statements";
inline constexpr char kMissingAfterExtensionName[]     = "':' missing after extension name";
inline constexpr char kMissingEndif[]                  = "missing #endif";
inline constexpr char kMissingParenthesis[]            = "missing parenthesis";
inline constexpr char kMissingRightOperand[]           = "missing right operand";
inline constexpr char kMissingSpaceAfterMacroName[]    = "missing space after macro name";
inline constexpr char kMustBeFollowedByAHeaderName[]   = "must be followed by a header name";
inline constexpr char kMustBeFollowedByMacroName[]     = "must be followed by macro name";
inline constexpr char kMustBeFollowedByVersionNumber[] = "must be followed by version number";
inline constexpr char kMustByFollowedByAnIntegralLiteral[] =
    "must by followed by an integral literal";
inline constexpr char kMustOccurFirstInShader[] = "must occur first in shader";
inline constexpr char kNameTooLong[]            = "name too long";
inline constexpr char kNamesBeginningWithGlCanTBeUn[] =
    "names beginning with \"GL_\" can't be (un)defined:";
inline constexpr char kNamesContainingConsecutiveUnderscoresAreReserved[] =
    "names containing consecutive underscores are reserved:";
inline constexpr char kNamesContainingConsecutiveUnderscoresAreReservedAndAn[] =
    "names containing consecutive underscores are reserved, and an error if version < 300:";
inline constexpr char kNewline[]       = "\n";
inline constexpr char kNoSpaceAfter[]  = ".([";
inline constexpr char kNoSpaceBefore[] = ";)[].,";
inline constexpr char kNone[]          = "none";
inline constexpr char kNonportableWhenExpandedFromMacrosForPreprocessorExpression[] =
    "nonportable when expanded from macros for preprocessor expression";
inline constexpr char kNotAllowedInThisVersion[]    = "not allowed in this version";
inline constexpr char kNotSupportedForTheseTokens[] = "not supported for these tokens";
inline constexpr char kNotSupportedForThisVersionOrEnabledExtensions[] =
    "not supported for this version or enabled extensions";
inline constexpr char kNotSupportedInThisProfile[]        = "not supported in this profile";
inline constexpr char kNumericLiteralTooBig[]             = "numeric literal too big";
inline constexpr char kNumericLiteralTooLong[]            = "numeric literal too long";
inline constexpr char kOctalAndHexSequencesNotSupported[] = "octal and hex sequences not supported";
inline constexpr char kOctalLiteralDigitTooLarge[]        = "octal literal digit too large";
inline constexpr char kOctalLiteralTooBig[]               = "octal literal too big";
inline constexpr char kOne[]                              = "1";
inline constexpr char kPadded16BitLiteral[]               = "16-bit  literal";
inline constexpr char kPaste[]                            = "##";
inline constexpr char kPoolallocDamageSZuByteAllocationAt0x[] =
    "PoolAlloc: Damage %s %zu byte allocation at 0x%p\n";
inline constexpr char kPragmaPrefix[]                   = "#pragma ";
inline constexpr char kPredefinedNamesCanTBeUnDefined[] = "predefined names can't be (un)defined:";
inline constexpr char kPreprocessingNumberTooLong[]     = "preprocessing number too long";
inline constexpr char kPreprocessor[]                   = "preprocessor";
inline constexpr char kPreprocessorDirectiveCannotBePrecededByAnotherToken[] =
    "preprocessor directive cannot be preceded by another token";
inline constexpr char kPreprocessorEvaluation[]           = "preprocessor evaluation";
inline constexpr char kProfileRequiresVersion150OrNewer[] = "profile requires version 150 or newer";
inline constexpr char kQuote[]                            = "\"";
inline constexpr char kQuoteNewline[]                     = "\"\n";
inline constexpr char kRequire[]                          = "require";
inline constexpr char kRequiredExtensionIsNotEnabled[]    = "required extension is not enabled";
inline constexpr char kShiftCountMustBeIn063[]            = "shift count must be in [0, 63]";
inline constexpr char kSignedIntegerOverflow[]            = "signed integer overflow";
inline constexpr char kSourceNumberOutOfRange[]           = "source number out of range";
inline constexpr char kSpace[]                            = " ";
inline constexpr char kSpaceQuote[]                       = " \"";
inline constexpr char kSpirVGenerationDoesNotSupportTheCompatibility[] =
    "SPIR-V generation does not support the compatibility profile";
inline constexpr char kString[]        = "string";
inline constexpr char kStringFormat[]  = "%s";
inline constexpr char kStringLiteral[] = "string literal";
inline constexpr char kStringLiteralsAreNotSupportedInCoreGlsl[] =
    "string literals are not supported in core GLSL";
inline constexpr char kSwitch[]             = "switch";
inline constexpr char kTokenPasting[]       = "token pasting (##)";
inline constexpr char kTooFewArgsInMacro[]  = "Too few args in Macro";
inline constexpr char kTooManyArgsInMacro[] = "Too many args in macro";
inline constexpr char kTrue[]               = "true";
inline constexpr char kU[]                  = "u";
inline constexpr char kUl[]                 = "ul";
inline constexpr char kUll[]                = "ull";
inline constexpr char kUnbalancedConditionalDirectivesInInclude[] =
    "unbalanced conditional directives in include";
inline constexpr char kUndefinedMacroInExpressionNotAllowedInEs[] =
    "undefined macro in expression not allowed in es profile";
inline constexpr char kUnexpected[]                      = "unexpected";
inline constexpr char kUnexpectedHash[]                  = "unexpected '#'";
inline constexpr char kUnexpectedLocation[]              = "unexpected location";
inline constexpr char kUnexpectedLocationEndOfArgument[] = "unexpected location; end of argument";
inline constexpr char kUnexpectedLocationEndOfReplacementList[] =
    "unexpected location; end of replacement list";
inline constexpr char kUnexpectedTokensFollowingDirective[] =
    "unexpected tokens following directive";
inline constexpr char kUnexpectedTokensFollowingIfdefDirectiveExpectedANewline[] =
    "unexpected tokens following #ifdef directive - expected a newline";
inline constexpr char kUnexpectedUseOf[]                  = "unexpected use of";
inline constexpr char kUnknownProfile[]                   = "unknown profile";
inline constexpr char kUnsupportedGlslVersionProfile[]    = "unsupported GLSL version/profile";
inline constexpr char kUnsupportedPreprocessingOperator[] = "unsupported preprocessing operator";
inline constexpr char kUsedAtEndOfCommentButThisVersion[] =
    "used at end of comment, but this version does not provide line continuation";
inline constexpr char kUsedAtEndOfCommentTheFollowingLine[] =
    "used at end of comment; the following line is still part of the comment";
inline constexpr char kVersion[]    = "version";
inline constexpr char kVersion300[] = "300";
inline constexpr char kVersion310[] = "310";
inline constexpr char kVersion320[] = "320";
inline constexpr char kVersionDoesNotMatchSelectedLanguage[] =
    "version does not match selected language";
inline constexpr char kVersionPrefix[] = "#version ";
inline constexpr char kWarn[]          = "warn";
inline constexpr char kWarningLabel[]  = "WARNING: ";
inline constexpr char kWhile[]         = "while";
inline constexpr char kZero[]          = "0";

}

#endif
