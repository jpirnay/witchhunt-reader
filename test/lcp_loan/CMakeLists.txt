# Library loans (Readium LCP): lib/LcpLoan's license reader, the LCP service's messages and the device's
# crypto. OpenSSL stands in for the device's crypto (OpensslCrypto.h) and RNG; without it the suite is
# skipped.
find_package(OpenSSL)
if(NOT OPENSSL_FOUND)
  message(STATUS "lcp_loan: OpenSSL not found, LcpLoanTest skipped")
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
)

target_link_libraries(LcpLoanTest PRIVATE
  crosspoint_test_common
  OpenSSL::Crypto
  GTest::gtest_main
)

gtest_discover_tests(LcpLoanTest)
