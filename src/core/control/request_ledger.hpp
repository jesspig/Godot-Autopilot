#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace gda {
namespace control {

struct LedgerOwner {
  std::uint64_t connection_id = 0;
  std::string instance_id;
  std::int64_t generation = 0;

  bool operator<(const LedgerOwner &other) const {
    if (connection_id != other.connection_id) {
      return connection_id < other.connection_id;
    }
    if (instance_id != other.instance_id) {
      return instance_id < other.instance_id;
    }
    return generation < other.generation;
  }
};

struct LedgerSubscription {
  std::string id;
  LedgerOwner owner;
  std::string instance_id;
  std::string event_type;
  std::uint64_t cursor = 0;
  std::size_t delivered = 0;
  bool active = true;
};

class RequestLedger {
public:
  static constexpr std::size_t kRequestLimit = 4096;
  static constexpr std::size_t kSubscriptionLimit = 32;
  static constexpr std::int64_t kTtlMs = 300000;

  bool register_inflight(const LedgerOwner &owner,
                         const std::string &request_id,
                         std::int64_t now_ms) {
    if (request_id.empty()) {
      return false;
    }
    Partition &partition = partitions_[owner];
    prune(partition, now_ms);
    if (partition.inflight.size() >= kRequestLimit) {
      return false;
    }
    partition.inflight[request_id] = now_ms;
    return true;
  }

  bool complete(const LedgerOwner &owner, const std::string &request_id,
                std::int64_t now_ms) {
    if (request_id.empty()) {
      return false;
    }
    Partition &partition = partitions_[owner];
    partition.inflight.erase(request_id);
    prune(partition, now_ms);
    store_idempotent(partition, request_id, now_ms);
    return true;
  }

  void mark_written(const LedgerOwner &owner, const std::string &request_id,
                    std::int64_t now_ms) {
    if (request_id.empty()) {
      return;
    }
    Partition &partition = partitions_[owner];
    partition.inflight.erase(request_id);
    store_idempotent(partition, request_id, now_ms);
  }

  bool was_written(const LedgerOwner &owner, const std::string &request_id,
                   std::int64_t now_ms) const {
    const std::map<LedgerOwner, Partition>::const_iterator found =
        partitions_.find(owner);
    if (found == partitions_.end()) {
      return false;
    }
    const std::map<std::string, std::int64_t>::const_iterator record =
        found->second.idempotent.find(request_id);
    return record != found->second.idempotent.end() &&
           now_ms - record->second < kTtlMs;
  }

  bool was_written_any(const std::string &request_id,
                       std::int64_t now_ms) const {
    for (std::map<LedgerOwner, Partition>::const_iterator it =
             partitions_.begin();
         it != partitions_.end(); ++it) {
      if (was_written(it->first, request_id, now_ms)) {
        return true;
      }
    }
    return false;
  }

  std::int64_t record_error(const LedgerOwner &owner,
                            const std::string &request_id) {
    std::int64_t &counter = partitions_[owner].errors[request_id];
    ++counter;
    return counter;
  }

  std::int64_t consume_new_errors(const LedgerOwner &owner,
                                  const std::string &request_id) {
    Partition &partition = partitions_[owner];
    std::int64_t total = partition.errors[""];
    partition.errors[""] = 0;
    if (!request_id.empty()) {
      const std::map<std::string, std::int64_t>::iterator found =
          partition.errors.find(request_id);
      if (found != partition.errors.end()) {
        total += found->second;
        partition.errors.erase(found);
      }
    }
    return total;
  }

  void clear_errors(const LedgerOwner &owner) {
    const std::map<LedgerOwner, Partition>::iterator found =
        partitions_.find(owner);
    if (found != partitions_.end()) {
      found->second.errors.clear();
    }
  }

  bool subscribe(const LedgerOwner &owner,
                 const LedgerSubscription &subscription) {
    if (subscription.id.empty()) {
      return false;
    }
    Partition &partition = partitions_[owner];
    if (partition.subscriptions.size() >= kSubscriptionLimit) {
      return false;
    }
    partition.subscriptions[subscription.id] = subscription;
    return true;
  }

