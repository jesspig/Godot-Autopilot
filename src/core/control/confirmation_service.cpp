#include "core/control/confirmation_service.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

#include "core/control/control_types.hpp"
#include "core/protocol/gcp_envelope.hpp"

namespace gda {
namespace control {

ConfirmationService::ConfirmationService(std::int64_t default_ttl_ms)
    : default_ttl_ms_(default_ttl_ms) {}

std::string ConfirmationService::next_nonce() {
  ++nonce_counter_;
  return "nonce-" + std::to_string(nonce_counter_);
}

gcp::Challenge ConfirmationService::issue(const std::string &request_id,
                                          const gcp::Params &params,
                                          std::int64_t issued_at_ms,
                                          const std::string &nonce) {
  const gcp::Params normalized = normalize_params(params);
  const std::string resolved_nonce = nonce.empty() ? next_nonce() : nonce;
  const gcp::Challenge challenge =
      gcp::make_challenge(normalized, default_ttl_ms_, issued_at_ms,
                          resolved_nonce);
  pending_[request_id] = challenge;
  resolved_.erase(request_id);
  return challenge;
}

std::size_t ConfirmationService::pending_count() const {
  return pending_.size();
}

bool ConfirmationService::has_pending(const std::string &request_id) const {
  return pending_.find(request_id) != pending_.end();
}

const gcp::Challenge *ConfirmationService::find(
    const std::string &request_id) const {
  const std::map<std::string, gcp::Challenge>::const_iterator found =
      pending_.find(request_id);
  return found == pending_.end() ? nullptr : &found->second;
}

bool ConfirmationService::resolved_fresh(const ResolvedRecord &record,
                                         std::int64_t now_ms) const {
  return now_ms - record.resolved_at_ms < resolved_ttl_ms_;
}

void ConfirmationService::remember_resolved(const std::string &request_id,
                                            ConfirmDecision decision,
                                            std::int64_t now_ms,
                                            std::int64_t issued_at_ms) {
  const std::int64_t stamp = std::max(now_ms, issued_at_ms);
  resolved_[request_id] = ResolvedRecord{decision, stamp};
  while (resolved_.size() > resolved_capacity_) {
    std::map<std::string, ResolvedRecord>::iterator victim = resolved_.end();
    for (std::map<std::string, ResolvedRecord>::iterator it =
             resolved_.begin();
         it != resolved_.end(); ++it) {
      if (victim == resolved_.end() ||
          it->second.resolved_at_ms < victim->second.resolved_at_ms) {
        victim = it;
      }
    }
    if (victim == resolved_.end()) {
      break;
    }
    resolved_.erase(victim);
  }
}

ConfirmResult ConfirmationService::accept(const std::string &request_id,
                                          const gcp::Params &params,
                                          const std::string &nonce,
                                          std::int64_t now_ms) {
  ConfirmResult result;
  const std::map<std::string, gcp::Challenge>::iterator found =
      pending_.find(request_id);
  if (found == pending_.end()) {
    const std::map<std::string, ResolvedRecord>::iterator resolved =
        resolved_.find(request_id);
    if (resolved != resolved_.end()) {
      if (resolved_fresh(resolved->second, now_ms)) {
        result.decision = ConfirmDecision::already_resolved;
      } else {
        resolved_.erase(resolved);
      }
    }
    return result;
  }
  result.challenge = found->second;
  if (!gcp::challenge_fresh(found->second, now_ms)) {
    remember_resolved(request_id, ConfirmDecision::expired, now_ms,
                      found->second.issued_at_ms);
    pending_.erase(found);
    result.decision = ConfirmDecision::expired;
    return result;
  }
  if (nonce.empty() || nonce != found->second.nonce) {
    result.decision = ConfirmDecision::nonce_mismatch;
    return result;
  }
  if (!gcp::challenge_matches(found->second, normalize_params(params),
                              nonce)) {
    remember_resolved(request_id, ConfirmDecision::digest_mismatch, now_ms,
                      found->second.issued_at_ms);
    pending_.erase(found);
    result.decision = ConfirmDecision::digest_mismatch;
    return result;
  }
  remember_resolved(request_id, ConfirmDecision::accepted, now_ms,
                    found->second.issued_at_ms);
  pending_.erase(found);
  result.decision = ConfirmDecision::accepted;
  return result;
}

ConfirmResult ConfirmationService::decline(const std::string &request_id,
                                           std::int64_t now_ms) {
  ConfirmResult result;
  const std::map<std::string, gcp::Challenge>::iterator found =
      pending_.find(request_id);
  if (found == pending_.end()) {
    const std::map<std::string, ResolvedRecord>::iterator resolved =
        resolved_.find(request_id);
    if (resolved != resolved_.end()) {
      if (resolved_fresh(resolved->second, now_ms)) {
        result.decision = ConfirmDecision::already_resolved;
      } else {
        resolved_.erase(resolved);
      }
    }
    return result;
  }
  result.challenge = found->second;
  remember_resolved(request_id, ConfirmDecision::declined, now_ms,
                    found->second.issued_at_ms);
  pending_.erase(found);
  result.decision = ConfirmDecision::declined;
  return result;
}

std::size_t ConfirmationService::expire(std::int64_t now_ms) {
  std::size_t removed = 0;
  for (std::map<std::string, gcp::Challenge>::iterator it = pending_.begin();
       it != pending_.end();) {
    if (!gcp::challenge_fresh(it->second, now_ms)) {
      remember_resolved(it->first, ConfirmDecision::expired, now_ms,
                        it->second.issued_at_ms);
      it = pending_.erase(it);
      ++removed;
      continue;
    }
    ++it;
  }
  prune_resolved(now_ms);
  return removed;
}

std::size_t ConfirmationService::prune_resolved(std::int64_t now_ms) {
  std::size_t removed = 0;
  for (std::map<std::string, ResolvedRecord>::iterator it = resolved_.begin();
       it != resolved_.end();) {
    if (!resolved_fresh(it->second, now_ms)) {
      it = resolved_.erase(it);
      ++removed;
      continue;
    }
    ++it;
  }
  return removed;
}

std::size_t ConfirmationService::resolved_count() const {
  return resolved_.size();
}

void ConfirmationService::set_resolved_ttl_ms(std::int64_t ttl_ms) {
  resolved_ttl_ms_ = ttl_ms;
}

std::int64_t ConfirmationService::resolved_ttl_ms() const {
  return resolved_ttl_ms_;
}

void ConfirmationService::set_resolved_capacity(std::size_t capacity) {
  resolved_capacity_ = capacity;
}

std::size_t ConfirmationService::resolved_capacity() const {
  return resolved_capacity_;
}

void ConfirmationService::clear() {
  pending_.clear();
  resolved_.clear();
}

void ConfirmationService::set_default_ttl_ms(std::int64_t ttl_ms) {
  default_ttl_ms_ = ttl_ms;
}

std::int64_t ConfirmationService::default_ttl_ms() const {
  return default_ttl_ms_;
}

} // namespace control
} // namespace gda
