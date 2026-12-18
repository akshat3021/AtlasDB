#include "atlasdb/cli.hpp"

#include <istream>
#include <ostream>

namespace atlasdb {
namespace {
bool separator(char c) noexcept { return c == ' ' || c == '\t'; }
bool printable(char c) noexcept {
    const auto byte = static_cast<unsigned char>(c);
    return byte >= 0x20 && byte <= 0x7e;
}
char upper(char c) noexcept {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}
bool token(std::string_view line, std::size_t& pos, std::string& out, bool quoted_allowed) {
    if (line[pos] == '"') {
        if (!quoted_allowed) return false;
        ++pos;
        while (pos < line.size()) {
            char c = line[pos++];
            if (c == '"') return pos == line.size() || separator(line[pos]);
            if (c == '\\') {
                if (pos == line.size()) return false;
                c = line[pos++];
                if (c != '"' && c != '\\') return false;
            }
            if (!printable(c)) return false;
            out.push_back(c);
        }
        return false;
    }
    while (pos < line.size() && !separator(line[pos])) {
        const char c = line[pos++];
        if (!printable(c) || c == '"' || c == '\\') return false;
        out.push_back(c);
    }
    return true;
}

enum class LineStatus { ok, too_long, end, error };
LineStatus read_line(std::istream& input, std::string& line) {
    line.clear();
    bool overflow = false;
    char c = 0;
    while (input.get(c)) {
        if (c == '\n') {
            if (overflow) return LineStatus::too_long;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            return LineStatus::ok;
        }
        if (line.size() < max_cli_line_bytes) {
            line.push_back(c);
        } else {
            overflow = true; // Drain the rest without growing memory.
        }
    }
    if (input.bad() || !input.eof()) return LineStatus::error;
    if (overflow) return LineStatus::too_long;
    return line.empty() ? LineStatus::end : LineStatus::ok; // Last unterminated line.
}

void print_value(std::ostream& out, const std::string& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    out << "VALUE \"";
    for (const char c : value) {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (printable(c)) out << c;
        else {
            const auto byte = static_cast<unsigned char>(c);
            out << "\\x" << hex[byte >> 4] << hex[byte & 0x0f];
        }
    }
    out << "\"\n";
}
} // namespace

ParsedCommand parse_command(std::string_view line) {
    if (line.size() > max_cli_line_bytes) return {Command::too_long, {}};
    std::size_t pos = 0;
    while (pos < line.size() && separator(line[pos])) ++pos;
    if (pos == line.size()) return {Command::blank, {}};
    std::string name;
    if (!token(line, pos, name, false)) return {};
    for (char& c : name) c = upper(c);
    ParsedCommand result;
    std::size_t required = 0;
    if (name == "GET") { result.command = Command::get; required = 1; }
    else if (name == "SET") { result.command = Command::set; required = 2; }
    else if (name == "DELETE") { result.command = Command::erase; required = 1; }
    else if (name == "EXISTS") { result.command = Command::exists; required = 1; }
    else if (name == "EXPIRE") { result.command = Command::expire; required = 2; }
    else if (name == "TTL") { result.command = Command::ttl; required = 1; }
    else if (name == "PING") result.command = Command::ping;
    else if (name == "STATS") result.command = Command::stats;
    else if (name == "HELP") result.command = Command::help;
    else if (name == "QUIT" || name == "EXIT") result.command = Command::quit;
    else return {};

    for (std::size_t i = 0; i < required; ++i) {
        while (pos < line.size() && separator(line[pos])) ++pos;
        if (pos == line.size() || !token(line, pos, result.arguments[i], true)) return {};
    }
    while (pos < line.size() && separator(line[pos])) ++pos;
    if (pos != line.size()) return {};
    return result;
}

int run_cli(Engine& engine, std::istream& input, std::ostream& output, bool interactive) {
    if (interactive) output << (engine.stats().persistent
        ? "AtlasDB - persistent session.\n" : "AtlasDB - in-memory session (data is lost on exit).\n");
    std::string line;
    for (;;) {
        if (interactive) output << "atlasdb> " << std::flush;
        switch (read_line(input, line)) {
            case LineStatus::end: return output ? 0 : 1;
            case LineStatus::error: return 1;
            case LineStatus::too_long:
                output << "LIMIT_EXCEEDED\n";
                output.flush();
                if (!output) return 1;
                continue;
            case LineStatus::ok: break;
        }
        const auto parsed = parse_command(line);
        const auto& key = parsed.arguments[0];
        switch (parsed.command) {
            case Command::blank: break;
            case Command::invalid: output << "INVALID_REQUEST\n"; break;
            case Command::too_long: output << "LIMIT_EXCEEDED\n"; break;
            case Command::set:
                output << status_name(engine.set(key, parsed.arguments[1])) << '\n';
                break;
            case Command::get: {
                const auto result = engine.get(key);
                if (result.status == Status::ok) print_value(output, result.value);
                else output << status_name(result.status) << '\n';
                break;
            }
            case Command::erase: output << status_name(engine.erase(key)) << '\n'; break;
            case Command::exists: {
                const auto result = engine.exists(key);
                if (result.status == Status::ok) output << (result.exists ? "1" : "0") << '\n';
                else output << status_name(result.status) << '\n';
                break;
            }
            case Command::expire: {
                std::uint64_t seconds=0;
                output << status_name(parse_ttl_seconds(parsed.arguments[1],seconds)?engine.expire(key,seconds):Status::invalid_request) << '\n';
                break;
            }
            case Command::ttl: {
                auto r=engine.ttl(key);
                if(r.status==Status::ok) output << r.seconds << '\n';
                else output << status_name(r.status) << '\n';
                break;
            }
            case Command::ping: output << (engine.healthy() ? "PONG\n" : "IO_ERROR\n"); break;
            case Command::stats: {
                const auto s = engine.stats();
                output << "keys=" << s.keys << " payload_bytes=" << s.payload_bytes
                       << " read_ops=" << s.read_ops << " write_ops=" << s.write_ops;
                if (s.persistent) {
                    output << " wal_bytes=" << s.wal_bytes << " repaired_bytes=" << s.repaired_bytes
                           << " durability=" << (s.durability == Durability::sync ? "sync" : "buffered")
                           << " healthy=" << (s.healthy ? 1 : 0);
                }
                output << '\n';
                break;
            }
            case Command::help:
                output << "GET key | SET key value | DELETE key | EXISTS key | EXPIRE key seconds | TTL key | PING | STATS | QUIT\n";
                break;
            case Command::quit: return output ? 0 : 1;
        }
        output.flush(); // Acknowledgment is observable before waiting for another command.
        if (!output) return 1;
    }
}

} // namespace atlasdb
