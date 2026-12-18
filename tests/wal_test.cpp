#include "atlasdb/engine.hpp"
#include "atlasdb/wal_codec.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <atomic>
#include <vector>

namespace fs = std::filesystem;
using namespace atlasdb;
namespace {
void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}
template<typename F> void rejects(F&& fn) {
    bool rejected = false;
    try { fn(); } catch (const std::exception&) { rejected = true; }
    require(rejected, "expected rejection");
}
struct Temp {
    fs::path path;
    Temp() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int i=0; i<100; ++i) {
            const auto candidate = fs::temp_directory_path() / ("atlasdb-wal-" + std::to_string(stamp) + "-" + std::to_string(i));
            if (fs::create_directory(candidate)) { path = candidate; return; }
        }
        throw std::runtime_error("cannot create test directory");
    }
    ~Temp() { std::error_code ec; fs::remove_all(path, ec); }
};
fs::path file(const Temp& t) { return t.path / "atlas.wal"; }
void write(const Temp& t, std::string_view data) {
    std::ofstream out(file(t), std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    require(static_cast<bool>(out), "fixture write failed");
}
std::string read(const Temp& t) {
    std::ifstream in(file(t), std::ios::binary);
    require(static_cast<bool>(in), "fixture read failed");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
StorageOptions options(const Temp& t) { StorageOptions o; o.directory = t.path; return o; }
std::string hex(std::string_view bytes) {
    const char* digits = "0123456789abcdef";
    std::string s;
    for (char c : bytes) { const auto b = static_cast<unsigned char>(c); s += digits[b>>4]; s += digits[b&15]; }
    return s;
}
void recalc_crc(std::string& frame) {
    const auto offset = frame.size()-4;
    const auto crc = wal::crc32(std::string_view(frame).substr(0, offset));
    for (std::size_t i=0; i<4; ++i) frame[offset+i] = static_cast<char>((crc>>(8*i))&0xffu);
}
void golden() {
    require(hex(wal::header()) == "41544c415357414c0100000000000000", "header vector");
    require(wal::crc32("123456789") == 0xcbf43926u && wal::crc32("") == 0, "IEEE CRC vectors");
    const auto set = wal::encode(wal::Op::set, 1, "k", std::string_view("\0x",2));
    const auto del = wal::encode(wal::Op::erase, 2, "k", "");
    // Independently generated using Python struct.pack and zlib.crc32.
    require(hex(set) == "1c000000010100000000000000000000000000000001000000020000006b007840e0b9b5", "SET vector");
    require(hex(del) == "1a000000020200000000000000000000000000000001000000000000006b071b6878", "DELETE vector");
    const auto r = wal::decode(set,1);
    require(r.op == wal::Op::set && r.sequence == 1 && r.key == "k" && r.value == std::string("\0x",2), "decode binary");
    require(wal::decode(del,2).op == wal::Op::erase, "decode DELETE");
}
void codec_invalid() {
    const auto frame = wal::encode(wal::Op::set,1,"a","value");
    rejects([&] { (void)wal::decode(frame,2); });
    rejects([&] { (void)wal::encode(wal::Op::set,0,"a",""); });
    rejects([&] { (void)wal::encode(wal::Op::erase,1,"a","v"); });
    rejects([&] { (void)wal::encode(wal::Op::set,1,"",""); });
    rejects([&] { (void)wal::encode(wal::Op::set,1,std::string(1025,'a'),""); });
    rejects([&] { (void)wal::encode(wal::Op::set,1,"a",std::string(1024*1024+1,'v')); });
    const auto max = wal::encode(wal::Op::set,1,std::string(1024,'k'),std::string(1024*1024,'v'));
    require(wal::decode(max,1).value.size() == 1024*1024, "max record");
    for (std::size_t cut=1; cut<frame.size(); ++cut) {
        wal::validate_prefix(std::string_view(frame).substr(0,cut),1);
        rejects([&] { (void)wal::decode(std::string_view(frame).substr(0,cut),1); });
    }
    rejects([&] { (void)wal::decode(frame+"x",1); });
    for (std::size_t pos=4; pos<frame.size(); ++pos) {
        auto bad = frame; bad[pos] ^= 1; rejects([&] { (void)wal::decode(bad,1); });
    }
    for (const std::size_t pos : {4u,5u,13u,21u,25u}) {
        auto bad = frame; bad[pos] = static_cast<char>(0xff); recalc_crc(bad);
        rejects([&] { (void)wal::decode(bad,1); });
    }
}
void replay() {
    Temp t;
    const std::string key("a\0b",3), value("\0\xffv",3);
    {
        Engine db({}, options(t));
        require(db.set(key,value)==Status::ok, "binary set");
        require(db.set("empty","")==Status::ok, "empty set");
        require(db.set("x","old")==Status::ok && db.set("x","new")==Status::ok, "overwrite");
        require(db.set("gone","v")==Status::ok && db.erase("gone")==Status::ok, "delete");
        const auto bytes = db.stats().wal_bytes;
        require(db.erase("missing")==Status::not_found && db.set("","bad")==Status::invalid_request, "reject");
        require(db.stats().wal_bytes==bytes, "rejected commands not logged");
    }
    {
        Engine db({}, options(t));
        auto s=db.stats();
        require(s.keys==3 && s.payload_bytes==15 && s.read_ops==0 && s.write_ops==0 && s.repaired_bytes==0, "replay stats");
        require(db.get(key).value==value && db.get("empty").status==Status::ok && db.get("empty").value.empty(), "replay binary/empty");
        require(db.get("x").value=="new" && db.get("gone").status==Status::not_found, "replay order");
        require(db.erase("x")==Status::ok, "append after recovery");
    }
    Engine db({}, options(t));
    require(db.get("x").status==Status::not_found, "second reopen");
}
void truncation() {
    Temp t;
    const auto first = wal::header()+wal::encode(wal::Op::set,1,"a","old");
    for (const auto op : {wal::Op::set,wal::Op::erase}) {
        const auto tail = wal::encode(op,2,"a",op==wal::Op::set ? "new" : "");
        for (std::size_t cut=0; cut<tail.size(); ++cut) {
            write(t,first+tail.substr(0,cut));
            {
                Engine db({},options(t));
                require(db.stats().repaired_bytes==cut && db.stats().wal_bytes==first.size(),"repair boundary");
                require(db.get("a").value=="old","previous state retained");
                require(db.set("b","next")==Status::ok,"append after tail repair");
            }
            require(read(t)==first+wal::encode(wal::Op::set,2,"b","next"),"repair exact bytes and sequence");
            Engine reopened({},options(t));
            require(reopened.get("b").value=="next","reopen after repair");
        }
    }
}
void corruption() {
    Temp t;
    const auto h = wal::header();
    const auto first = wal::encode(wal::Op::set,1,"a","old");
    const auto second = wal::encode(wal::Op::set,2,"a","new");
    auto reject_unchanged = [&](const std::string& bytes) {
        write(t,bytes);
        rejects([&] { Engine db({},options(t)); });
        require(read(t)==bytes,"corrupt file was altered");
    };
    for (std::size_t i=0; i<h.size(); ++i) reject_unchanged(h.substr(0,i));
    auto bad_header=h; bad_header[8]=2; reject_unchanged(bad_header+first);
    bad_header=h; bad_header[12]=1; reject_unchanged(bad_header+first);
    bad_header=h; bad_header[0]='X'; reject_unchanged(bad_header+first);
    auto bad=first; bad.back()^=1; reject_unchanged(h+bad+second);
    bad=second; bad.back()^=1; reject_unchanged(h+first+bad);
    bad=second; bad[0]=0; bad[1]=0; bad[2]=0; bad[3]=0; reject_unchanged(h+first+bad);
    reject_unchanged(h+first+wal::encode(wal::Op::set,3,"a","new"));
    reject_unchanged(h+wal::encode(wal::Op::erase,1,"missing",""));
    bad=second.substr(0,5); bad[4]=99; reject_unchanged(h+first+bad);
    bad=second.substr(0,6); bad[5]=99; reject_unchanged(h+first+bad);
    bad=second.substr(0,second.size()-1); bad.back()^=1; reject_unchanged(h+first+bad);
    bad=second; bad[13]=1; recalc_crc(bad); reject_unchanged(h+first+bad);
}
void quota() {
    Temp t;
    auto o=options(t);
    const auto record=wal::encode(wal::Op::set,1,"k","v");
    o.max_wal_bytes=wal::header_size+record.size();
    {
        Engine db({},o);
        require(db.set("k","v")==Status::ok,"exact quota");
        require(db.set("k","x")==Status::limit_exceeded,"overwrite rejected at quota");
        require(db.set("n","x")==Status::limit_exceeded,"insert rejected at quota");
        require(db.erase("k")==Status::limit_exceeded,"delete rejected at quota");
        require(db.stats().keys==1 && db.stats().healthy && db.get("k").value=="v","unchanged healthy state");
    }
    require(read(t)==wal::header()+record,"no quota append");
    { Engine db({},o); require(db.get("k").value=="v","reopen at quota"); }
    --o.max_wal_bytes;
    rejects([&] { Engine db({},o); });
}
void replay_limits() {
    Temp t;
    { Engine db({},options(t)); require(db.set("a","value")==Status::ok,"seed"); }
    const auto before=read(t);
    rejects([&] { Engine db(Limits{1,1,10,100}, options(t)); });
    require(read(t)==before,"replay limit unchanged");
    Engine db({},options(t)); require(db.get("a").value=="value","reopen normal");
}
void lock() {
    Temp t;
    {
        Engine db({}, options(t));
        rejects([&] { Engine other({}, options(t)); });
        require(db.set("a","v")==Status::ok,"owner remains valid");
    }
    Engine db({},options(t)); require(db.get("a").value=="v","lock released");
}
void faults() {
    for (const auto fault : {StorageFaultPoint::after_length_write,StorageFaultPoint::before_sync}) {
        Temp t; auto o=options(t);
        bool armed=false;
        o.test_fault=[&](StorageFaultPoint p){ if (armed && p==fault) throw std::runtime_error("injected"); };
        {
            Engine db({},o);
            require(db.set("a","old")==Status::ok,"seed");
            auto bytes=db.stats().wal_bytes;
            armed=true;
            require(db.set("new","v")==Status::io_error,"injected write/sync failure");
            require(!db.stats().healthy && db.stats().keys==1 && db.stats().wal_bytes==bytes,"no publication");
            require(db.get("a").status==Status::io_error && db.exists("a").status==Status::io_error &&
                    db.erase("a")==Status::io_error && db.set("later","x")==Status::io_error,"fail closed");
        }
        Engine db({},options(t));
        require(db.get("a").value=="old" && db.get("later").status==Status::not_found,"recover safe prefix");
        if (fault==StorageFaultPoint::after_length_write)
            require(db.stats().repaired_bytes==4 && db.get("new").status==Status::not_found,"partial repair");
        else require(db.stats().repaired_bytes==0 && db.get("new").value=="v","complete uncertain append may recover");
    }
}
void mutation_faults() {
    for (bool deleting : {false,true}) {
        Temp t; auto o=options(t);
        bool armed=false;
        o.test_fault=[&](StorageFaultPoint p) {
            if (armed && p==StorageFaultPoint::after_length_write) throw std::runtime_error("injected");
        };
        {
            Engine db({},o);
            require(db.set("a","old")==Status::ok,"seed");
            armed=true;
            require((deleting ? db.erase("a") : db.set("a","new"))==Status::io_error,"mutation failure");
            const auto s=db.stats();
            require(!s.healthy && s.keys==1 && s.payload_bytes==4,"unpublished mutation");
        }
        Engine db({},options(t));
        require(db.get("a").value=="old" && db.stats().repaired_bytes==4,"failed mutation recovery");
    }
}
void buffered() {
    Temp t; auto o=options(t); o.durability=Durability::buffered;
    o.test_fault=[](StorageFaultPoint p) { if (p==StorageFaultPoint::before_sync) throw std::runtime_error("unexpected sync"); };
    { Engine db({},o); require(db.set("a","value")==Status::ok && db.stats().durability==Durability::buffered,"buffered append"); }
    Engine db({},options(t)); require(db.get("a").value=="value","buffered normal reopen");
}
void concurrent() {
    Temp t; auto o=options(t); o.durability=Durability::buffered;
    {
        Engine db({},o);
        std::vector<std::thread> workers;
        std::atomic<bool> failed{false};
        try {
            for (int i=0;i<4;++i) workers.emplace_back([&,i]{
                try {
                    for (int n=0;n<100;++n) {
                        auto k=std::to_string(i)+":"+std::to_string(n);
                        if (db.set(k,"v")!=Status::ok || db.get(k).value!="v") failed=true;
                        if (n%2==0 && db.erase(k)!=Status::ok) failed=true;
                    }
                } catch (...) { failed=true; }
            });
        } catch (...) { for (auto& t1:workers) t1.join(); throw; }
        for (auto& t1:workers) t1.join();
        require(!failed && db.stats().keys==200,"concurrent persistent operations");
    }
    Engine db({},options(t));
    for (int i=0;i<4;++i) for (int n=0;n<100;++n)
        require(db.exists(std::to_string(i)+":"+std::to_string(n)).exists==(n%2!=0),"concurrent replay");
    require(db.stats().keys==200,"recovered count");
}
} // namespace
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    try {
        const std::string_view name(argv[1]);
        if (name=="golden") golden();
        else if (name=="codec_invalid") codec_invalid();
        else if (name=="replay") replay();
        else if (name=="truncation") truncation();
        else if (name=="corruption") corruption();
        else if (name=="quota") quota();
        else if (name=="replay_limits") replay_limits();
        else if (name=="lock") lock();
        else if (name=="faults") faults();
        else if (name=="mutation_faults") mutation_faults();
        else if (name=="buffered") buffered();
        else if (name=="concurrent") concurrent();
        else return 2;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
    return 0;
}
