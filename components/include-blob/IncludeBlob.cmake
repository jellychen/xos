include_guard(DIRECTORY)

option(XOS_INCLUDE_BLOB_PORTABLE "Use only standard C++ to embed files" OFF)

# Probe by compiling only. Cross builds must never run a target executable on the host.
function(_xos_blob_check_assembler format)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    string(TOUPPER "${format}" format_key)
    try_compile(_xos_blob_can_embed "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/include-blob-check"
        SOURCES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/check-incbin.S"
        COMPILE_DEFINITIONS "-DXOS_INCLUDE_BLOB_${format_key}")
    if(_xos_blob_can_embed)
        set(_xos_blob_backend "${format}" PARENT_SCOPE)
    endif()
endfunction()

set(_xos_blob_backend cpp)
if(NOT XOS_INCLUDE_BLOB_PORTABLE AND NOT MSVC AND
   CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$" AND
   (NOT CMAKE_CROSSCOMPILING OR APPLE OR ANDROID OR CMAKE_ASM_COMPILER) AND
   (APPLE OR CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|FreeBSD|NetBSD|OpenBSD|DragonFly|BSD)$"))
    include(CheckLanguage)
    if(NOT DEFINED CMAKE_ASM_COMPILER_TARGET AND CMAKE_CXX_COMPILER_TARGET)
        set(CMAKE_ASM_COMPILER_TARGET "${CMAKE_CXX_COMPILER_TARGET}")
    endif()
    check_language(ASM)
    if(CMAKE_ASM_COMPILER)
        enable_language(ASM)
        if(APPLE)
            _xos_blob_check_assembler(macho)
        else()
            _xos_blob_check_assembler(elf)
        endif()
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

    if(blob_PORTABLE OR XOS_INCLUDE_BLOB_PORTABLE OR NOT _xos_blob_backend MATCHES "^(macho|elf)$")
        set(backend cpp)
        set(extension cc)
    else()
        set(backend "${_xos_blob_backend}")
        set(extension S)
    endif()

    get_filename_component(input "${input}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    set(generator "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/generate.py")
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/${target}-assets")
    set(stem "${directory}/include-blob/${name}")
    set(source "${stem}.${extension}")
    set(header "${stem}.h")
    set(scope "${PROJECT_NAME}::${target}")
    set(settings "${stem}.settings")
    set(size_option "")
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(size_option --target-32bit)
    endif()
    file(GENERATE OUTPUT "${settings}"
        CONTENT "${backend}\n${blob_ALIGNMENT}\n${scope}\n${input}\n${size_option}\n")

    add_custom_command(
        OUTPUT "${source}" "${header}"
        COMMAND Python3::Interpreter "${generator}" "${input}" --name "${name}"
                --output-dir "${directory}" --backend "${backend}"
                --alignment "${blob_ALIGNMENT}" --scope "${scope}" ${size_option}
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
