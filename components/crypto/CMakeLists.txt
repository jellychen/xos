cmake_minimum_required(VERSION 3.21)
project(XOSCrypto VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# The installed feature header records the options used for this archive.
set(crypto_features)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/crypto-features.h.in" crypto_feature_defines
    REGEX "^#define XOS_CRYPTO_HAS_")
foreach(feature_define IN LISTS crypto_feature_defines)
    if(feature_define MATCHES "^#define XOS_CRYPTO_HAS_BACKEND ")
        continue()
    endif()
    string(REGEX MATCH "XOS_CRYPTO_HAS_([A-Z0-9_]+)" feature_macro "${feature_define}")
    set(feature "${CMAKE_MATCH_1}")
    option(XOS_CRYPTO_ENABLE_${feature} "Build the Crypto ${feature} operation group" ON)
    list(APPEND crypto_features "${feature}")
endforeach()

include(cmake/Backend.cmake)
foreach(feature IN LISTS crypto_features)
    set(feature_macro "XOS_CRYPTO_HAS_${feature}")
    if(XOS_CRYPTO_HAS_BACKEND AND XOS_CRYPTO_ENABLE_${feature})
        set("${feature_macro}" 1)
    else()
        set("${feature_macro}" 0)
    endif()
endforeach()
configure_file(crypto-features.h.in "${CMAKE_CURRENT_BINARY_DIR}/crypto/crypto-features.h")

add_library(xos_crypto STATIC system-support.cc provider.cc)
if(XOS_CRYPTO_HAS_BACKEND)
    target_sources(xos_crypto PRIVATE
        certificate.cc
        constants.cc
        jwk.cc
        key-object.cc
        key-pair.cc
        openssl-support.cc
        pkcs12.cc
        random.cc
        x509-certificate.cc
    )
    function(xos_crypto_group group)
        if(XOS_CRYPTO_ENABLE_${group})
            target_sources(xos_crypto PRIVATE ${ARGN})
        endif()
    endfunction()
    xos_crypto_group(HASH hash.cc)
    xos_crypto_group(MAC mac.cc)
    xos_crypto_group(CIPHER cipher-context.cc aead.cc)
    xos_crypto_group(SIGNATURE signature.cc)
    xos_crypto_group(RSA_CIPHER rsa.cc)
    xos_crypto_group(DIFFIE_HELLMAN diffie-hellman.cc)
    xos_crypto_group(ECDH ecdh.cc)
    xos_crypto_group(PRIME prime.cc)

    if(XOS_CRYPTO_ENABLE_MAC OR XOS_CRYPTO_ENABLE_CIPHER)
        target_sources(xos_crypto PRIVATE factories.cc)
    endif()
    if(XOS_CRYPTO_ENABLE_PBKDF2 OR XOS_CRYPTO_ENABLE_HKDF OR
       XOS_CRYPTO_ENABLE_SCRYPT OR XOS_CRYPTO_ENABLE_ARGON2)
        target_sources(xos_crypto PRIVATE kdf.cc)
    endif()
    if(XOS_CRYPTO_ENABLE_KEY_AGREEMENT OR XOS_CRYPTO_ENABLE_KEM)
        target_sources(xos_crypto PRIVATE encapsulation.cc)
    endif()
endif()
add_library(XOS::crypto ALIAS xos_crypto)
set_target_properties(xos_crypto PROPERTIES
    CXX_EXTENSIONS OFF
    EXPORT_NAME crypto
    POSITION_INDEPENDENT_CODE ON
)
target_compile_features(xos_crypto PUBLIC cxx_std_20)
target_include_directories(xos_crypto PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/crypto>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(XOS_CRYPTO_HAS_BACKEND)
    target_link_libraries(xos_crypto PRIVATE OpenSSL::Crypto PUBLIC Threads::Threads)

    # A prebuilt archive expects the OpenSSL ABI used at build time.
    string(REGEX MATCH "^([0-9]+)[.]([0-9]+)" openssl_series "${OPENSSL_VERSION}")
    math(EXPR openssl_next_major "${CMAKE_MATCH_1} + 1")
    set(XOS_CRYPTO_OPENSSL_RANGE "${openssl_series}...<${openssl_next_major}")
endif()

configure_package_config_file(cmake/XOSCryptoConfig.cmake.in XOSCryptoConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/XOSCrypto
)
write_basic_package_version_file(XOSCryptoConfigVersion.cmake COMPATIBILITY SameMinorVersion)
install(TARGETS xos_crypto EXPORT XOSCryptoTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(EXPORT XOSCryptoTargets NAMESPACE XOS:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/XOSCrypto)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/XOSCryptoConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/XOSCryptoConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/XOSCrypto
)
file(GLOB crypto_public_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.h")
list(REMOVE_ITEM crypto_public_headers
    "${CMAKE_CURRENT_SOURCE_DIR}/key-access.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/openssl-support.h"
)
install(FILES ${crypto_public_headers} "${CMAKE_CURRENT_BINARY_DIR}/crypto/crypto-features.h"
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/crypto)
install(FILES ../../common/types/system-support.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/common/types)

option(XOS_CRYPTO_BUILD_TESTS "Build the standalone crypto test suite" OFF)
if(XOS_CRYPTO_BUILD_TESTS)
    enable_testing()
    add_test(NAME crypto_platforms COMMAND "${CMAKE_COMMAND}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/../../benchmark/crypto/platform-tests.cmake")
    if(NOT XOS_CRYPTO_HAS_BACKEND)
        add_executable(xos_crypto_tests ../../benchmark/crypto/unsupported-tests.cc)
        target_link_libraries(xos_crypto_tests PRIVATE XOS::crypto)
        add_test(NAME crypto_unsupported COMMAND xos_crypto_tests)
        return()
    endif()
    add_executable(xos_crypto_tests ../../benchmark/crypto/crypto-tests.cc)
    target_link_libraries(xos_crypto_tests PRIVATE XOS::crypto)
    add_test(NAME crypto COMMAND xos_crypto_tests)
    set_tests_properties(crypto PROPERTIES TIMEOUT 60)
    if(NOT CMAKE_CROSSCOMPILING)
        add_test(NAME crypto_no_provider COMMAND xos_crypto_tests --no-provider)
        set_tests_properties(crypto_no_provider PROPERTIES TIMEOUT 10
            ENVIRONMENT "OPENSSL_CONF=${CMAKE_CURRENT_SOURCE_DIR}/../../benchmark/crypto/null-provider.cnf")
    endif()

    add_executable(xos_crypto_provider_tests ../../benchmark/crypto/crypto-provider-tests.cc)
    target_link_libraries(xos_crypto_provider_tests PRIVATE XOS::crypto)
    add_test(NAME crypto_provider_catalog COMMAND xos_crypto_provider_tests)
    set_tests_properties(crypto_provider_catalog PROPERTIES TIMEOUT 90)

    add_executable(xos_crypto_bench EXCLUDE_FROM_ALL ../../benchmark/crypto/crypto-bench.cc)
    target_link_libraries(xos_crypto_bench PRIVATE XOS::crypto)
endif()
