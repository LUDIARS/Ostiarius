// Domain: checkin-verification
// fuzz の入口 (native/fuzz/webauthn_fuzz.cpp) を、fixture の入力を崩したもので短く回す。落ちなければよい。
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/test/check.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

LAPILLI_TEST("mutated fixture inputs never crash the WebAuthn readers") {
    const auto fixture = lapilli::json::parse(lapilli::fs::read_file_or_throw(OSTIARIUS_NATIVE_FIXTURES "/webauthn.json", 4 << 20));
    std::vector<std::string> corpus;
    for (const auto& c : fixture.at("cbor")) corpus.push_back('\0' + *lapilli::crypto::from_hex(c.at("input").get<std::string>()));
    for (const auto& c : fixture.at("authenticatorData")) corpus.push_back('\1' + *lapilli::crypto::from_hex(c.at("input").get<std::string>()));
    for (const auto& c : fixture.at("assertions")) {
        corpus.push_back('\2' + *lapilli::crypto::base64_decode(c.at("input").at("publicKey").get<std::string>()));
        corpus.push_back('\3' + c.at("input").at("response").dump());
    }
    std::mt19937 random(20261224);
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(random() % n); };
    for (int round = 0; round < 100'000; ++round) {
        std::string input = corpus[pick(corpus.size())];
        for (std::size_t edits = pick(4); edits-- > 0 && input.size() > 1;) {
            const std::size_t at = 1 + pick(input.size() - 1);
            switch (pick(4)) {
            case 0: input[at] = static_cast<char>(random() & 0xff); break;
            case 1: input.erase(at, 1 + pick(4)); break;
            case 2: input.insert(at, 1 + pick(4), static_cast<char>(random() & 0xff)); break;
            default: input.resize(at); break;
            }
        }
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): libFuzzer の入口はバイト列で受け取る (§C2.5)
        LAPILLI_CHECK_EQ(LLVMFuzzerTestOneInput(reinterpret_cast<const std::uint8_t*>(input.data()), input.size()), 0);
    }
}
