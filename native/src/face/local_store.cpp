// Domain: face-verification
#include "face/local_store.hpp"

#include <cmath>
#include <unordered_map>

#include "lapilli/js_math.hpp"
#include "portus/text.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:58441a3e */
#include "../contracts/store_face_template.hpp" /* augur-inject:contract-predicate:d0b21c6d */
#include "../contracts/apply_face_revocations.hpp" /* augur-inject:contract-predicate:16dad655 */
#include "../contracts/build_face_roster.hpp" /* augur-inject:contract-predicate:287df9f3 */
#include "../contracts/store_face_photo.hpp" /* augur-inject:contract-predicate:c0ddc0cc */

namespace ostiarius::face {

std::int64_t store_face_template(store::Store& db, const LocalFaceKeys& keys, const StoreTemplateInput& input) { return ::augur::invoke_observed(::augur::ContractSpec{"C-2", "55a0ad2e", "src/face/local_store.cpp:10"}, ostiarius::contracts::store_face_template_checks, [&]() -> std::int64_t { /* augur-inject:contract-wrap:55a0ad2e */
    auto sealed = seal_face_template(keys, input.embedding);
    const std::int64_t version = input.version.value_or(db.now());
    db.upsert_face_template({input.userId, input.facilityId, std::move(sealed.sealed), sealed.keyId, input.modelId, input.quality,
                             version, input.state, input.consentId, input.enrolledBy, input.enrolledAt.value_or(db.now())});
    return version;
}, db, keys, input); /* augur-inject:contract-end:55a0ad2e */ }

std::optional<ReadFaceTemplate> read_face_template(store::Store& db, const LocalFaceKeys& keys, const std::string& user_id) {
    auto row = db.get_face_template(user_id);
    if (!row) return std::nullopt;
    try {
        auto embedding = open_face_template(keys, row->key_id, row->template_enc);
        return ReadFaceTemplate{std::move(*row), std::move(embedding)};
    } catch (const SealError&) {
        return std::nullopt;  // 鍵が入れ替わった / 行が壊れた。生体情報を露出させずに除外する
    }
}

bool activate_face_template(store::Store& db, const std::string& user_id) {
    return db.set_face_template_state(user_id, store::FaceTemplateState::active);
}

void store_face_photo(store::Store& db, const LocalFaceKeys& keys, const StorePhotoInput& input) { return ::augur::invoke_observed(::augur::ContractSpec{"C-5", "0ef5a86d", "src/face/local_store.cpp:33"}, ostiarius::contracts::store_face_photo_checks, [&]() -> void { /* augur-inject:contract-wrap:0ef5a86d */
    db.upsert_face_photo({input.userId, input.facilityId, seal_face_value(keys.photo_key(), input.bytes), keys.photo_key().keyId,
                          input.contentType, input.consentId, input.createdAt.value_or(db.now())});
}, db, keys, input); /* augur-inject:contract-end:0ef5a86d */ }

std::optional<StoredFacePhoto> read_face_photo(store::Store& db, const LocalFaceKeys& keys, const std::string& user_id) {
    auto row = db.get_face_photo(user_id);
    if (!row) return std::nullopt;
    try {
        return StoredFacePhoto{open_face_value(keys, row->key_id, row->photo_enc), row->content_type, row->created_at};
    } catch (const SealError&) {
        return std::nullopt;
    }
}

void store_face_consent_copy(store::Store& db, const store::FaceConsentCopyRecord& input) { db.upsert_face_consent_copy(input); }

store::FaceSubjectRowCounts delete_face_registration(store::Store& db, const std::string& user_id) {
    return db.purge_face_subject(user_id);
}

bool is_face_consent_usable(const std::optional<store::FaceConsentCopyRow>& consent, std::int64_t enrolled_at, std::int64_t now) {
    // consent?.revoked_at は 0 を偽とみなす (JavaScript の真偽)。
    if (consent && consent->revoked_at && *consent->revoked_at != 0) return false;
    const std::int64_t consented_at = consent ? consent->at : enrolled_at;
    return now - consented_at <= kFaceConsentMaxAgeMs;
}

FaceRoster build_face_roster(store::Store& db, const LocalFaceKeys& keys, const std::string& model_id, std::int64_t now) { return ::augur::invoke_observed(::augur::ContractSpec{"C-4", "b7f0fcd9", "src/face/local_store.cpp:61"}, ostiarius::contracts::build_face_roster_checks, [&]() -> FaceRoster { /* augur-inject:contract-wrap:b7f0fcd9 */
    FaceRoster roster;
    for (const auto& row : db.list_face_templates(store::FaceTemplateState::active)) {
        if (row.model_id != model_id) continue;
        if (!is_face_consent_usable(db.get_face_consent_copy(row.user_id), row.enrolled_at, now)) continue;
        try {
            auto embedding = open_face_template(keys, row.key_id, row.template_enc);
            roster.userIds.push_back(row.user_id);
            roster.embeddings.push_back(std::move(embedding));
        } catch (const SealError&) {
            // どの鍵でも開けない行は生体情報を露出させずに除外する
        }
    }
    return roster;
}, db, keys, model_id, now); /* augur-inject:contract-end:b7f0fcd9 */ }

double cosine_similarity(const std::vector<float>& left, const std::vector<float>& right) {
    double dot = 0;
    double left_norm = 0;
    double right_norm = 0;
    for (std::size_t i = 0; i < left.size(); ++i) {
        const double a = left[i];
        const double b = i < right.size() ? static_cast<double>(right[i]) : 0.0;
        dot += a * b;
        left_norm += a * a;
        right_norm += b * b;
    }
    return left_norm != 0 && right_norm != 0 ? dot / std::sqrt(left_norm * right_norm) : 0;
}

std::optional<FaceMatch> find_face_match(const std::vector<float>& embedding, const FaceRoster& roster) {
    std::optional<FaceMatch> best;
    for (std::size_t i = 0; i < roster.embeddings.size(); ++i) {
        if (i >= roster.userIds.size() || roster.userIds[i].empty()) continue;
        const double score = cosine_similarity(embedding, roster.embeddings[i]);
        if (!best) {
            best = FaceMatch{roster.userIds[i], score, -1};
        } else if (score > best->score) {
            best = FaceMatch{roster.userIds[i], score, best->score};
        } else if (score > best->runnerUp) {
            best->runnerUp = score;
        }
    }
    return best;
}

std::optional<std::string> ConsecutiveFaceVote::add(const std::optional<FaceMatch>& candidate, double threshold, double margin) {
    if (!candidate || candidate->score < threshold || candidate->score - candidate->runnerUp < margin) {
        reset();
        return std::nullopt;
    }
    count_ = user_id_ == candidate->userId ? count_ + 1 : 1;
    user_id_ = candidate->userId;
    return count_ >= 3 ? std::optional<std::string>(candidate->userId) : std::nullopt;
}

void ConsecutiveFaceVote::reset() {
    user_id_.reset();
    count_ = 0;
}

namespace {

/** Date が表せる端 (±8.64e15 ms)。 */
constexpr double kMaxTimeMs = 8.64e15;

std::string string_or(const lapilli::Json& value, const char* key, std::string_view fallback) {
    const auto it = value.find(key);
    return it != value.end() && it->is_string() ? it->get<std::string>() : std::string(fallback);
}

/** 無い・null なら nullptr。 */
const lapilli::Json* given(const lapilli::Json& value, const char* key) {
    const auto it = value.find(key);
    return it == value.end() || it->is_null() ? nullptr : &*it;
}

} // namespace

std::optional<std::int64_t> cernere_time(const lapilli::Json* value) {
    if (!value) return std::nullopt;
    if (value->is_string()) return portus::parse_iso8601_ms(value->get_ref<const std::string&>());
    if (!value->is_number()) return std::nullopt;
    const double ms = value->get<double>();
    if (!std::isfinite(ms) || std::abs(ms) > kMaxTimeMs) return std::nullopt;
    return static_cast<std::int64_t>(ms);
}

std::optional<FaceRevocation> to_face_revocation(const lapilli::Json& value, std::int64_t now) {
    if (!value.is_object()) return std::nullopt;
    const std::string user_id = string_or(value, "userId", "");
    if (user_id.empty()) return std::nullopt;
    return FaceRevocation{user_id, string_or(value, "facilityId", ""), string_or(value, "reason", "unspecified"),
                          cernere_time(given(value, "at")).value_or(now)};
}

std::optional<store::FaceConsentCopyRecord> to_face_consent(const lapilli::Json& value, std::int64_t now) {
    if (!value.is_object()) return std::nullopt;
    const std::string user_id = string_or(value, "userId", "");
    const std::string consent_id = string_or(value, "consentId", "");
    if (user_id.empty() || consent_id.empty()) return std::nullopt;
    std::optional<std::int64_t> revoked_at;
    if (const auto* revoked = given(value, "revokedAt")) revoked_at = cernere_time(revoked).value_or(now);
    return store::FaceConsentCopyRecord{user_id, consent_id, string_or(value, "policyVersion", "unknown"),
                                        cernere_time(given(value, "at")).value_or(now), revoked_at};
}

double revocation_since(store::Store& db, std::int64_t lookback_ms, std::int64_t now) {
    // Number(getSyncState(...) ?? '')
    const double stored = lapilli::js_math::js_to_number(db.get_sync_state(std::string(kRevocationSinceKey)).value_or(""));
    return stored > 0 && stored <= kMaxTimeMs ? stored : static_cast<double>(now - lookback_ms);
}

std::int64_t apply_face_revocations(store::Store& db, const std::vector<FaceRevocation>& revocations) { return ::augur::invoke_observed(::augur::ContractSpec{"C-3", "f396fa1a", "src/face/local_store.cpp:165"}, ostiarius::contracts::apply_face_revocations_checks, [&]() -> std::int64_t { /* augur-inject:contract-wrap:f396fa1a */
    std::int64_t applied = 0;
    for (const auto& revocation : revocations) {
        if (revocation.userId.empty()) continue;
        const auto removed = delete_face_registration(db, revocation.userId);
        if (removed.templates || removed.photos || removed.consents) applied += 1;
    }
    return applied;
}, db, revocations); /* augur-inject:contract-end:f396fa1a */ }

std::int64_t apply_face_consents(store::Store& db, const std::vector<store::FaceConsentCopyRecord>& consents) {
    std::vector<std::string> users;
    std::unordered_map<std::string, const store::FaceConsentCopyRecord*> valid;
    for (const auto& consent : consents) {
        const auto [entry, is_new] = valid.try_emplace(consent.userId, nullptr);
        if (is_new) users.push_back(consent.userId);
        if (consent.revokedAt && *consent.revokedAt != 0) continue;
        if (!entry->second || consent.at >= entry->second->at) entry->second = &consent;
    }
    for (const auto& user_id : users) {
        if (const auto* consent = valid.at(user_id)) {
            store_face_consent_copy(db, *consent);
        } else {
            delete_face_registration(db, user_id);
        }
    }
    return static_cast<std::int64_t>(consents.size());
}

} // namespace ostiarius::face
