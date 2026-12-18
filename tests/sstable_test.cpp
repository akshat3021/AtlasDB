#include "atlasdb/engine.hpp"
#include "atlasdb/sstable.hpp"
#include "atlasdb/wal_codec.hpp"

#include <chrono>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <random>
#include <thread>

namespace fs=std::filesystem;
using namespace atlasdb;
using namespace atlasdb::sst;
namespace {
void require(bool ok,const char* msg) { if (!ok) throw std::runtime_error(msg); }
template<class F> void rejects(F f) { bool caught=false; try { f(); } catch(const std::exception&) {caught=true;} require(caught,"expected rejection"); }
struct Temp {
    fs::path path;
    Temp() {
        auto name=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        for (int i=0;i<100;++i) {
            auto candidate=fs::temp_directory_path()/("atlas-sst-"+name+"-"+std::to_string(i));
            if (fs::create_directory(candidate)) {path=candidate; return;}
        }
        throw std::runtime_error("temp directory");
    }
    ~Temp(){std::error_code ec; fs::remove_all(path,ec);}
};
std::string bytes(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    require(static_cast<bool>(in),"read fixture");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
void fixture(const fs::path& path,std::string_view data) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(data.data(),static_cast<std::streamsize>(data.size())); out.close();
    require(static_cast<bool>(out),"fixture write");
}
std::string hex(std::string_view input) {
    std::string out; for (unsigned char c:input) {const char* digits="0123456789abcdef"; out+=digits[c>>4]; out+=digits[c&15];}
    return out;
}
StorageOptions options(const fs::path& path) { StorageOptions o; o.directory=path; return o;}
void golden() {
    Temp t; auto path=t.path/"test.sst";
    write_table(path,{{"k",std::string("\0x",2)},{"z",std::nullopt}});
    auto raw=bytes(path);
    require(hex(raw.substr(0,20))=="41544c41535353540100000002000000605598d2","table header vector");
    require(hex(raw.substr(20,36))=="1c000000010100000000000000000000000000000001000000020000006b007840e0b9b5","record vector");
    Table table(path);
    require(table.rows()==2 && table.index_entries()==1,"metadata");
    require(table.find("k")->value==std::string("\0x",2),"binary");
    require(table.find("z").has_value() && !table.find("z")->value,"tombstone");
    require(!table.find("missing"),"missing");
    auto empty=t.path/"empty.sst"; write_table(empty,{}); Table e(empty); require(!e.find("a"),"empty table");
}
void index() {
    Temp t; std::vector<Entry> rows;
    for (int i=0;i<256;++i) rows.push_back({std::string(1,static_cast<char>(i)),i%3==0?std::nullopt:std::optional<std::string>(i%2?"":"live")});
    auto path=t.path/"index.sst"; write_table(path,rows); Table table(path);
    require(table.rows()==256 && table.index_entries()==8,"index stride");
    for (const auto& e:rows) {
        auto hit=table.find(e.key); require(hit && hit->value==e.value,"indexed lookup");
        require(!table.find(e.key+"x"),"missing between anchors");
    }
    std::size_t n=0; table.visit([&](const Entry& e){require(e.key==rows[n].key,"ordered visit"); ++n;});
    require(n==rows.size(),"scan count");
    std::atomic<bool> good{true};
    auto read=[&]{for (const auto& e:rows) {auto r=table.find(e.key); if (!r || r->value!=e.value) good=false;}};
    std::thread a(read),b(read); a.join(); b.join(); require(good,"concurrent lookup");
}
void invalid() {
    Temp t; auto path=t.path/"bad.sst";
    write_table(path,{{"a",""},{"b",std::nullopt}});
    const auto good=bytes(path);
    for (std::size_t i=0;i<good.size();++i) {
        fixture(path,std::string_view(good).substr(0,i)); rejects([&]{Table table(path);});
    }
    for (std::size_t i=0;i<good.size();++i) {
        auto bad=good; bad[i]=static_cast<char>(bad[i]^1); fixture(path,bad); rejects([&]{Table table(path);});
    }
    fixture(path,good+"x"); rejects([&]{Table table(path);});
    // Valid record CRCs but duplicate keys.
    fixture(path,good.substr(0,20)+wal::encode(wal::Op::set,1,"a","")+wal::encode(wal::Op::erase,2,"a",""));
    rejects([&]{Table table(path);});
    fs::remove(path); rejects([&]{write_table(path,{{"z",""},{"a",""}});});
    fs::remove(path); rejects([&]{write_table(path,{{"",""}});});
}
void differential() {
    Temp t; Engine engine({},options(t.path));
    Snapshot expected;
    std::mt19937 rng(913);
    for (int epoch=0;epoch<12;++epoch) {
        for (int i=0;i<40;++i) {
            auto key=std::to_string(rng()%30);
            if (rng()%3==0) {
                const auto existed=expected.erase(key)>0;
                require(engine.erase(key)==(existed?Status::ok:Status::not_found),"erase");
            } else {
                auto v=std::to_string(rng());
                require(engine.set(key,v)==Status::ok,"set"); expected[key]=v;
            }
        }
        auto wal_before=engine.stats().wal_bytes;
        auto m=engine.checkpoint(epoch==6);
        require(m.generation==static_cast<unsigned>(epoch+1) && m.tables<=4,"generation");
        require(engine.stats().wal_bytes==wal_before,"WAL not modified");
        for (int i=0;i<32;++i) {
            auto key=std::to_string(i);
            auto hit=engine.checkpoint_get(key);
            auto it=expected.find(key);
            require(hit.info.generation==m.generation,"manifest");
            require(it==expected.end() ? !hit.value : hit.value==it->second.bytes,"differential lookup");
        }
    }
}
void tombstones() {
    Temp t; auto p=options(t.path);
    {
        Engine e({},p); require(e.set("gone","yes")==Status::ok && e.set("empty","")==Status::ok,"initial");
        require(e.checkpoint().tables==1,"base");
        require(e.erase("gone")==Status::ok,"erase");
        // Snapshot is deliberately stale until refreshed.
        require(e.checkpoint_get("gone").value=="yes","snapshot stability");
        require(e.checkpoint().tables==2,"delta");
        {Table d(t.path/"atlas-2.sst"); auto row=d.find("gone"); require(row && !row->value,"delta tombstone");}
        require(!e.checkpoint_get("gone").value && e.checkpoint_get("empty").value=="","lookup precedence");
        require(e.checkpoint(true).tables==1,"compact");
        require(!fs::exists(t.path/"atlas-1.sst") && !fs::exists(t.path/"atlas-2.sst"),"old cleanup");
        {Table c(t.path/"atlas-3.sst"); require(!c.find("gone") && c.rows()==1,"tombstone elimination");}
        require(e.set("gone","new")==Status::ok && e.checkpoint().tables==2,"resurrect");
        require(e.checkpoint_get("gone").value=="new","newest");
    }
    Engine reopened({},p); require(reopened.get("gone").value=="new","WAL reopen");
    require(reopened.checkpoint_get("gone").value=="new","checkpoint reopen");
}
void faults() {
    for (auto point:{Fault::table_ready,Fault::before_publish,Fault::after_publish}) {
        Temp t; Snapshot a{{"key","old"}},b{{"key","new"}};
        (void)publish(t.path,a,64,false);
        rejects([&]{(void)publish(t.path,b,128,true,[&](Fault f){if(f==point) throw StorageError("injected");});});
        auto r=lookup(t.path,"key",0);
        require(r.value==(point==Fault::after_publish?"new":"old"),"manifest atomicity");
        require(fs::exists(t.path/"atlas-1.sst"),"old retained during interruption");
        (void)publish(t.path,b,128,true);
        require(lookup(t.path,"key",0).value=="new","retry");
        require(!fs::exists(t.path/"atlas-1.sst"),"orphan cleanup after retry");
    }
}
void corrupt() {
    Temp t; auto p=options(t.path);
    {
        Engine e({},p); require(e.set("k","v")==Status::ok,"set"); (void)e.checkpoint();
        auto path=t.path/"atlas.manifest"; auto s=bytes(path); s[12]^=1; fixture(path,s);
        rejects([&]{(void)e.checkpoint_get("k");}); rejects([&]{(void)e.checkpoint();});
    }
    Engine e({},p); require(e.get("k").value=="v" && e.stats().healthy,"WAL unaffected");
}
}
int main(int argc,char** argv) {
    try {
        if (argc==4 && std::string_view(argv[1])=="abrupt") {
            const auto point=static_cast<Fault>(std::stoi(argv[3]));
            (void)publish(fs::u8path(argv[2]),{{"k","new"}},128,true,[&](Fault f){if(f==point) std::_Exit(71);});
            return 9;
        }
        if (argc==4 && std::string_view(argv[1])=="prepare") {
            (void)publish(fs::u8path(argv[2]),{{"k","old"}},64,false); return 0;
        }
        if (argc==4 && std::string_view(argv[1])=="inspect") {
            require(lookup(fs::u8path(argv[2]),"k",0).value==argv[3],"reopen after abrupt exit"); return 0;
        }
        if (argc!=2) return 2;
        const std::string name=argv[1];
        if(name=="golden") golden(); else if(name=="index") index(); else if(name=="invalid") invalid();
        else if(name=="differential") differential(); else if(name=="tombstones") tombstones();
        else if(name=="faults") faults(); else if(name=="corrupt") corrupt(); else return 2;
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n'; return 1;}
}
