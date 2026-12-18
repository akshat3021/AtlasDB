#include "atlasdb/engine.hpp"

#include <atomic>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

using atlasdb::Engine;
using atlasdb::Limits;
using atlasdb::Status;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void crud() {
    Engine db;
    require(db.get("absent").status == Status::not_found, "missing GET");
    require(db.erase("absent") == Status::not_found, "missing DELETE");
    require(!db.exists("absent").exists, "missing EXISTS");
    require(db.set("name", "Akshat") == Status::ok, "SET");
    require(db.get("name").value == "Akshat", "GET");
    require(db.exists("name").exists, "EXISTS");
    require(db.set("name", "new") == Status::ok, "overwrite");
    require(db.get("name").value == "new", "overwritten value");
    require(db.erase("name") == Status::ok, "DELETE");
    require(db.get("name").status == Status::not_found, "deleted key");
    require(db.stats().keys == 0 && db.stats().payload_bytes == 0, "empty accounting");
}
void binary() {
    Engine db;
    const std::string key{"a\0b", 3};
    const std::string value{"\0\xff\n", 3};
    require(db.set(key, value) == Status::ok, "binary SET");
    const auto stored = db.get(key);
    require(stored.status == Status::ok && stored.value == value, "binary round trip");
    require(db.get("a").status == Status::not_found, "NUL key not truncated");
    require(db.set("empty", "") == Status::ok, "empty value permitted");
    require(db.get("empty").status == Status::ok && db.get("empty").value.empty(), "empty vs absent");
}
void owned_results() {
    Engine db;
    require(db.set("k", "original") == Status::ok, "seed");
    const auto before = db.get("k");
    require(db.set("k", "changed") == Status::ok, "replace");
    require(db.erase("k") == Status::ok, "delete");
    require(before.status == Status::ok && before.value == "original", "owned value survives mutation");
}
void validation() {
    Engine db;
    require(db.set("", "v") == Status::invalid_request, "empty SET key");
    require(db.get("").status == Status::invalid_request, "empty GET key");
    require(db.erase("") == Status::invalid_request, "empty DELETE key");
    require(db.exists("").status == Status::invalid_request, "empty EXISTS key");
    const auto s = db.stats();
    require(s.keys == 0 && s.payload_bytes == 0 && s.read_ops == 2 && s.write_ops == 2, "attempt counters");
}
void size_limits() {
    Engine db(Limits{3, 4, 10, 100});
    require(db.set("abc", "1234") == Status::ok, "exact key/value size");
    require(db.set("abcd", "v") == Status::limit_exceeded, "oversize key");
    require(db.set("abc", "12345") == Status::limit_exceeded, "oversize value");
    require(db.get("abcd").status == Status::limit_exceeded, "oversize GET");
    require(db.exists("abcd").status == Status::limit_exceeded, "oversize EXISTS");
    require(db.erase("abcd") == Status::limit_exceeded, "oversize DELETE");
    require(db.get("abc").value == "1234", "rejected overwrite unchanged");
    require(db.stats().payload_bytes == 7, "size accounting");
}
void capacity() {
    Engine db(Limits{10, 10, 2, 8});
    require(db.set("a", "123") == Status::ok, "first");
    require(db.set("bc", "45") == Status::ok, "exact payload");
    require(db.set("a", "1234") == Status::limit_exceeded, "growth rejected");
    require(db.set("a", "") == Status::ok, "shrink at capacity");
    require(db.set("d", "") == Status::limit_exceeded, "key count cap");
    require(db.erase("bc") == Status::ok, "release capacity");
    require(db.set("d", "123456") == Status::ok, "reuse exact capacity");
    require(db.stats().payload_bytes == 8 && db.stats().keys == 2, "capacity accounting");
}
void overwrite_stats() {
    Engine db;
    require(db.set("abc", "def") == Status::ok, "seed");
    require(db.set("abc", "x") == Status::ok, "shrink");
    require(db.stats().payload_bytes == 4, "count key once");
    require(db.set("abc", "xyz123") == Status::ok, "grow");
    require(db.get("abc").status == Status::ok, "hit");
    require(db.get("missing").status == Status::not_found, "miss");
    require(db.exists("abc").exists, "exists");
    require(db.erase("absent") == Status::not_found, "missing deletion");
    const auto s = db.stats();
    require(s.keys == 1 && s.payload_bytes == 9 && s.read_ops == 3 && s.write_ops == 4, "exact stats");
    require(db.erase("abc") == Status::ok && db.stats().payload_bytes == 0, "release");
}
void zero_limits() {
    Engine no_keys(Limits{1, 1, 0, 10});
    require(no_keys.set("k", "") == Status::limit_exceeded, "zero key limit");
    Engine no_payload(Limits{1, 1, 1, 0});
    require(no_payload.set("k", "") == Status::limit_exceeded, "zero payload limit");
    Engine empty_only(Limits{1, 0, 1, 1});
    require(empty_only.set("k", "") == Status::ok, "empty-only allowance");
    require(empty_only.set("k", "v") == Status::limit_exceeded, "zero value limit");
}
void default_limits() {
    Engine db;
    const std::string key(1024, 'k');
    const std::string value(1024 * 1024, 'v');
    require(db.set(key, value) == Status::ok, "max default sizes");
    require(db.get(key).value == value, "max value round trip");
    require(db.set(key + "x", "") == Status::limit_exceeded, "default key boundary");
    require(db.set(key, value + "x") == Status::limit_exceeded, "default value boundary");
    require(db.get(key).value == value, "old value preserved");
}
void randomized() {
    Engine db(Limits{10, 10, 10, 50});
    std::unordered_map<std::string, std::string> reference;
    std::mt19937 rng(20261218);
    for (int i = 0; i < 3000; ++i) {
        const auto key = std::to_string(rng() % 20u);
        const std::string value(static_cast<std::size_t>(rng() % 11u), 'v');
        const auto op = rng() % 4u;
        auto it = reference.find(key);
        if (op == 0) {
            std::size_t candidate = key.size() + value.size();
            for (const auto& entry : reference)
                if (entry.first != key) candidate += entry.first.size() + entry.second.size();
            const bool allowed = candidate <= 50 && (it != reference.end() || reference.size() < 10);
            require(db.set(key, value) == (allowed ? Status::ok : Status::limit_exceeded), "model SET");
            if (allowed) reference[key] = value;
        } else if (op == 1) {
            const bool present = it != reference.end();
            require(db.erase(key) == (present ? Status::ok : Status::not_found), "model DELETE");
            if (present) reference.erase(it);
        } else if (op == 2) {
            const auto actual = db.get(key);
            require(actual.status == (it != reference.end() ? Status::ok : Status::not_found), "model GET");
            if (it != reference.end()) require(actual.value == it->second, "model value");
        } else {
            const auto result = db.exists(key);
            require(result.status == Status::ok && result.exists == (it != reference.end()), "model EXISTS");
        }
        std::size_t bytes = 0;
        for (const auto& entry : reference) bytes += entry.first.size() + entry.second.size();
        const auto s = db.stats();
        require(s.keys == reference.size() && s.payload_bytes == bytes, "model accounting");
    }
}
void concurrent() {
    Engine db;
    require(db.set("shared", std::string(256, 'a')) == Status::ok, "shared seed");
    std::atomic<bool> failed{false};
    std::vector<std::thread> threads;
    try {
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&, t] {
                try {
                    const auto key = "worker" + std::to_string(t);
                    const std::string value(256, static_cast<char>('a' + t));
                    for (int i = 0; i < 500; ++i) {
                        if (db.set(key, value) != Status::ok || db.set("shared", value) != Status::ok) failed = true;
                        const auto unique = db.get(key);
                        const auto shared = db.get("shared");
                        if (unique.status != Status::ok || unique.value != value ||
                            shared.status != Status::ok || shared.value.size() != 256 ||
                            shared.value.find_first_not_of(shared.value.front()) != std::string::npos ||
                            shared.value.front() < 'a' || shared.value.front() > 'd') failed = true;
                        if (!db.exists(key).exists || db.erase(key) != Status::ok ||
                            db.get(key).status != Status::not_found) failed = true;
                    }
                } catch (...) { failed = true; }
            });
        }
    } catch (...) {
        for (auto& thread : threads) thread.join();
        throw;
    }
    for (auto& thread : threads) thread.join();
    require(!failed.load(), "concurrent operations");
    const auto s = db.stats();
    require(s.keys == 1 && s.payload_bytes == 262, "concurrent deterministic final size");
    require(s.read_ops == 8000 && s.write_ops == 6001, "concurrent exact counters");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const std::string_view name(argv[1]);
        if (name == "crud") crud();
        else if (name == "binary") binary();
        else if (name == "owned_results") owned_results();
        else if (name == "validation") validation();
        else if (name == "size_limits") size_limits();
        else if (name == "capacity") capacity();
        else if (name == "overwrite_stats") overwrite_stats();
        else if (name == "zero_limits") zero_limits();
        else if (name == "default_limits") default_limits();
        else if (name == "randomized") randomized();
        else if (name == "concurrent") concurrent();
        else return 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
