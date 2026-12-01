#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

#include "core/protocol/gcp_envelope.hpp"

namespace gda {
namespace control {

enum class ConfirmDecision {
  accepted,
  declined,
  expired,
  digest_mismatch,
  nonce_mismatch,
  not_found,
  already_resolved,
};

struct ConfirmResult {
  ConfirmDecision decision = ConfirmDecision::not_found;
  gcp::Challenge challenge;
};

class ConfirmationService {
public:
  explicit ConfirmationService(std::int64_t default_ttl_ms = 60000);

  gcp::Challenge issue(const std::string &request_id, const gcp::Params &params,
                       std::int64_t issued_at_ms,
                       const std::string &nonce = std::string());

  std::size_t pending_count() const;
  bool has_pending(const std::string &request_id) const;
  const gcp::Challenge *find(const std::string &request_id) const;

  ConfirmResult accept(const std::string &request_id,
                       const gcp::Params &params, const std::string &nonce,
                       std::int64_t now_ms);
  ConfirmResult decline(const std::string &request_id,
                        std::int64_t now_ms = 0);

  std::size_t expire(std::int64_t now_ms);
  void clear();

  void set_default_ttl_ms(std::int64_t ttl_ms);
  std::int64_t default_ttl_ms() const;

  std::size_t prune_resolved(std::int64_t now_ms);
  std::size_t resolved_count() const;
  void set_resolved_ttl_ms(std::int64_t ttl_ms);
  std::int64_t resolved_ttl_ms() const;
  void set_resolved_capacity(std::size_t capacity);
  std::size_t resolved_capacity() const;

  std::string next_nonce();

private:
  struct ResolvedRecord {
    ConfirmDecision decision = ConfirmDecision::not_found;
    std::int64_t resolved_at_ms = 0;
  };

  bool resolved_fresh(const ResolvedRecord &record, std::int64_t now_ms) const;
  void remember_resolved(const std::string &request_id,
                         ConfirmDecision decision, std::int64_t now_ms,
                         std::int64_t issued_at_ms);

  std::int64_t default_ttl_ms_ = 60000;
  std::size_t nonce_counter_ = 0;
  std::map<std::string, gcp::Challenge> pending_;
  std::map<std::string, ResolvedRecord> resolved_;
  std::int64_t resolved_ttl_ms_ = 60000;
  std::size_t resolved_capacity_ = 4096;
};

} // namespace control
} // namespace gda
