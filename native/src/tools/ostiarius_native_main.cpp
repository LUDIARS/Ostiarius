// ostiarius-native: 段0の動作確認用。`version` で依存 (OpenSSL・SQLite・Lapilli) が
// リンクされ、動くことを JSON で示す。
#include <iostream>
#include <string>
#include <string_view>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <sqlite3.h>

#include "lapilli/json.hpp"

int main(int argc, char** argv) {
    const std::string_view command = argc > 1 ? argv[1] : "";
    if (command != "version") {
        std::cerr << "usage: ostiarius-native version\n";
        return 2;
    }
    EVP_PKEY* key = EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519");
    const bool ed25519 = key != nullptr;
    EVP_PKEY_free(key);
    lapilli::Json out = lapilli::Json::object();
    out["ostiarius_native"] = "0.1.0";
    out["openssl"] = OpenSSL_version(OPENSSL_VERSION_STRING);
    out["sqlite"] = sqlite3_libversion();
    out["ed25519"] = ed25519;
    std::cout << lapilli::json::stringify(out) << "\n";
    return ed25519 ? 0 : 1;
}
