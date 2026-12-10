include_guard(DIRECTORY)

option(XOS_INCLUDE_BLOB_PORTABLE "Use only standard C++ to embed files" OFF)

# Enable assembly only on known object formats when the toolchain provides a GNU-style assembler.
if(NOT XOS_INCLUDE_BLOB_PORTABLE AND NOT MSVC AND
   CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$" AND
   (APPLE OR CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|FreeBSD|NetBSD|OpenBSD|DragonFly)$"))
    include(CheckLanguage)
    if(NOT DEFINED CMAKE_ASM_COMPILER_TARGET AND CMAKE_CXX_COMPILER_TARGET)
        set(CMAKE_ASM_COMPILER_TARGET "${CMAKE_CXX_COMPILER_TARGET}")
    endif()
    check_language(ASM)
    if(CMAKE_ASM_COMPILER)
        enable_language(ASM)
    endif()
endif()

# Attach one file to a target. Accept the original name-first form as well.
function(xos_include_blob target input)
    set(option_start 2)
    if(ARGC GREATER 2 AND input MATCHES "^[A-Z][A-Za-z0-9]*$" AND
       NOT ARGV2 MATCHES "^(AS|PORTABLE|ALIGNMENT)$")
        set(name "${input}")
        set(input "${ARGV2}")
        set(option_start 3)
    endif()
    cmake_parse_arguments(PARSE_ARGV ${option_start} blob "PORTABLE" "AS;ALIGNMENT" "")
    if(blob_UNPARSED_ARGUMENTS OR blob_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "include-blob: expected optional AS <name>, ALIGNMENT <bytes>, or PORTABLE")
    endif()
    if(DEFINED blob_AS)
        if(option_start EQUAL 3)
            message(FATAL_ERROR "include-blob: use AS or the positional name for '${input}'")
        endif()
        set(name "${blob_AS}")
    elseif(option_start EQUAL 2)
        get_filename_component(filename "${input}" NAME)
        string(REGEX REPLACE "^(.+)\\.[^.]*$" "\\1" stem "${filename}")
        string(REGEX MATCHALL "[A-Za-z0-9]+" words "${stem}")
        set(name "")
        foreach(word IN LISTS words)
            string(SUBSTRING "${word}" 0 1 first)
            string(SUBSTRING "${word}" 1 -1 rest)
            string(TOUPPER "${first}" first)
            string(APPEND name "${first}${rest}")
        endforeach()
        if(name MATCHES "^[0-9]")
            string(PREPEND name "Asset")
        endif()
    endif()
    if(NOT name MATCHES "^[A-Z][A-Za-z0-9]*$")
        message(FATAL_ERROR "include-blob: use AS with a PascalCase name for '${input}'")
    endif()
    string(TOUPPER "${name}" name_key)
    get_property(names TARGET "${target}" PROPERTY XOS_INCLUDE_BLOB_NAMES)
    if(name_key IN_LIST names)
        message(FATAL_ERROR "include-blob: duplicate name '${name}' on ${target}; use AS for '${input}'")
    endif()
    set_property(TARGET "${target}" APPEND PROPERTY XOS_INCLUDE_BLOB_NAMES "${name_key}")

    if(NOT TARGET Python3::Interpreter)
        find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    endif()
    if(NOT DEFINED blob_ALIGNMENT)
        set(blob_ALIGNMENT 64)
    endif()

    set(backend cpp)
    set(extension cc)
    if(NOT blob_PORTABLE AND NOT XOS_INCLUDE_BLOB_PORTABLE AND NOT MSVC AND
       CMAKE_ASM_COMPILER_LOADED AND CMAKE_ASM_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        if(APPLE)
            set(backend macho)
            set(extension S)
        elseif(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|FreeBSD|NetBSD|OpenBSD|DragonFly)$")
            set(backend elf)
            set(extension S)
        endif()
    endif()

    get_filename_component(input "${input}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    set(generator "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/generate.py")
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/${target}-assets")
    set(stem "${directory}/include-blob/${name}")
    set(source "${stem}.${extension}")
    set(header "${stem}.h")
    set(scope "${PROJECT_NAME}::${target}")
    set(settings "${stem}.settings")
    file(GENERATE OUTPUT "${settings}"
        CONTENT "${backend}\n${blob_ALIGNMENT}\n${scope}\n${input}\n")

    add_custom_command(
        OUTPUT "${source}" "${header}"
        COMMAND Python3::Interpreter "${generator}" "${input}" --name "${name}"
                --output-dir "${directory}" --backend "${backend}"
                --alignment "${blob_ALIGNMENT}" --scope "${scope}"
        DEPENDS "${input}" "${generator}" "${settings}"
        VERBATIM)
    set_source_files_properties("${source}" PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON)
    target_sources("${target}" PRIVATE "${source}" "${header}")
    target_include_directories("${target}" PRIVATE
        "${directory}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../..")
    target_compile_features("${target}" PRIVATE cxx_std_20)
endfunction()
