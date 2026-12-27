// Domain: face-verification
#pragma once
// server/face/enrollment-session.ts の移植。職員立会いの顔登録の途中経過 (メモリ上だけ、10 分)。実行権を持って呼ぶ。
// 生徒本人の token は同意の記録にだけ使い、記録できた時点で捨てる。

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "http_security/nonce.hpp"

namespace ostiarius::face {

struct Enrollment {
    std::string student_user_id;
    std::string staff_user_id;
    std::optional<std::string> student_access_token;
    /** 生徒に示した同意の版。記録もこの版でする。 */
    std::string consent_policy_version;
    /** 同意を記録するまで nullopt。 */
    std::optional<std::string> consent_id;
    std::vector<std::vector<float>> embeddings;
    std::vector<double> qualities;

    /** 撮れた品質の平均。1 枚も無ければ 0。 */
    double average_quality() const;
};

class EnrollmentSessionStore {
public:
    explicit EnrollmentSessionStore(std::int64_t ttl_ms = 10 * 60'000, http_security::Clock now = http_security::system_now_ms)
        : ttl_ms_(ttl_ms), now_(std::move(now)) {}

    /** 登録の ID を返す。 */
    std::string start(const std::string& student_user_id, const std::string& staff_user_id, std::optional<std::string> student_access_token,
                      const std::string& consent_policy_version);
    /** 期限切れなら捨てて nullptr。次の変更まで有効。 */
    Enrollment* get(const std::string& id);
    bool consent(const std::string& id, const std::string& consent_id);
    /** 同意の記録後だけ 1 枚足す。特徴量として読めなければ false。 */
    bool add(const std::string& id, const std::optional<std::string>& encoded_embedding, double quality);
    void cancel(const std::string& id) { sessions_.erase(id); }
    /** 期限切れの特徴量と token をメモリから消す (定期的に呼ぶ)。 */
    void sweep();

private:
    struct Entry {
        Enrollment enrollment;
        std::int64_t expires_at = 0;
    };
    std::int64_t ttl_ms_;
    http_security::Clock now_;
    std::unordered_map<std::string, Entry> sessions_;
};

/** 6 枚以上の平均を長さ 1 に揃える。足りないか長さ 0 なら nullopt。 */
std::optional<std::vector<float>> average_embedding(const std::vector<std::vector<float>>& embeddings);

} // namespace ostiarius::face
