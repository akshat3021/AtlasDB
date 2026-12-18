#include "atlasdb/protocol.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace atlasdb;
using namespace atlasdb::wire;
namespace {
void require(bool ok,const char* reason) { if (!ok) throw std::runtime_error(reason); }
void golden() {
    Request request{Command::ping,{}};
    const std::string payload("\x02\x02\x00\x00\x00\x01k\x00\x00\x00\x02\x00x",13);
    require(decode_request(payload,request),"SET vector");
    require(request.command==Command::set && request.args.size()==2 && request.args[0]=="k" &&
        request.args[1]==std::string("\0x",2),"binary decoded");
    const auto pong=encode_response({Code::ok,{"PONG"}});
    require(pong==std::string("\x00\x00\x00\x0a\x00\x01\x00\x00\x00\x04PONG",14),"PONG vector");
    require(encode_response({Code::not_found,{}})==std::string("\x00\x00\x00\x02\x01\x00",6),"miss vector");
    require(read_length(std::string("\x00\x10\x10\x00",4))==1052672,"big endian cap");
}
void malformed() {
    Request out{Command::ping,{"unchanged"}};
    const std::string valid("\x01\x01\x00\x00\x00\x01k",7);
    for (std::size_t cut=0;cut<valid.size();++cut)
        require(!decode_request(std::string_view(valid).substr(0,cut),out),"truncated request accepted");
    require(!decode_request(valid+"x",out),"trailing bytes");
    require(!decode_request(std::string("\x05\x01",2),out),"wrong count");
    require(!decode_request(std::string("\x07\x00",2),out),"reserved opcode");
    require(!decode_request(std::string("\xff\x00",2),out),"unknown opcode");
    require(!decode_request(std::string("\x01\x01\xff\xff\xff\xff",6),out),"length overflow");
    require(!decode_request(std::string(max_payload+1,'x'),out),"payload cap");
    require(out.command==Command::ping && out.args==std::vector<std::string>{"unchanged"},"out changed");
}
void boundaries() {
    Request r{Command::ping,{}};
    std::string payload=""; payload.push_back(1); payload.push_back(1);
    const auto n=max_payload-6;
    for (int shift=24;shift>=0;shift-=8) payload.push_back(static_cast<char>((n>>shift)&255));
    payload.append(n,'x');
    require(decode_request(payload,r) && r.args[0].size()==n,"exact frame cap");
    require(encode_response({Code::ok,{r.args[0]}}).size()==max_payload+4,"exact response cap");
    bool rejected=false;
    try { (void)encode_response({Code::ok,{r.args[0]+"x"}}); } catch (const std::length_error&) { rejected=true; }
    require(rejected,"oversize response");
}
void dispatcher() {
    Engine db;
    require(dispatch(db,{Command::get,{"missing"}}).code==Code::not_found,"miss");
    require(dispatch(db,{Command::set,{"k",""}}).code==Code::ok,"empty SET");
    const auto result=dispatch(db,{Command::get,{"k"}});
    require(result.code==Code::ok && result.fields==std::vector<std::string>{""},"empty GET");
    require(dispatch(db,{Command::exists,{"k"}}).fields==std::vector<std::string>{"1"},"exists");
    require(dispatch(db,{Command::erase,{"k"}}).code==Code::ok,"delete");
    require(dispatch(db,{Command::exists,{"k"}}).fields==std::vector<std::string>{"0"},"missing exists");
    require(dispatch(db,{Command::set,{}}).code==Code::invalid_request,"arity defense");
    require(dispatch(db,{Command::set,{"","v"}}).code==Code::invalid_request,"empty key");
    require(dispatch(db,{Command::set,{"k",std::string(1024*1024+1,'x')}}).code==Code::limit_exceeded,"size limit");
    const auto s=dispatch(db,{Command::stats,{}});
    require(s.code==Code::ok && s.fields==std::vector<std::string>{"keys=0","payload_bytes=0","read_ops=4","write_ops=4",
        "persistent=0","wal_bytes=0","repaired_bytes=0","durability=none","healthy=1"},"exact stats");
}
} // namespace
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    try {
        const std::string_view which(argv[1]);
        if (which=="golden") golden();
        else if (which=="malformed") malformed();
        else if (which=="boundaries") boundaries();
        else if (which=="dispatcher") dispatcher();
        else return 2;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
    return 0;
}
