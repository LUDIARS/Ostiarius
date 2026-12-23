# native/web/ の画面を C++ のバイト列にして実行ファイルへ埋め込む (配置先のパスに依存させない)。
# 生成物: <build>/generated/server/web_assets.cpp (宣言は src/server/web_assets.hpp)。
# 使い方: ostiarius_embed_web(<target> <file>...)
function(ostiarius_embed_web target)
  set(body "// native/web/ から CMake が作る。手で直さない。\n#include \"server/web_assets.hpp\"\n\nnamespace ostiarius::server {\n\n")
  foreach(file IN LISTS ARGN)
    set(path "${CMAKE_CURRENT_SOURCE_DIR}/web/${file}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    string(REGEX REPLACE "[^a-z0-9]" "_" name "${file}")
    file(READ "${path}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(REGEX REPLACE "((0x..,){32})" "\\1\n    " bytes "${bytes}")
    string(APPEND body
      "std::string_view web_${name}() {\n    static constexpr unsigned char kBytes[] = {\n    ${bytes}\n    };\n"
      "    return {reinterpret_cast<const char*>(kBytes), sizeof kBytes};\n}\n\n")
  endforeach()
  string(APPEND body "} // namespace ostiarius::server\n")
  set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/server/web_assets.cpp")
  file(CONFIGURE OUTPUT "${output}" CONTENT "${body}" @ONLY)
  target_sources(${target} PRIVATE "${output}")
endfunction()
