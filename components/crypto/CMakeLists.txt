cmake_minimum_required(VERSION 3.21)
project(XOSCrypto VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
find_package(OpenSSL 3.6 REQUIRED COMPONENTS Crypto)
find_package(Threads REQUIRED)

add_library(xos_crypto STATIC
    certificate.cc
    constants.cc
    diffie-hellman.cc
    ecdh.cc
    encapsulation.cc
    factories.cc
    hash.cc
    jwk.cc
    kdf.cc
    key-object.cc
    key-pair.cc
    mac.cc
    pkcs12.cc
    prime.cc
    provider.cc
    random.cc
    rsa.cc
    signature.cc
    system-support.cc
    x509-certificate.cc
    detail/cipher-context.cc
    detail/openssl.cc
)
add_library(XOS::crypto ALIAS xos_crypto)
set_target_properties(xos_crypto PROPERTIES
    CXX_EXTENSIONS OFF
    EXPORT_NAME crypto
    POSITION_INDEPENDENT_CODE ON
)
target_compile_features(xos_crypto PUBLIC cxx_std_20)
target_include_directories(xos_crypto PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(xos_crypto PRIVATE OpenSSL::Crypto PUBLIC Threads::Threads)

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
install(DIRECTORY ./ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/crypto
    FILES_MATCHING PATTERN "*.h" PATTERN "detail" EXCLUDE PATTERN "cmake" EXCLUDE
)
install(FILES ../../common/types/system-support.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/common/types)
install(FILES detail/cipher-context.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/crypto/detail)

option(XOS_CRYPTO_BUILD_TESTS "Build the standalone crypto test suite" OFF)
if(XOS_CRYPTO_BUILD_TESTS)
    enable_testing()
    add_executable(xos_crypto_tests ../../benchmark/crypto/crypto-tests.cc)
    target_link_libraries(xos_crypto_tests PRIVATE XOS::crypto)
    add_test(NAME crypto COMMAND xos_crypto_tests)
    set_tests_properties(crypto PROPERTIES TIMEOUT 60)
endif()
