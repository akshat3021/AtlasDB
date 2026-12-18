#include "atlasdb/wal_codec.hpp"

#include <array>
#include <algorithm>
#include <stdexcept>

namespace atlasdb::wal {
namespace {
constexpr auto make_crc_table() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        auto c = i;
        for (int bit = 0; bit < 8; ++bit) c = (c >> 1) ^ ((c & 1u) ? 0xedb88320u : 0u);
        table[i] = c;
    }
    return table;
}
constexpr auto crc_table = make_crc_table();

void put(std::string& bytes, std::uint64_t value, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        bytes.push_back(static_cast<char>(value & 0xffu));
        value >>= 8;
    }
}
std::uint64_t read(std::string_view bytes, std::size_t offset, std::size_t count) {
    if (offset > bytes.size() || count > bytes.size() - offset) throw std::runtime_error("short integer");
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < count; ++i)
        value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[offset+i])) << (8*i);
    return value;
}
} // namespace

std::uint32_t crc32(std::string_view bytes) noexcept {
    std::uint32_t crc = 0xffffffffu;
    for (char c : bytes) crc = (crc >> 8) ^ crc_table[(crc ^ static_cast<unsigned char>(c)) & 0xffu];
    return crc ^ 0xffffffffu;
}
std::string header() {
    std::string bytes = "ATLASWAL";
    put(bytes, 1, 4);
    put(bytes, 0, 4);
    return bytes;
}
std::uint32_t read_u32(std::string_view bytes, std::size_t offset) {
    return static_cast<std::uint32_t>(read(bytes, offset, 4));
}
std::string encode_u64(std::uint64_t v) { std::string bytes; put(bytes,v,8); return bytes; }
std::uint64_t read_u64(std::string_view b,std::size_t i) { return read(b,i,8); }
bool valid_body_size(std::uint32_t size) noexcept {
    return size >= fixed_body_size + 1 && size <= max_body_size;
}
std::string encode(Op op, std::uint64_t sequence, std::string_view key, std::string_view value, std::uint64_t at_ms) {
    if (sequence == 0 || key.empty() || key.size() > max_key_size || value.size() > max_value_size ||
        (op != Op::set && op != Op::erase && op != Op::set_at && op != Op::erase_at && op != Op::expire) ||
        ((op == Op::erase || op == Op::erase_at) && !value.empty()) ||
        ((op == Op::set || op == Op::erase) ? at_ms != 0 : (at_ms == 0 || at_ms > max_timestamp)) ||
        (op == Op::expire && (value.size()!=8 || read_u64(value,0)<at_ms ||
                              read_u64(value,0)>max_timestamp ||
                              read_u64(value,0)-at_ms>max_ttl_seconds*1000)))
        throw std::invalid_argument("invalid WAL record");
    std::string bytes;
    const auto body = fixed_body_size + key.size() + value.size();
    bytes.reserve(body + 8);
    put(bytes, body, 4);
    put(bytes, static_cast<std::uint8_t>(op), 1);
    put(bytes, sequence, 8);
    put(bytes, at_ms, 8);
    put(bytes, key.size(), 4);
    put(bytes, value.size(), 4);
    bytes.append(key);
    bytes.append(value);
    put(bytes, crc32(bytes), 4);
    return bytes;
}
void validate_prefix(std::string_view bytes, std::uint64_t expected_sequence) {
    if (bytes.empty() || expected_sequence == 0) throw std::runtime_error("invalid sequence or empty frame");
    if (bytes.size() < 4) {
        // The available little-endian low bytes must extend to some permitted length.
        const auto low = read(bytes, 0, bytes.size());
        const auto step = std::uint64_t{1} << (8 * bytes.size());
        auto candidate = low;
        if (candidate < fixed_body_size + 1)
            candidate += ((fixed_body_size + 1 - candidate + step - 1) / step) * step;
        if (candidate > max_body_size) throw std::runtime_error("invalid partial length");
        return;
    }
    const auto body = read_u32(bytes, 0);
    if (!valid_body_size(body) || bytes.size() > static_cast<std::size_t>(body) + 8)
        throw std::runtime_error("invalid record length");
    if (bytes.size() < 5) return;
    const auto op = static_cast<unsigned char>(bytes[4]);
    if (op<1 || op>5) throw std::runtime_error("unknown opcode");
    const bool timed=op>=3, deletion=op==2 || op==4, expiry=op==5;
    // Check available sequence and expiry bytes even on incomplete frames.
    for (std::size_t i = 5; i < bytes.size() && i < 13; ++i) {
        if (static_cast<unsigned char>(bytes[i]) != ((expected_sequence >> (8*(i-5))) & 0xffu))
            throw std::runtime_error("noncontiguous sequence");
    }
    if (!timed) {
        for (std::size_t i=13; i<bytes.size() && i<21; ++i)
            if (bytes[i]!=0) throw std::runtime_error("nonzero legacy reserved field");
    } else if (bytes.size()>13) {
        const auto n=std::min<std::size_t>(8,bytes.size()-13);
        const auto low=read(bytes,13,n);
        if (low>max_timestamp || (n==8 && low==0)) throw std::runtime_error("invalid timestamp");
    }
    if (bytes.size() >= 25) {
        const auto key = read_u32(bytes, 21);
        if (key == 0 || key > max_key_size || key > body - fixed_body_size ||
            body - fixed_body_size - key > max_value_size ||
            (deletion && key != body - fixed_body_size) ||
            (expiry && body-fixed_body_size-key!=8))
            throw std::runtime_error("invalid key length");
        const auto expected_value = body - fixed_body_size - key;
        for (std::size_t i = 25; i < bytes.size() && i < 29; ++i)
            if (static_cast<unsigned char>(bytes[i]) != ((expected_value >> (8*(i-25))) & 0xffu))
                throw std::runtime_error("invalid value length");
    } else {
        // Partial key-size prefix: there must be a key length compatible with the body.
        const auto total = body - fixed_body_size;
        if (expiry && total<=8) throw std::runtime_error("impossible expiry payload");
        const auto lower = deletion ? total : expiry ? total-8 : (total > max_value_size ? total - max_value_size : 1u);
        const auto upper = std::min(max_key_size,expiry ? total-8 : total);
        if (lower > upper) throw std::runtime_error("impossible record payload");
        if (bytes.size() > 21) {
            const auto count = bytes.size() - 21;
            auto candidate = read(bytes, 21, count);
            const auto step = std::uint64_t{1} << (8 * count);
            if (candidate < lower) candidate += ((lower - candidate + step - 1) / step) * step;
            if (candidate > upper) throw std::runtime_error("invalid partial key length");
        }
    }
    const auto crc_offset = static_cast<std::size_t>(body) + 4;
    if (expiry && bytes.size()>=crc_offset) {
        const auto at=read_u64(bytes,13), deadline=read_u64(bytes,crc_offset-8);
        if (deadline<at || deadline>max_timestamp || deadline-at>max_ttl_seconds*1000)
            throw std::runtime_error("invalid expiry deadline");
    }
    if (bytes.size() > crc_offset) {
        const auto crc = crc32(bytes.substr(0, crc_offset));
        for (std::size_t i = crc_offset; i < bytes.size(); ++i)
            if (static_cast<unsigned char>(bytes[i]) != ((crc >> (8*(i-crc_offset))) & 0xffu))
                throw std::runtime_error("checksum mismatch");
    }
}
Record decode(std::string_view frame, std::uint64_t expected_sequence) {
    validate_prefix(frame, expected_sequence);
    if (frame.size() < 4 || frame.size() != static_cast<std::size_t>(read_u32(frame, 0)) + 8)
        throw std::runtime_error("incomplete frame");
    const auto key = read_u32(frame, 21);
    const auto value = read_u32(frame, 25);
    return {static_cast<Op>(static_cast<unsigned char>(frame[4])), expected_sequence,
            std::string(frame.substr(29, key)), std::string(frame.substr(29+key, value)), read_u64(frame,13)};
}
} // namespace atlasdb::wal
