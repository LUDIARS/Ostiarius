// Domain: native-runtime
#pragma once
// c.req.parseBody() (multipart/form-data) に当たる本文の読み取り。ファイルは要求の本文の中の範囲で返す (写さない)。

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "portus/http_multipart.hpp"
#include "server/message.hpp"

namespace ostiarius::server {

/** multipart を名乗る本文を読めない (Node 版は parseBody が throw して 500)。 */
class FormError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct FormFileView {
    std::string_view bytes;
    /** File.type (小文字)。 */
    std::string content_type;
};

/** request より長く使わない。同じ名前は後勝ち。 */
class FormView {
public:
    std::optional<std::string> field(const std::string& name) const;
    std::optional<FormFileView> file(const std::string& name) const;

private:
    friend FormView parse_form(const Request& request);
    std::string_view body_;
    portus::MultipartForm parts_;
};

/** multipart/form-data でなければ空。 */
FormView parse_form(const Request& request);

} // namespace ostiarius::server
