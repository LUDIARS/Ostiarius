// Domain: gateway-bootstrap
#pragma once
// 秘密鍵などを、所有者だけが読める形で書く。

#include <filesystem>
#include <string_view>
#include <system_error>

#include "lapilli/fs.hpp"

namespace ostiarius::config {

/** 中身を書く前に 0600 にする (Windows では属性がほぼ効かない。Node 版と同じ best-effort)。 */
inline void write_private_file(const std::filesystem::path& path, std::string_view text) {
    using std::filesystem::perms;
    lapilli::fs::write_file(path, {});
    std::error_code ignored;
    std::filesystem::permissions(path, perms::owner_read | perms::owner_write, ignored);
    lapilli::fs::write_file(path, text);
}

} // namespace ostiarius::config
