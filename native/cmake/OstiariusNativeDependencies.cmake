# Ostiarius native の依存。取得物はすべて commit か SHA-256 で固定する
# (spec/plan/native-migration.md の「依存」)。
#   - Lapilli native: lib/lapilli サブモジュール (33c28e7、Cernere と同じ固定先)。
#     crypto を使う (HTTP は Portus なので net は組まない)。nlohmann_json は Lapilli 経由。
#   - Lorica: 契約 (Lorica::contracts) つきの版を先に取り込み、Lapilli・Portus・Celeritas に同じものを使わせる。
#   - Portus (cpp/): HTTP / HTTPS の待受、HTTP と WebSocket のクライアント。commit で固定。
#   - Celeritas: サービスどうしの接続 (同じ PC は管、別の PC は wss)。Portus と必ず一緒に上げる。commit で固定。
#   - OpenSSL 3 以上 (システム)。Ed25519・AES-256-GCM・ECDSA / RSA の検証・X.509。
#   - SQLite: better-sqlite3 13.0.3 が同梱している amalgamation (Node 版と同じ実体)。npm の tarball を固定。
# FETCHCONTENT_SOURCE_DIR_<NAME> で取得済みのコピーを指せる (LORICA / JSON / PORTUS / CELERITAS / OSTIARIUS_SQLITE)。
include_guard(GLOBAL)
include(FetchContent)

set(OSTIARIUS_LAPILLI_DIR "${CMAKE_CURRENT_LIST_DIR}/../../lib/lapilli/native" CACHE PATH
    "Lapilli native sources (default: the lib/lapilli submodule)")
if(NOT EXISTS "${OSTIARIUS_LAPILLI_DIR}/CMakeLists.txt")
  message(FATAL_ERROR "Ostiarius native: ${OSTIARIUS_LAPILLI_DIR} が無い。git submodule update --init lib/lapilli を実行する")
endif()
find_package(Threads REQUIRED)
find_package(OpenSSL 3 REQUIRED)
set_property(TARGET OpenSSL::Crypto APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS OPENSSL_SUPPRESS_DEPRECATED)

# --- Lorica (契約の実行時は共有ライブラリ。実行ファイルの隣に置く) -------------------------------
set(LORICA_BUILD_PROTECTION OFF CACHE BOOL "" FORCE)
set(LORICA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(lorica
  GIT_REPOSITORY https://github.com/LUDIARS/Lorica.git
  GIT_TAG bf6e494bb709b9c567e1f73c40968e35553dffe1
  OVERRIDE_FIND_PACKAGE)
FetchContent_MakeAvailable(lorica)

set(LAPILLI_NATIVE_CRYPTO ON CACHE BOOL "" FORCE)
set(LAPILLI_NATIVE_ONE_SHOT OFF CACHE BOOL "" FORCE)
set(LAPILLI_NATIVE_NET OFF CACHE BOOL "" FORCE)
set(LAPILLI_NATIVE_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${OSTIARIUS_LAPILLI_DIR}" "${CMAKE_BINARY_DIR}/_deps/lapilli-build")

# --- SQLite (better-sqlite3 13.0.3 同梱の 3.53.4) ---------------------------------------------
FetchContent_Declare(ostiarius_sqlite
  URL https://registry.npmjs.org/better-sqlite3/-/better-sqlite3-13.0.3.tgz
  URL_HASH SHA256=77e0513dc1a469fb3bceec4c7fb5ad3f403109787eda05be047ec17fd56868cb
  SOURCE_SUBDIR ostiarius-no-build)
FetchContent_MakeAvailable(ostiarius_sqlite)
add_library(ostiarius_sqlite STATIC "${ostiarius_sqlite_SOURCE_DIR}/deps/sqlite3/sqlite3.c")
target_include_directories(ostiarius_sqlite SYSTEM PUBLIC "${ostiarius_sqlite_SOURCE_DIR}/deps/sqlite3")
# better-sqlite3 の deps/download.sh と同じ主要な定義 (DB ファイルの互換のため)。
target_compile_definitions(ostiarius_sqlite PRIVATE
  SQLITE_DEFAULT_CACHE_SIZE=-16000 SQLITE_DEFAULT_FOREIGN_KEYS=1 SQLITE_DEFAULT_MEMSTATUS=0
  SQLITE_DEFAULT_WAL_SYNCHRONOUS=1 SQLITE_DQS=0 SQLITE_ENABLE_COLUMN_METADATA SQLITE_ENABLE_FTS5
  SQLITE_ENABLE_JSON1 SQLITE_ENABLE_MATH_FUNCTIONS SQLITE_ENABLE_STAT4 SQLITE_LIKE_DOESNT_MATCH_BLOBS
  SQLITE_OMIT_DEPRECATED SQLITE_OMIT_PROGRESS_CALLBACK SQLITE_OMIT_SHARED_CACHE SQLITE_OMIT_TCL_VARIABLE
  SQLITE_THREADSAFE=2 SQLITE_USE_URI=0 SQLITE_OMIT_LOAD_EXTENSION)
if(MSVC)
  target_compile_options(ostiarius_sqlite PRIVATE /w)
else()
  target_compile_options(ostiarius_sqlite PRIVATE -w)
  target_link_libraries(ostiarius_sqlite PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

# --- lapilli::sqlite (Lapilli の SQLite ラッパー、lib/lapilli/cpp/sqlite) ------------------------
# ラッパーは find_package(SQLite3) でシステムの SQLite を探す。Ostiarius は Node 版と同じ amalgamation を
# 使うので、find_package の redirect (CMake 3.24) で SQLite::SQLite3 を上の ostiarius_sqlite に向ける。
add_library(SQLite::SQLite3 ALIAS ostiarius_sqlite)
file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/sqlite3-config.cmake"
  "# Ostiarius native: SQLite::SQLite3 は ostiarius_sqlite (better-sqlite3 13.0.3 同梱の 3.53.4)\nset(SQLite3_VERSION 3.53.4)\n")
add_subdirectory("${OSTIARIUS_LAPILLI_DIR}/../cpp/sqlite" "${CMAKE_BINARY_DIR}/_deps/lapilli-sqlite-build")
lorica_harden_target(lapilli_sqlite)

# --- Portus (HTTP サーバー / クライアント、WebSocket クライアント) --------------------------------
# Portus の find_package(Lorica) は、上の OVERRIDE_FIND_PACKAGE で取り込み済みの Lorica に当たる。
# Portus のライブラリ本体は C++23、公開ヘッダは C++17 から読める。
set(PORTUS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(PORTUS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(PORTUS_WITH_POSTGRES OFF CACHE STRING "" FORCE)
FetchContent_Declare(portus
  GIT_REPOSITORY https://github.com/LUDIARS/Portus.git
  GIT_TAG 32659970a4f9f148aab6de10033bbf2ea40adcc7
  SOURCE_SUBDIR cpp)
FetchContent_MakeAvailable(portus)

# --- Celeritas (サービスどうしの接続) -----------------------------------------------------------
set(CELERITAS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(celeritas
  GIT_REPOSITORY https://github.com/LUDIARS/Celeritas.git
  GIT_TAG 5d125355e3b22c751a99a2fb29b551ed59417d58)
FetchContent_MakeAvailable(celeritas)
