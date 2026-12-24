// Domain: native-runtime
#pragma once
#include <string>
#include <string_view>

namespace ostiarius::server {

/** encodeURIComponent (入力は UTF-8)。 */
std::string encode_uri_component(std::string_view text);

} // namespace ostiarius::server
