// Domain: native-runtime
// @spec 段4で決めた Node 版との差
#include "server/form.hpp"

#include <limits>

#include "lapilli/text.hpp"

namespace ostiarius::server {

namespace {

/** 文字列の写しに使ってよい量。画像は写さないので、名前と短い欄だけ。 */
constexpr std::size_t kTextBudgetBytes = 1024 * 1024;
constexpr std::size_t kTextBudgetCount = 4096;

bool claims_multipart(const Request& request) {
    const auto type = request.header("content-type").value_or("");
    return lapilli::text::ascii_iequals(lapilli::text::js_trim(std::string_view(type).substr(0, type.find(';'))), "multipart/form-data");
}

} // namespace

std::optional<std::string> FormView::field(const std::string& name) const {
    const auto it = parts_.fields.find(name);
    return it == parts_.fields.end() ? std::nullopt : std::optional(it->second);
}

std::optional<FormFileView> FormView::file(const std::string& name) const {
    const auto it = parts_.files.find(name);
    if (it == parts_.files.end()) return std::nullopt;
    return FormFileView{body_.substr(it->second.offset, it->second.length), it->second.content_type};
}

FormView parse_form(const Request& request) {
    FormView out;
    if (!claims_multipart(request)) return out;
    // 本文全体の長さは経路ごとの上限で止めてある。ファイル 1 つの長さは経路のハンドラが見る。
    portus::MultipartLimits limits;
    limits.max_body_bytes = request.body.size();
    limits.max_file_bytes = request.body.size();
    lorica::input_budget budget({kTextBudgetBytes, kTextBudgetCount, kTextBudgetCount, 0});
    auto parsed = portus::parse_multipart_form_data(request.header("content-type").value_or(""), request.body, limits, budget);
    if (!parsed.ok()) throw FormError("multipart/form-data の本文を読めません");
    out.body_ = request.body;
    out.parts_ = std::move(parsed.form);
    return out;
}

} // namespace ostiarius::server
