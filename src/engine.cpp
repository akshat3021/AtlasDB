#include "atlasdb/engine.hpp"
#include "wal.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace atlasdb {
namespace {
void increment(std::uint64_t& n) noexcept { if(n!=std::numeric_limits<std::uint64_t>::max()) ++n; }
Status append_status(AppendResult r) noexcept {
    switch(r) {
        case AppendResult::ok:return Status::ok;
        case AppendResult::full:return Status::limit_exceeded;
        case AppendResult::allocation_failed:return Status::internal_error;
        case AppendResult::failed:return Status::io_error;
    }
    return Status::internal_error;
}
constexpr auto unlimited=std::numeric_limits<std::size_t>::max();
}
const char* status_name(Status s) noexcept {
    switch(s) {
        case Status::ok:return "OK";
        case Status::not_found:return "NOT_FOUND";
        case Status::invalid_request:return "INVALID_REQUEST";
        case Status::limit_exceeded:return "LIMIT_EXCEEDED";
        case Status::internal_error:return "INTERNAL_ERROR";
        case Status::io_error:return "IO_ERROR";
    }
    return "INTERNAL_ERROR";
}
bool parse_ttl_seconds(std::string_view text,std::uint64_t& seconds) noexcept {
    if (text.empty() || text.size()>20) return false;
    std::uint64_t v=0; const auto r=std::from_chars(text.data(),text.data()+text.size(),v);
    if(r.ec!=std::errc{} || r.ptr!=text.data()+text.size() || v>wal::max_ttl_seconds) return false;
    seconds=v; return true;
}
std::uint64_t unix_ms() noexcept {
    const auto t=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return t>0 ? static_cast<std::uint64_t>(t) : 1;
}
Engine::Engine(Limits limits,WallClock clock):limits_(limits),clock_(clock?std::move(clock):WallClock(unix_ms)) {}
Engine::~Engine()=default;
Engine::Engine(Limits limits,StorageOptions storage,WallClock clock):Engine(limits,std::move(clock)) {
    storage_directory_=storage.directory;
    if(limits.max_key_bytes>wal::max_key_size || limits.max_value_bytes>wal::max_value_size)
        throw StorageError("engine limits exceed WAL format");
    // Replay uses recorded time, not today's clock, until the complete history is validated.
    wal_=std::make_unique<Wal>(std::move(storage),[this](const wal::Record& r){replay(r);});
    (void)sweep(now_locked(),unlimited);
    expired_keys_=0;
}
Status Engine::validate_key(const std::string& key) const noexcept {
    if(key.empty()) return Status::invalid_request;
    return key.size()>limits_.max_key_bytes ? Status::limit_exceeded : Status::ok;
}
std::uint64_t Engine::now_locked() {
    // Clamp backward movement in a process, and to the last persisted time on reopen.
    last_now_=std::max(last_now_,std::clamp(clock_(),std::uint64_t{1},wal::max_timestamp));
    return last_now_;
}
void Engine::clear_expiry(Value& v) {
    if(v.expiry) { expiry_.erase(*v.expiry); v.expiry.reset(); }
}
void Engine::remove(Entries::iterator it) {
    payload_bytes_-=it->first.size()+it->second.bytes.size();
    clear_expiry(it->second); entries_.erase(it);
}
std::size_t Engine::sweep(std::uint64_t at,std::size_t budget) {
    std::size_t n=0;
    while(n<budget && !expiry_.empty() && expiry_.begin()->first<=at) {
        auto it=entries_.find(expiry_.begin()->second);
        remove(it); ++n; increment(expired_keys_);
    }
    return n;
}
Engine::Entries::iterator Engine::find_live(const std::string& key,std::uint64_t at) {
    auto it=entries_.find(key);
    if(it!=entries_.end() && it->second.expiry && (*it->second.expiry)->first<=at) {
        remove(it); increment(expired_keys_); return entries_.end();
    }
    return it;
}
Status Engine::set_locked(const std::string& key,const std::string& value,std::uint64_t at) {
    const auto validation=validate_key(key);
    if(validation!=Status::ok) return validation;
    if(value.size()>limits_.max_value_bytes) return Status::limit_exceeded;
    const auto it=find_live(key,at);
    const bool inserting=it==entries_.end();
    if(inserting && entries_.size()>=limits_.max_keys) return Status::limit_exceeded;
    const auto base=inserting?payload_bytes_:payload_bytes_-it->second.bytes.size();
    auto remaining=limits_.max_payload_bytes-base;
    const auto cost=inserting?key.size():std::size_t{0};
    if(cost>remaining || value.size()>remaining-cost) return Status::limit_exceeded;
    try {
        if(inserting) {
            auto staged=entries_.try_emplace(key,Value{value,{}}).first;
            if(wal_) {
                auto r=append_status(wal_->append(timed_?wal::Op::set_at:wal::Op::set,key,value,timed_?at:0));
                if(r!=Status::ok) {entries_.erase(staged);return r;}
            }
        } else {
            std::string replacement(value);
            if(wal_) {
                auto r=append_status(wal_->append(timed_?wal::Op::set_at:wal::Op::set,key,value,timed_?at:0));
                if(r!=Status::ok) return r;
            }
            it->second.bytes.swap(replacement); clear_expiry(it->second);
        }
    } catch(const std::bad_alloc&) {return Status::internal_error;}
      catch(const std::length_error&) {return Status::internal_error;}
    payload_bytes_=base+cost+value.size();return Status::ok;
}
Status Engine::erase_locked(const std::string& key,std::uint64_t at) {
    const auto v=validate_key(key); if(v!=Status::ok) return v;
    auto it=find_live(key,at);if(it==entries_.end()) return Status::not_found;
    if(wal_) {
        auto r=append_status(wal_->append(timed_?wal::Op::erase_at:wal::Op::erase,key,{},timed_?at:0));
        if(r!=Status::ok)return r;
    }
    remove(it);return Status::ok;
}
Status Engine::expire_locked(const std::string& key,std::uint64_t at,std::uint64_t deadline) {
    const auto v=validate_key(key);if(v!=Status::ok)return v;
    auto it=find_live(key,at);if(it==entries_.end())return Status::not_found;
    std::optional<ExpiryIndex::iterator> staged;
    try {
        const auto encoded=wal::encode_u64(deadline);
        if(deadline>at) staged=expiry_.emplace(deadline,key);
        if(wal_) {
            auto r=append_status(wal_->append(wal::Op::expire,key,encoded,at));
            if(r!=Status::ok){if(staged)expiry_.erase(*staged);return r;}
        }
    } catch(const std::bad_alloc&) {if(staged)expiry_.erase(*staged);return Status::internal_error;}
      catch(const std::length_error&) {if(staged)expiry_.erase(*staged);return Status::internal_error;}
    timed_=true;
    if(deadline==at){remove(it);increment(expired_keys_);}
    else {clear_expiry(it->second);it->second.expiry=staged;}
    return Status::ok;
}
void Engine::replay(const wal::Record& r) {
    if(r.at_ms) {
        if(r.at_ms<last_now_) throw StorageError("nonmonotonic mutation timestamp");
        last_now_=r.at_ms;timed_=true;
        (void)sweep(last_now_,unlimited);
    } else if(timed_) throw StorageError("legacy mutation after timed history");
    Status status=Status::internal_error;
    switch(r.op) {
        case wal::Op::set:case wal::Op::set_at:status=set_locked(r.key,r.value,last_now_);break;
        case wal::Op::erase:case wal::Op::erase_at:status=erase_locked(r.key,last_now_);break;
        case wal::Op::expire:status=expire_locked(r.key,r.at_ms,wal::read_u64(r.value,0));break;
    }
    if(status!=Status::ok) throw StorageError("replay rejected record: "+std::string(status_name(status)));
}
Status Engine::set(const std::string& key,const std::string& value) {
    const std::lock_guard<std::mutex> lock(mutex_);increment(write_ops_);
    if(wal_&&!wal_->healthy())return Status::io_error;
    const auto at=now_locked();(void)sweep(at,64);return set_locked(key,value,at);
}
GetResult Engine::get(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);increment(read_ops_);
    if(wal_&&!wal_->healthy())return {Status::io_error,{}};
    const auto v=validate_key(key);if(v!=Status::ok)return {v,{}};
    auto it=find_live(key,now_locked());if(it==entries_.end())return {Status::not_found,{}};
    try{return {Status::ok,it->second.bytes};}
    catch(const std::bad_alloc&){return {Status::internal_error,{}};}
    catch(const std::length_error&){return {Status::internal_error,{}};}
}
Status Engine::erase(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);increment(write_ops_);
    if(wal_&&!wal_->healthy())return Status::io_error;
    const auto at=now_locked();(void)sweep(at,64);return erase_locked(key,at);
}
ExistsResult Engine::exists(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);increment(read_ops_);
    if(wal_&&!wal_->healthy())return {Status::io_error,false};
    const auto v=validate_key(key);if(v!=Status::ok)return {v,false};
    return {Status::ok,find_live(key,now_locked())!=entries_.end()};
}
Status Engine::expire(const std::string& key,std::uint64_t seconds) {
    const std::lock_guard<std::mutex> lock(mutex_);increment(write_ops_);
    if(wal_&&!wal_->healthy())return Status::io_error;
    const auto at=now_locked();
    if(seconds>wal::max_ttl_seconds || seconds*1000>wal::max_timestamp-at)return Status::invalid_request;
    (void)sweep(at,64);return expire_locked(key,at,at+seconds*1000);
}
TtlResult Engine::ttl(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);increment(read_ops_);
    if(wal_&&!wal_->healthy())return {Status::io_error,0};
    const auto v=validate_key(key);if(v!=Status::ok)return {v,0};
    const auto at=now_locked();auto it=find_live(key,at);
    if(it==entries_.end())return {Status::not_found,0};
    if(!it->second.expiry)return {Status::ok,-1};
    return {Status::ok,static_cast<std::int64_t>(((*it->second.expiry)->first-at+999)/1000)};
}
std::size_t Engine::sweep_expired(std::size_t budget) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if(wal_&&!wal_->healthy())return 0;
    return sweep(now_locked(),budget);
}
bool Engine::healthy() const {
    const std::lock_guard<std::mutex> lock(mutex_);return !wal_||wal_->healthy();
}
Stats Engine::stats() {
    const std::lock_guard<std::mutex> lock(mutex_);
    if(!wal_||wal_->healthy())(void)sweep(now_locked(),unlimited);
    Stats result{entries_.size(),payload_bytes_,read_ops_,write_ops_};
    result.expiry_entries=expiry_.size();result.expired_keys=expired_keys_;
    if(wal_){result.persistent=true;result.healthy=wal_->healthy();result.wal_bytes=wal_->bytes();
        result.repaired_bytes=wal_->repaired_bytes();result.durability=wal_->durability();}
    return result;
}
sst::CheckpointInfo Engine::checkpoint(bool compact) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if(!wal_||!wal_->healthy())throw StorageError("checkpoint requires healthy persistent storage");
    (void)sweep(now_locked(),unlimited);
    sst::Snapshot snapshot;
    for(const auto& e:entries_)snapshot.emplace(e.first,sst::SnapshotValue{e.second.bytes,e.second.expiry?(*e.second.expiry)->first:0});
    return sst::publish(storage_directory_,snapshot,wal_->bytes(),compact);
}
sst::CheckpointLookup Engine::checkpoint_get(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if(!wal_||!wal_->healthy())throw StorageError("checkpoint lookup requires healthy persistent storage");
    return sst::lookup(storage_directory_,key,now_locked());
}
} // namespace atlasdb
