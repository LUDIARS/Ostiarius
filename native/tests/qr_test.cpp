// Domain: qr-encoding
// QR コードの符号化が Node 版 (qrcode npm) と同じ版・マスク・SVG になること (scripts/native/qr-fixtures.ts)。
// PNG の画素は `OSTIARIUS_QR_PNG_OUT` に書き、Node 側で復号して比べる (CI の Stage 4)。
#include <cstdio>
#include <string>

#include "config/env.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/test/check.hpp"
#include "qr/qr_code.hpp"

namespace {

namespace qr = ostiarius::qr;
using lapilli::Json;

Json answer(const std::string& text) {
    try {
        const auto code = qr::encode(text);
        return Json{{"version", code.version}, {"mask", code.mask}, {"svgSha256", lapilli::crypto::sha256_hex(qr::to_svg(code))}};
    } catch (const qr::QrError&) {
        return Json{{"error", true}};
    }
}

} // namespace

LAPILLI_TEST("QR codes match the qrcode package") {
    const auto path = ostiarius::config::process_env()("OSTIARIUS_QR_FIXTURE").value_or(std::string(OSTIARIUS_NATIVE_FIXTURES) + "/qr.json");
    const auto cases = lapilli::json::parse(lapilli::fs::read_file_or_throw(path, std::size_t{64} << 20));
    std::size_t bad = 0;
    for (const auto& entry : cases) {
        const auto text = entry.at("text").get<std::string>();
        const auto actual = answer(text);
        if (actual == entry.at("answer")) continue;
        ++bad;
        std::printf("# %s\n#   expected %s\n#   actual   %s\n", text.substr(0, 80).c_str(), entry.at("answer").dump().c_str(), actual.dump().c_str());
    }
    LAPILLI_CHECK(cases.size() > 100);
    LAPILLI_CHECK_EQ(bad, std::size_t{0});
}

LAPILLI_TEST("PNG has the expected frame") {
    const auto png = qr::to_png(qr::encode("WIFI:S:Venue;T:WPA;P:pass;;"));
    LAPILLI_CHECK(png.starts_with("\x89PNG\r\n\x1a\n"));
    LAPILLI_CHECK(png.find("IHDR") == 12);
    LAPILLI_CHECK(png.ends_with(std::string("IEND\xae\x42\x60\x82")));
    if (const auto out = ostiarius::config::process_env()("OSTIARIUS_QR_PNG_OUT")) lapilli::fs::write_file(*out, png);
}