  bool unsubscribe(const std::string &id) {
    for (std::map<LedgerOwner, Partition>::iterator it = partitions_.begin();
         it != partitions_.end(); ++it) {
      const std::map<std::string, LedgerSubscription>::iterator found =
          it->second.subscriptions.find(id);
      if (found != it->second.subscriptions.end()) {
        it->second.subscriptions.erase(found);
        return true;
      }
    }
    return false;
  }

  LedgerSubscription *subscription(const std::string &id) {
    for (std::map<LedgerOwner, Partition>::iterator it = partitions_.begin();
         it != partitions_.end(); ++it) {
      const std::map<std::string, LedgerSubscription>::iterator found =
          it->second.subscriptions.find(id);
      if (found != it->second.subscriptions.end()) {
        return &found->second;
      }
    }
    return nullptr;
  }

  const LedgerSubscription *subscription(const std::string &id) const {
    for (std::map<LedgerOwner, Partition>::const_iterator it =
             partitions_.begin();
         it != partitions_.end(); ++it) {
      const std::map<std::string, LedgerSubscription>::const_iterator found =
          it->second.subscriptions.find(id);
      if (found != it->second.subscriptions.end()) {
        return &found->second;
      }
    }
    return nullptr;
  }

  std::size_t inflight_count(const LedgerOwner &owner) const {
    const std::map<LedgerOwner, Partition>::const_iterator found =
        partitions_.find(owner);
    return found == partitions_.end() ? 0 : found->second.inflight.size();
  }

  std::size_t subscription_count(const LedgerOwner &owner) const {
    const std::map<LedgerOwner, Partition>::const_iterator found =
        partitions_.find(owner);
    return found == partitions_.end() ? 0 : found->second.subscriptions.size();
  }

  std::size_t written_count_any() const {
    std::size_t total = 0;
    for (std::map<LedgerOwner, Partition>::const_iterator it =
             partitions_.begin();
         it != partitions_.end(); ++it) {
      total += it->second.idempotent.size();
    }
    return total;
  }

  std::size_t subscription_count_any() const {
    std::size_t total = 0;
    for (std::map<LedgerOwner, Partition>::const_iterator it =
             partitions_.begin();
         it != partitions_.end(); ++it) {
      total += it->second.subscriptions.size();
    }
    return total;
  }

  std::size_t partition_count() const { return partitions_.size(); }

  std::size_t close_connection(std::uint64_t connection_id) {
    std::size_t removed = 0;
    for (std::map<LedgerOwner, Partition>::iterator it = partitions_.begin();
         it != partitions_.end();) {
      if (it->first.connection_id != connection_id) {
        ++it;
        continue;
      }
      removed += it->second.subscriptions.size();
      it = partitions_.erase(it);
    }
    return removed;
  }

  void clear() { partitions_.clear(); }

private:
  struct Partition {
    std::map<std::string, std::int64_t> inflight;
    std::map<std::string, std::int64_t> idempotent;
    std::map<std::string, std::int64_t> errors;
    std::map<std::string, LedgerSubscription> subscriptions;
  };

  static void store_idempotent(Partition &partition,
                               const std::string &request_id,
                               std::int64_t now_ms) {
    partition.idempotent[request_id] = now_ms;
    while (partition.idempotent.size() > kRequestLimit) {
      partition.idempotent.erase(partition.idempotent.begin());
    }
  }

  static void prune(Partition &partition, std::int64_t now_ms) {
    for (std::map<std::string, std::int64_t>::iterator it =
             partition.inflight.begin();
         it != partition.inflight.end();) {
      if (now_ms - it->second >= kTtlMs) {
        it = partition.inflight.erase(it);
      } else {
        ++it;
      }
    }
    for (std::map<std::string, std::int64_t>::iterator it =
             partition.idempotent.begin();
         it != partition.idempotent.end();) {
      if (now_ms - it->second >= kTtlMs) {
        it = partition.idempotent.erase(it);
      } else {
        ++it;
      }
    }
  }

  std::map<LedgerOwner, Partition> partitions_;
};

} // namespace control
} // namespace gda
