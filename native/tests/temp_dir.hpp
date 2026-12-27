// Domain: native-runtime
#pragma once
#include <filesystem>
#include <system_error>

#include "lapilli/crypto.hpp"

namespace ostiarius::test {

/** 使い終わったら消える作業用のディレクトリ (Store は WAL を使うのでファイルが要る)。 */
struct TempDir {
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("ostiarius-test-" + lapilli::crypto::random_hex(8));
    TempDir() { std::filesystem::create_directories(path); }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

} // namespace ostiarius::test
