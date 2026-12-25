// Domain: native-runtime
#pragma once
// native/web/ の画面 (scripts/native/export-web.ts が Node 版の描画から書き出す)。定義は CMake が作る
// (cmake/OstiariusWebAssets.cmake)。`{{…}}` は配信時に置き換える目印。

#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

namespace ostiarius::server {

std::string_view web_kiosk_html();
std::string_view web_mobile_checkin_html();
std::string_view web_mobile_checkin_wifi_html();
std::string_view web_mobile_checkin_closed_html();
std::string_view web_mobile_checkin_form_html();
std::string_view web_mobile_checkin_script_html();

/** `{{name}}` を値に置き換える。値の中の目印は置き換えない。 */
std::string fill_template(std::string_view text, std::initializer_list<std::pair<std::string_view, std::string_view>> values);

} // namespace ostiarius::server
