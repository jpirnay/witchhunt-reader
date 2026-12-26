# The download loop, and where SecureHttpClient sends credentials, over a scripted network; its
# https test (HttpsSchemeTest.cpp); response header lines past its line cap (LongHeaderTest.cpp);
# responses that carry no body (BodilessReplyTest.cpp); and how a URL is read for a request
# (UrlTargetTest.cpp); where an OPDS catalog's login may go (OpdsLoginScopeTest.cpp); the KOReader
# sync server a stored URL names, and when its login stays (KOReaderServerUrlTest.cpp); a request
# stopped by its cancel check (RequestCancelTest.cpp); an answer the heap has no room for
# (BufferedBodyTest.cpp).
# The stubs (Arduino, Client, WiFiClient, WiFi, base64, Logging) come first on the include path; the
# stub SecureClient is in RangeDownloadTest.cpp.
add_executable(RangeDownloadTest
  RangeDownloadTest.cpp
  CredentialRedirectTest.cpp
  UrlOnTheWireTest.cpp
  DeadHostTest.cpp
  HttpsSchemeTest.cpp
  TlsHopTest.cpp
  LongHeaderTest.cpp
  BodilessReplyTest.cpp
  BufferedBodyTest.cpp
  UrlTargetTest.cpp
  OpdsLoginScopeTest.cpp
  RequestCancelTest.cpp
  KOReaderServerUrlTest.cpp
  ${REPO_ROOT}/lib/SecureNet/src/RangeDownload.cpp
  ${REPO_ROOT}/lib/SecureNet/src/SecureHttpClient.cpp
  ${REPO_ROOT}/lib/SecureNet/src/HttpRange.cpp
  ${REPO_ROOT}/lib/SecureNet/src/TlsPolicy.cpp
  ${REPO_ROOT}/lib/SecureNet/src/UrlTarget.cpp
  ${REPO_ROOT}/src/util/UrlUtils.cpp
)

target_include_directories(RangeDownloadTest BEFORE PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/SecureNet/include
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/KOReaderSync
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/epub_pipeline  # last: only for its esp_heap_caps.h stub (HeapFit.h)
)

target_link_libraries(RangeDownloadTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(RangeDownloadTest)
