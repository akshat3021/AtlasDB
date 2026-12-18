#include "atlasdb/engine.hpp"
#include "wal.hpp"

#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace atlasdb {
namespace {
void increment(std::uint64_t& counter) noexcept {
    if (counter != std::numeric_limits<std::uint64_t>::max()) {
        ++counter;
    }
}
Status append_status(AppendResult result) noexcept {
    switch (result) {
        case AppendResult::ok: return Status::ok;
        case AppendResult::full: return Status::limit_exceeded;
        case AppendResult::allocation_failed: return Status::internal_error;
        case AppendResult::failed: return Status::io_error;
    }
    return Status::internal_error;
}
} // namespace

const char* status_name(Status status) noexcept {
    switch (status) {
        case Status::ok: return "OK";
        case Status::not_found: return "NOT_FOUND";
        case Status::invalid_request: return "INVALID_REQUEST";
        case Status::limit_exceeded: return "LIMIT_EXCEEDED";
        case Status::internal_error: return "INTERNAL_ERROR";
        case Status::io_error: return "IO_ERROR";
    }
    return "INTERNAL_ERROR";
}

Engine::Engine(Limits limits) : limits_(limits) {}
Engine::~Engine() = default;
Engine::Engine(Limits limits, StorageOptions storage) : limits_(limits), storage_directory_(storage.directory) {
    if (limits.max_key_bytes > wal::max_key_size || limits.max_value_bytes > wal::max_value_size)
        throw StorageError("engine limits exceed WAL v1 format");
    // WAL is attached only after full successful replay and any tail repair.
    wal_ = std::make_unique<Wal>(std::move(storage), [this](const wal::Record& record) {
        const auto result = record.op == wal::Op::set ? set(record.key, record.value) : erase(record.key);
        if (result != Status::ok) throw StorageError("replay rejected record: " + std::string(status_name(result)));
    });
    read_ops_ = 0;
    write_ops_ = 0;
}

Status Engine::validate_key(const std::string& key) const noexcept {
    if (key.empty()) return Status::invalid_request;
    if (key.size() > limits_.max_key_bytes) return Status::limit_exceeded;
    return Status::ok;
}

Status Engine::set(const std::string& key, const std::string& value) {
    const std::lock_guard<std::mutex> lock(mutex_);
    increment(write_ops_);
    if (wal_ && !wal_->healthy()) return Status::io_error;
    const auto validation = validate_key(key);
    if (validation != Status::ok) return validation;
    if (value.size() > limits_.max_value_bytes) return Status::limit_exceeded;

    const auto it = entries_.find(key);
    const bool inserting = it == entries_.end();
    if (inserting && entries_.size() >= limits_.max_keys) return Status::limit_exceeded;

    // Subtract the replaced value first. A new key consumes payload; an existing key does not.
    const auto base = inserting ? payload_bytes_ : payload_bytes_ - it->second.size();
    auto remaining = limits_.max_payload_bytes - base;
    const auto key_cost = inserting ? key.size() : std::size_t{0};
    if (key_cost > remaining) return Status::limit_exceeded;
    remaining -= key_cost;
    if (value.size() > remaining) return Status::limit_exceeded;

    try {
        if (inserting) {
            // Stage allocation under the mutex. No other operation can observe this
            // node until the WAL append succeeds and payload accounting commits.
            const auto staged = entries_.try_emplace(key, value).first;
            if (wal_) {
                const auto result = append_status(wal_->append(wal::Op::set, key, value));
                if (result != Status::ok) {
                    entries_.erase(staged);
                    return result;
                }
            }
        } else {
            std::string replacement(value);
            if (wal_) {
                const auto result = append_status(wal_->append(wal::Op::set, key, value));
                if (result != Status::ok) return result;
            }
            it->second.swap(replacement);
        }
    } catch (const std::bad_alloc&) {
        return Status::internal_error;
    } catch (const std::length_error&) {
        return Status::internal_error;
    }
    // Every term was bounded against remaining capacity before addition.
    payload_bytes_ = base + key_cost + value.size();
    return Status::ok;
}

GetResult Engine::get(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    increment(read_ops_);
    if (wal_ && !wal_->healthy()) return {Status::io_error, {}};
    const auto validation = validate_key(key);
    if (validation != Status::ok) return {validation, {}};
    const auto it = entries_.find(key);
    if (it == entries_.end()) return {Status::not_found, {}};
    try {
        return {Status::ok, it->second};
    } catch (const std::bad_alloc&) {
        return {Status::internal_error, {}};
    } catch (const std::length_error&) {
        return {Status::internal_error, {}};
    }
}

Status Engine::erase(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    increment(write_ops_);
    if (wal_ && !wal_->healthy()) return Status::io_error;
    const auto validation = validate_key(key);
    if (validation != Status::ok) return validation;
    const auto it = entries_.find(key);
    if (it == entries_.end()) return Status::not_found;
    if (wal_) {
        const auto result = append_status(wal_->append(wal::Op::erase, key, {}));
        if (result != Status::ok) return result;
    }
    payload_bytes_ -= it->first.size();
    payload_bytes_ -= it->second.size();
    entries_.erase(it);
    return Status::ok;
}

ExistsResult Engine::exists(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    increment(read_ops_);
    if (wal_ && !wal_->healthy()) return {Status::io_error, false};
    const auto validation = validate_key(key);
    if (validation != Status::ok) return {validation, false};
    return {Status::ok, entries_.find(key) != entries_.end()};
}

Stats Engine::stats() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    Stats result{entries_.size(), payload_bytes_, read_ops_, write_ops_};
    if (wal_) {
        result.persistent = true;
        result.healthy = wal_->healthy();
        result.wal_bytes = wal_->bytes();
        result.repaired_bytes = wal_->repaired_bytes();
        result.durability = wal_->durability();
    }
    return result;
}

sst::CheckpointInfo Engine::checkpoint(bool compact) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!wal_ || !wal_->healthy()) throw StorageError("checkpoint requires healthy persistent storage");
    sst::Snapshot snapshot(entries_.begin(),entries_.end());
    return sst::publish(storage_directory_,snapshot,wal_->bytes(),compact);
}

sst::CheckpointLookup Engine::checkpoint_get(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!wal_ || !wal_->healthy()) throw StorageError("checkpoint lookup requires healthy persistent storage");
    return sst::lookup(storage_directory_,key);
}

} // namespace atlasdb
