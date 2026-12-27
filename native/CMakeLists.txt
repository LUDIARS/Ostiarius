# Ostiarius native (C++): Node 版 (server/) の C++ 移植。計画は spec/plan/native-migration.md。
# Node 版は最終段まで残し、各段は Node 版との突き合わせで同じ答えを確かめてから使う。
#
# Targets:
#   ostiarius_native_core   attestation (Ed25519 の compact 署名。CONTRACTS §1 と同形式)・位置の宣言・
#                           会場登録・purpose guard (段0・段1)、設定 (config・TLS・施設 ID・会場位置、段1)、
#                           HTTP の防御判定 (Host / Origin 許可リスト・レート制限・nonce・防御ヘッダ・転送路・経路表、段1)
#   ostiarius-native        `version` (OpenSSL・SQLite・Lapilli の動作確認)
#   ostiarius_native_test_* 単体テスト (ctest)
cmake_minimum_required(VERSION 3.25)
project(OstiariusNative VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(OSTIARIUS_NATIVE_TESTS "Build the Ostiarius native tests" ON)
option(OSTIARIUS_NATIVE_FUZZ "Build the libFuzzer targets (Clang only)" OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/OstiariusNativeDependencies.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/OstiariusWebAssets.cmake")

function(ostiarius_configure_target target)
  target_compile_features(${target} PUBLIC cxx_std_23)
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  if(MSVC)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /permissive- /bigobj)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 UNICODE _UNICODE)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  lorica_harden_target(${target})
endfunction()

add_library(ostiarius_native_core STATIC
  src/acme/cli.cpp
  src/acme/client.cpp
  src/acme/cloudflare_txt.cpp
  src/acme/excubitor_token.cpp
  src/acme/keys.cpp
  src/acme/order.cpp
  src/attestation/attestation.cpp
  src/attestation/key_store.cpp
  src/attestation/location_statement.cpp
  src/attestation/purpose_guard.cpp
  src/attestation/venue_registration.cpp
  src/config/env.cpp
  src/config/facility_id.cpp
  src/config/facility_location.cpp
  src/config/config.cpp
  src/config/service_link_config.cpp
  src/config/tls_config.cpp
  src/cernere/attestation_submit.cpp
  src/cernere/composite.cpp
  src/cernere/consent_client.cpp
  src/cernere/consent_outbox.cpp
  src/cernere/credential_sync.cpp
  src/cernere/face_sync.cpp
  src/cernere/identity_call.cpp
  src/cernere/profile_client.cpp
  src/cernere/service_token.cpp
  src/cernere/shared_token.cpp
  src/cernere/student_auth.cpp
  src/chain/chain_records.cpp
  src/chain/screen_chains.cpp
  src/checkin/attendance_outbox.cpp
  src/checkin/attendance_sender.cpp
  src/checkin/automatic_attendance.cpp
  src/checkin/gateway_registration.cpp
  src/checkin/login_checkin.cpp
  src/checkin/passkey_checkin.cpp
  src/cocoiru/session_store.cpp
  src/face/backup.cpp
  src/face/challenge.cpp
  src/face/enrollment_session.cpp
  src/face/local_key.cpp
  src/face/local_store.cpp
  src/face/review.cpp
  src/face/sidecar_client.cpp
  src/face/staff_session.cpp
  src/face/verification_flow.cpp
  src/http_security/host_allowlist.cpp
  src/http_security/lan_guard.cpp
  src/http_security/lan_routes.cpp
  src/http_security/loopback.cpp
  src/http_security/nonce.cpp
  src/http_security/origin_allowlist.cpp
  src/http_security/rate_limit.cpp
  src/http_security/security_headers.cpp
  src/http_security/transport.cpp
  src/http_security/venue_lan.cpp
  src/kiosk/authorization.cpp
  src/kiosk/identity_sessions.cpp
  src/lan_dns/cloudflare.cpp
  src/lan_dns/config.cpp
  src/net/dns_client.cpp
  src/net/interfaces.cpp
  src/net/lan_route.cpp
  src/onsite_mfa/completion.cpp
  src/onsite_mfa/session_store.cpp
  src/qr/png.cpp
  src/qr/qr_code.cpp
  src/routes/automatic_checkin_routes.cpp
  src/routes/chain_routes.cpp
  src/routes/checkin_chains.cpp
  src/routes/cocoiru_routes.cpp
  src/routes/enroll_chains.cpp
  src/routes/enroll_routes.cpp
  src/routes/face_routes.cpp
  src/routes/kiosk_routes.cpp
  src/routes/mobile_checkin_routes.cpp
  src/routes/onsite_mfa_routes.cpp
  src/routes/passkey_routes.cpp
  src/routes/review_routes.cpp
  src/routes/staff_routes.cpp
  src/routes/venue_registration_routes.cpp
  src/server/app.cpp
  src/server/fetch.cpp
  src/server/form.cpp
  src/server/message.cpp
  src/server/periodic.cpp
  src/server/portus_server.cpp
  src/server/request_target.cpp
  src/server/router.cpp
  src/server/service.cpp
  src/server/template.cpp
  src/server/url_encode.cpp
  src/store/db.cpp
  src/venue_registration/issue.cpp
  src/webauthn/assertion.cpp
  src/webauthn/authenticator_data.cpp
  src/webauthn/base64.cpp
  src/webauthn/cbor.cpp
  src/webauthn/cose.cpp
  src/wire/service_link.cpp)
