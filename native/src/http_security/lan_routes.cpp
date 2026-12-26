// Domain: lan-http-security
#include "http_security/lan_routes.hpp"

#include <initializer_list>

namespace ostiarius::http_security {

namespace {

// TS の正規表現を展開した表。'*' は 1 つの空でない segment ([^/]+)。
// prefix は /^\/x(?:\/|$)/ (x そのものか、x/ で始まるもの)。
struct Pattern {
    std::string_view glob;
    bool prefix = false;
};

bool glob_match(std::string_view glob, std::string_view path) {
    std::size_t g = 0;
    std::size_t p = 0;
    while (g < glob.size()) {
        if (glob[g] == '*') {
            const std::size_t start = p;
            while (p < path.size() && path[p] != '/') ++p;
            if (p == start) return false;
            ++g;
        } else {
            if (p >= path.size() || path[p] != glob[g]) return false;
            ++g;
            ++p;
        }
    }
    return p == path.size();
}

bool matches(std::initializer_list<Pattern> patterns, std::string_view path) {
    for (const auto& pattern : patterns) {
        if (pattern.prefix) {
            if (path.substr(0, pattern.glob.size()) != pattern.glob) continue;
            if (path.size() == pattern.glob.size() || path[pattern.glob.size()] == '/') return true;
        } else if (glob_match(pattern.glob, path)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool is_sensitive_route(std::string_view path) {
    return matches(
        {
            {"/api/auth/native/exchange"}, {"/api/auth/native/logout"},
            {"/kiosk/proximity", true},
            {"/identity/face/frame"}, {"/kiosk/identity/face/frame"},
            {"/kiosk/mfa/*/face/frame"},
            {"/identity/enroll", true}, {"/identity/face-photo", true}, {"/identity/review", true},
            {"/identity/staff", true}, {"/identity/admin", true},
            {"/checkin/mobile-login"}, {"/checkin/session"}, {"/checkin/cocoiru"}, {"/checkin/automatic"},
            {"/api/chains", true},
        },
        path);
}

bool requires_request_nonce(std::string_view method, std::string_view path) {
    return method == "POST" &&
           matches({{"/identity/session"}, {"/kiosk/identity/session"}, {"/checkin/mobile-login"}, {"/checkin/session"}}, path);
}

bool is_rate_limited_route(std::string_view method, std::string_view path) {
    return method == "POST" &&
           matches(
               {
                   {"/api/auth/native/exchange"},
                   {"/kiosk/proximity/*/begin"}, {"/kiosk/proximity/*/finish"},
                   {"/api/lan/nonce"},
                   {"/api/mfa/onsite/sessions"},
                   {"/api/venue-registration/sessions"},
                   {"/identity/session"}, {"/kiosk/identity/session"},
                   {"/identity/passkey/begin"}, {"/identity/passkey/finish"},
                   {"/kiosk/identity/passkey/begin"}, {"/kiosk/identity/passkey/finish"},
                   {"/identity/staff/begin"}, {"/identity/staff/finish"},
                   {"/identity/enroll/start"},
                   {"/kiosk/mfa/*/passkey/begin"}, {"/kiosk/mfa/*/passkey/finish"},
                   {"/checkin/begin"}, {"/checkin/finish"}, {"/checkin/mobile-login"}, {"/checkin/session"},
                   {"/checkin/cocoiru"}, {"/checkin/automatic"},
               },
               path);
}

} // namespace ostiarius::http_security
