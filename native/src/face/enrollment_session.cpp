// Domain: face-verification
#include "face/enrollment_session.hpp"

#include <cmath>
#include <numeric>

#include "face/local_key.hpp"
#include "face/sidecar_client.hpp"
#include "portus/id.hpp"

namespace ostiarius::face {

namespace {
constexpr std::size_t kRequiredShots = 6;
}

double Enrollment::average_quality() const {
    if (qualities.empty()) return 0;
    return std::accumulate(qualities.begin(), qualities.end(), 0.0) / static_cast<double>(qualities.size());
}

std::string EnrollmentSessionStore::start(const std::string& student_user_id, const std::string& staff_user_id,
                                          std::optional<std::string> student_access_token, const std::string& consent_policy_version) {
    sweep();
    std::string id = portus::uuidv4();
    Entry entry;
    entry.enrollment.student_user_id = student_user_id;
    entry.enrollment.staff_user_id = staff_user_id;
    entry.enrollment.student_access_token = std::move(student_access_token);
    entry.enrollment.consent_policy_version = consent_policy_version;
    entry.expires_at = now_() + ttl_ms_;
    sessions_.insert_or_assign(id, std::move(entry));
    return id;
}

Enrollment* EnrollmentSessionStore::get(const std::string& id) {
    const auto it = sessions_.find(id);
    if (it == sessions_.end()) return nullptr;
    if (it->second.expires_at > now_()) return &it->second.enrollment;
    sessions_.erase(it);
    return nullptr;
}

bool EnrollmentSessionStore::consent(const std::string& id, const std::string& consent_id) {
    auto* enrollment = get(id);
    if (!enrollment || consent_id.empty()) return false;
    enrollment->consent_id = consent_id;
    enrollment->student_access_token.reset();
    return true;
}

bool EnrollmentSessionStore::add(const std::string& id, const std::optional<std::string>& encoded_embedding, double quality) {
    auto* enrollment = get(id);
    auto embedding = decode_face_embedding(encoded_embedding);
    if (!enrollment || !enrollment->consent_id || !embedding) return false;
    enrollment->embeddings.push_back(std::move(*embedding));
    enrollment->qualities.push_back(quality);
    return true;
}

void EnrollmentSessionStore::sweep() {
    const std::int64_t now = now_();
    std::erase_if(sessions_, [now](const auto& entry) { return entry.second.expires_at <= now; });
}

std::optional<std::vector<float>> average_embedding(const std::vector<std::vector<float>>& embeddings) {
    if (embeddings.size() < kRequiredShots) return std::nullopt;
    std::vector<float> sum(kTemplateDimension);
    // Float32Array への書き戻しと同じく、1 回ごとに float32 へ丸める。
    for (const auto& embedding : embeddings) {
        for (std::size_t i = 0; i < sum.size(); ++i) sum[i] = static_cast<float>(static_cast<double>(sum[i]) + static_cast<double>(embedding[i]));
    }
    double norm = 0;
    for (const float value : sum) norm += static_cast<double>(value) * static_cast<double>(value);
    if (norm == 0 || std::isnan(norm)) return std::nullopt;
    for (float& value : sum) value = static_cast<float>(static_cast<double>(value) / std::sqrt(norm));
    return sum;
}

} // namespace ostiarius::face