target_include_directories(ostiarius_native_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(ostiarius_native_core PUBLIC Lapilli::core Lapilli::crypto lapilli::sqlite portus::portus OpenSSL::Crypto PRIVATE Celeritas::celeritas)
# 契約の実行時 (Lorica) は共有ライブラリなので、実行ファイルの隣に置いて、そこから読む。
set_target_properties(lorica_contracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
if(WIN32)
  target_sources(ostiarius_native_core PRIVATE src/net/dns_client_win.cpp)
  target_link_libraries(ostiarius_native_core PUBLIC iphlpapi ws2_32)
else()
  target_sources(ostiarius_native_core PRIVATE src/net/dns_client_posix.cpp)
endif()
ostiarius_configure_target(ostiarius_native_core)
ostiarius_embed_web(ostiarius_native_core kiosk.html mobile-checkin.html mobile-checkin.wifi.html mobile-checkin.closed.html
  mobile-checkin.form.html mobile-checkin.script.html)

add_executable(ostiarius-native src/tools/ostiarius_native_main.cpp)
target_link_libraries(ostiarius-native PRIVATE ostiarius_native_core ostiarius_sqlite)
set_target_properties(ostiarius-native PROPERTIES BUILD_RPATH "$ORIGIN" BUILD_RPATH_USE_ORIGIN ON)
ostiarius_configure_target(ostiarius-native)

if(OSTIARIUS_NATIVE_FUZZ)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "OSTIARIUS_NATIVE_FUZZ needs Clang (libFuzzer)")
  endif()
  target_compile_options(ostiarius_native_core PRIVATE -fsanitize=fuzzer-no-link,address,undefined)
  add_executable(ostiarius_native_fuzz_webauthn fuzz/webauthn_fuzz.cpp)
  target_link_libraries(ostiarius_native_fuzz_webauthn PRIVATE ostiarius_native_core)
  ostiarius_configure_target(ostiarius_native_fuzz_webauthn)
  target_compile_options(ostiarius_native_fuzz_webauthn PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_options(ostiarius_native_fuzz_webauthn PRIVATE -fsanitize=fuzzer,address,undefined)
endif()

if(OSTIARIUS_NATIVE_TESTS)
  enable_testing()
  function(ostiarius_add_test name)
    add_executable(ostiarius_native_test_${name} tests/${name}_test.cpp)
    target_link_libraries(ostiarius_native_test_${name} PRIVATE Lapilli::test_main ostiarius_native_core ${ARGN})
    target_compile_definitions(ostiarius_native_test_${name} PRIVATE
      OSTIARIUS_NATIVE_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    ostiarius_configure_target(ostiarius_native_test_${name})
    add_test(NAME ostiarius.native.${name} COMMAND ostiarius_native_test_${name})
    set_tests_properties(ostiarius.native.${name} PROPERTIES TIMEOUT 120)
  endfunction()
  # scripts/native/acme-parity が Node 版と並べて動かす。
  add_executable(ostiarius_native_acme_probe tests/acme_probe.cpp)
  target_link_libraries(ostiarius_native_acme_probe PRIVATE ostiarius_native_core)
  ostiarius_configure_target(ostiarius_native_acme_probe)
  ostiarius_add_test(attestation)
  ostiarius_add_test(stage1)
  ostiarius_add_test(http_security)
  ostiarius_add_test(config)
  ostiarius_add_test(stage2)
  ostiarius_add_test(webauthn)
  ostiarius_add_test(qr)
  ostiarius_add_test(server)
  ostiarius_add_test(identity)
  ostiarius_add_test(face_consent)
  ostiarius_add_test(outbound_wait)
  ostiarius_add_test(enroll_chain)
  ostiarius_add_test(checkin_chain)
  ostiarius_add_test(service_link Celeritas::celeritas)
  ostiarius_add_test(stage6)
  ostiarius_add_test(webauthn_fuzz_smoke)
  target_sources(ostiarius_native_test_webauthn_fuzz_smoke PRIVATE fuzz/webauthn_fuzz.cpp)
  # 指示付き初期化子で省いた optional メンバーは既定値 (nullopt) でよい。
  if(NOT MSVC)
    target_compile_options(ostiarius_native_test_stage2 PRIVATE -Wno-missing-field-initializers)
  endif()
  # 契約 (Augur、native/augur.contracts.json): 単体テストの全入力で違反ゼロ・全契約を観測。
  add_test(NAME ostiarius.native.contracts COMMAND "${CMAKE_COMMAND}"
    "-DLOG_DIR=${CMAKE_CURRENT_BINARY_DIR}/contract-logs"
    "-DTESTS=$<TARGET_FILE:ostiarius_native_test_attestation>;$<TARGET_FILE:ostiarius_native_test_stage1>;$<TARGET_FILE:ostiarius_native_test_http_security>;$<TARGET_FILE:ostiarius_native_test_config>;$<TARGET_FILE:ostiarius_native_test_stage2>;$<TARGET_FILE:ostiarius_native_test_server>;$<TARGET_FILE:ostiarius_native_test_identity>;$<TARGET_FILE:ostiarius_native_test_stage6>"
    "-DCONTRACTS=C-1;C-2;C-3;C-4;C-5;C-6;C-7;C-8;C-9;C-10;C-11;C-12;C-13;C-14;C-15;C-16;C-17;C-18;C-19;C-20;C-21;C-22;C-23;C-24;C-25;C-26;C-27;C-28"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_contract_log.cmake")
  set_tests_properties(ostiarius.native.contracts PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
  add_test(NAME ostiarius.native.version COMMAND ostiarius-native version)
  set_tests_properties(ostiarius.native.version PROPERTIES
    PASS_REGULAR_EXPRESSION "\"sqlite\":\"3\\.53\\.4\"")
endif()
