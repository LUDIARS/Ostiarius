// Domain: native-runtime
#include <algorithm>

#include "server/web_assets.hpp"

namespace ostiarius::server {

std::string fill_template(std::string_view text, std::initializer_list<std::pair<std::string_view, std::string_view>> values) {
    std::string out;
    while (true) {
        const auto open = text.find("{{");
        const auto close = open == std::string_view::npos ? open : text.find("}}", open);
        if (close == std::string_view::npos) break;
        const auto name = text.substr(open + 2, close - open - 2);
        const auto value = std::find_if(values.begin(), values.end(), [&](const auto& item) { return item.first == name; });
        out += text.substr(0, open);
        out += value == values.end() ? text.substr(open, close + 2 - open) : value->second;
        text.remove_prefix(close + 2);
    }
    out += text;
    return out;
}

} // namespace ostiarius::server
