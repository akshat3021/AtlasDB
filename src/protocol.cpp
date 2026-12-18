#include "atlasdb/protocol.hpp"

#include <stdexcept>
#include <utility>

namespace atlasdb::wire {
namespace {
void put_u32(std::string& out, std::uint32_t n) {
    for (int shift=24; shift>=0; shift-=8) out.push_back(static_cast<char>((n>>shift)&0xffu));
}
Code code(Status s) noexcept {
    switch (s) {
        case Status::ok: return Code::ok;
        case Status::not_found: return Code::not_found;
        case Status::invalid_request: return Code::invalid_request;
        case Status::limit_exceeded: return Code::limit_exceeded;
        case Status::io_error: return Code::io_error;
        case Status::internal_error: return Code::internal_error;
    }
    return Code::internal_error;
}
int arity(Command c) noexcept {
    switch (c) {
        case Command::get: case Command::erase: case Command::exists: case Command::ttl: return 1;
        case Command::set: case Command::expire: return 2;
        case Command::ping: case Command::stats: return 0;
    }
    return -1;
}
} // namespace
std::uint32_t read_length(std::string_view bytes) {
    if (bytes.size()!=4) throw std::invalid_argument("wire length requires four bytes");
    std::uint32_t n=0;
    for (char c:bytes) n=(n<<8)|static_cast<unsigned char>(c);
    return n;
}
bool decode_request(std::string_view payload, Request& out) {
    if (payload.size()<2 || payload.size()>max_payload) return false;
    const auto command=static_cast<Command>(static_cast<unsigned char>(payload[0]));
    const auto count=static_cast<unsigned char>(payload[1]);
    if (arity(command)!=count) return false;
    // Validate every length and the exact frame boundary before copying arguments.
    std::size_t pos=2;
    for (unsigned i=0;i<count;++i) {
        if (payload.size()-pos<4) return false;
        const auto n=read_length(payload.substr(pos,4)); pos+=4;
        if (n>payload.size()-pos) return false;
        pos+=n;
    }
    if (pos!=payload.size()) return false;
    Request result{command,{}};
    result.args.reserve(count);
    pos=2;
    for (unsigned i=0;i<count;++i) {
        const auto n=read_length(payload.substr(pos,4)); pos+=4;
        result.args.emplace_back(payload.substr(pos,n)); pos+=n;
    }
    out=std::move(result);
    return true;
}
std::string encode_response(const Response& r) {
    if (r.fields.size()>255 || static_cast<unsigned>(r.code)>static_cast<unsigned>(Code::server_busy))
        throw std::invalid_argument("invalid response");
    std::size_t size=2;
    for (const auto& field:r.fields) {
        if (max_payload-size<4 || field.size()>max_payload-size-4)
            throw std::length_error("response exceeds frame cap");
        size+=4+field.size();
    }
    std::string bytes;
    bytes.reserve(size+4);
    put_u32(bytes,static_cast<std::uint32_t>(size));
    bytes.push_back(static_cast<char>(r.code));
    bytes.push_back(static_cast<char>(r.fields.size()));
    for (const auto& field:r.fields) {
        put_u32(bytes,static_cast<std::uint32_t>(field.size()));
        bytes+=field;
    }
    return bytes;
}
Response dispatch(Engine& engine, const Request& request) {
    const auto& a=request.args;
    if (arity(request.command)<0 || a.size()!=static_cast<std::size_t>(arity(request.command)))
        return {Code::invalid_request,{}};
    switch (request.command) {
        case Command::get: {
            auto result=engine.get(a[0]);
            if (result.status==Status::ok) return {Code::ok,{std::move(result.value)}};
            return {code(result.status),{}};
        }
        case Command::set: return {code(engine.set(a[0],a[1])),{}};
        case Command::erase: return {code(engine.erase(a[0])),{}};
        case Command::exists: {
            const auto result=engine.exists(a[0]);
            return result.status==Status::ok ? Response{Code::ok,{result.exists?"1":"0"}} : Response{code(result.status),{}};
        }
        case Command::expire: {
            std::uint64_t seconds=0;
            if(!parse_ttl_seconds(a[1],seconds))return {Code::invalid_request,{}};
            return {code(engine.expire(a[0],seconds)),{}};
        }
        case Command::ttl: {
            auto r=engine.ttl(a[0]);
            return r.status==Status::ok ? Response{Code::ok,{std::to_string(r.seconds)}} : Response{code(r.status),{}};
        }
        case Command::ping:
            return engine.healthy() ? Response{Code::ok,{"PONG"}} : Response{Code::io_error,{}};
        case Command::stats: {
            const auto s=engine.stats();
            return {Code::ok,{"keys="+std::to_string(s.keys), "payload_bytes="+std::to_string(s.payload_bytes),
                "read_ops="+std::to_string(s.read_ops), "write_ops="+std::to_string(s.write_ops),
                std::string("persistent=")+(s.persistent?"1":"0"), "wal_bytes="+std::to_string(s.wal_bytes),
                "repaired_bytes="+std::to_string(s.repaired_bytes),
                std::string("durability=")+(s.persistent?(s.durability==Durability::sync?"sync":"buffered"):"none"),
                std::string("healthy=")+(s.healthy?"1":"0")}};
        }
    }
    return {Code::invalid_request,{}};
}
} // namespace atlasdb::wire
