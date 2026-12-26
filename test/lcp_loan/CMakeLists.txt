# Library loans (Readium LCP): lib/LcpLoan's license reader, the LCP service's messages and the device's
# crypto, and src/LcpStore. OpenSSL stands in for the device's crypto (OpensslCrypto.h) and RNG; without it
# the suites are skipped.
find_package(OpenSSL)
if(NOT OPENSSL_FOUND)
  message(STATUS "lcp_loan: OpenSSL not found, LcpLoanTest and LcpStoreTest skipped")
  return()
endif()

add_executable(LcpLoanTest
  LcpLicenseTest.cpp
  LcpServiceTest.cpp
  LcpCryptoTest.cpp
  ${REPO_ROOT}/lib/LcpLoan/LcpLicense.cpp
  ${REPO_ROOT}/lib/LcpLoan/LcpService.cpp
  ${REPO_ROOT}/lib/LcpLoan/LcpCrypto.cpp
  ${REPO_ROOT}/lib/JsonParser/StreamingJsonParser.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/lib/DeviceSecret/DeviceSecret.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(LcpLoanTest PRIVATE
  # nvs.h and esp_random.h: a map and OpenSSL's RNG in place of NVS and the chip's.
  ${REPO_ROOT}/test/book_protection/shims
  # wolfssl/wolfcrypt/coding.h for Base64_Decode.
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/lib/LcpLoan
  ${REPO_ROOT}/lib/JsonParser
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/DeviceSecret
  ${REPO_ROOT}/lib/BssMutex
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Logging
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(LcpLoanTest PRIVATE
  crosspoint_test_common
  OpenSSL::Crypto
  GTest::gtest_main
)

gtest_discover_tests(LcpLoanTest)

# The store, over the in-memory card of json_file and the fixed reader MAC of obfuscation.
add_executable(LcpStoreTest
  LcpStoreTest.cpp
  ${REPO_ROOT}/src/LcpStore.cpp
  ${REPO_ROOT}/lib/FsHelpers/RecordFile.cpp
  ${REPO_ROOT}/lib/Serialization/FixedDecimal.cpp
  ${REPO_ROOT}/lib/Serialization/JsonFile.cpp
  ${REPO_ROOT}/lib/Serialization/JsonText.cpp
  ${REPO_ROOT}/lib/Serialization/ObfuscationUtils.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/test/zip_entry_reader/LoggingStub.cpp
)

target_include_directories(LcpStoreTest PRIVATE
  ${REPO_ROOT}/test/json_file/stubs    # the in-memory HalStorage.h; shadows the test/shims stub
  ${REPO_ROOT}/test/obfuscation/shims  # esp_mac.h, base64.h
  ${REPO_ROOT}/test/shims
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/FsHelpers
  ${REPO_ROOT}/lib/Serialization
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Logging
)

target_compile_definitions(LcpStoreTest PRIVATE ARDUINOJSON_ENABLE_ARDUINO_STRING=1 ARDUINOJSON_ENABLE_ARDUINO_PRINT=1)

target_link_libraries(LcpStoreTest PRIVATE
  crosspoint_test_common
  ArduinoJson
  GTest::gtest_main
)

gtest_discover_tests(LcpStoreTest)
