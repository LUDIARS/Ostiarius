// Domain: native-runtime
#include "server/fetch.hpp"

#include <stdexcept>

namespace ostiarius::server {

Fetch make_fetch(Turn& turn, portus::FetchCancelFlag cancel) {
    return [&turn, cancel = std::move(cancel)](const std::string& url, const portus::FetchRequest& request) {
        portus::FetchRequest sent = request;
        sent.cancel = cancel;
        const Turn::Release release(turn);
        try {
            return portus::fetch(url, sent);
        } catch (const std::invalid_argument& error) {
            // 読めない URL・ヘッダに書けない値。Node 版の fetch も同じ種類の失敗 (TypeError) にする。
            throw portus::FetchError(error.what());
        }
    };
}

} // namespace ostiarius::server
