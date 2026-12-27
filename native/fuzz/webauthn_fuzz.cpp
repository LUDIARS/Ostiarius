// Domain: checkin-verification
// WebAuthn の入力を読む所の fuzz の入口 (CBOR・authenticatorData・assertion 全体)。
//   cmake -S native -B build-fuzz -DOSTIARIUS_NATIVE_FUZZ=ON -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang
//   build-fuzz/ostiarius_native_fuzz_webauthn -max_total_time=60
// 決まった乱数で短く回す版を ctest (webauthn_fuzz_smoke) が常に走らせる。
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "lapilli/json.hpp"
#include "webauthn/assertion.hpp"
#include "webauthn/authenticator_data.hpp"
#include "webauthn/cbor.hpp"
#include "webauthn/cose.hpp"

namespace wa = ostiarius::webauthn;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): libFuzzer が渡すバイト列を char の列として読む (§C2.5)
    const std::string_view input(reinterpret_cast<const char*>(data + 1), size - 1);
    switch (data[0] % 4) {
    case 0:
        try {
            (void)wa::cbor::encode(wa::cbor::decode_first(input));
        } catch (const wa::cbor::CborError&) {
        }
        break;
    case 1:
        try {
            (void)wa::parse_authenticator_data(input);
        } catch (const wa::AuthenticatorDataError&) {
        }
        break;
    case 2:
        try {
            if (wa::verify_cose_signature(input, "data", "signature")) std::abort();
        } catch (const wa::CoseError&) {
        }
        break;
    default:
        if (const auto response = lapilli::json::try_parse(input)) {
            if (wa::verify_assertion(*response, {"c", "o", "r"}, {std::string("\xa0"), 0}).ok()) std::abort();
        }
    }
    return 0;
}
