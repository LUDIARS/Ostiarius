// Domain: native-runtime
#include "server/url_encode.hpp"

namespace ostiarius::server {

std::string encode_uri_component(std::string_view text) {
    constexpr std::string_view kKept = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.!~*'()";
    constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string out;
    for (const char ch : text) {
        if (kKept.find(ch) != std::string_view::npos) {
            out.push_back(ch);
            continue;
        }
        const auto c = static_cast<unsigned char>(ch);
        out.push_back('%');
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 15]);
    }
    return out;
}

} // namespace ostiarius::server
