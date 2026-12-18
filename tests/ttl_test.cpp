#include "atlasdb/engine.hpp"
#include "atlasdb/cli.hpp"
#include "atlasdb/protocol.hpp"
#include "atlasdb/wal_codec.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <thread>
#include <vector>

using namespace atlasdb;
namespace fs=std::filesystem;
namespace {
void require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
template<class F> void rejects(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}require(rejected,"expected rejection");}
struct Temp {
    fs::path path;
    Temp(){
        auto n=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        for(int i=0;i<100;++i){auto p=fs::temp_directory_path()/("atlas-ttl-"+n+"-"+std::to_string(i));if(fs::create_directory(p)){path=p;return;}}
        throw std::runtime_error("temporary directory");
    }
    ~Temp(){std::error_code ec;fs::remove_all(path,ec);}
};
StorageOptions options(const Temp& t){StorageOptions o;o.directory=t.path;return o;}
void put(const fs::path& p,const std::string& b){std::ofstream f(p,std::ios::binary|std::ios::trunc);f.write(b.data(),static_cast<std::streamsize>(b.size()));f.close();require(static_cast<bool>(f),"fixture output");}
std::string raw(const fs::path& p){std::ifstream f(p,std::ios::binary);require(static_cast<bool>(f),"fixture input");return {std::istreambuf_iterator<char>(f),{}};}
std::string hex(std::string_view b){std::string out;for(unsigned char c:b){const char* h="0123456789abcdef";out+=h[c>>4];out+=h[c&15];}return out;}
void boundary(){
    std::uint64_t now=1000;Engine e({},[&]{return now;});
    require(e.ttl("a").status==Status::not_found,"missing");
    require(e.expire("a",1)==Status::not_found,"missing expire");
    require(e.set("a","")==Status::ok && e.ttl("a").seconds==-1,"permanent");
    require(e.expire("a",2)==Status::ok && e.ttl("a").seconds==2,"expiry");
    now=2001;require(e.ttl("a").seconds==1 && e.get("a").status==Status::ok,"round up");
    now=2999;require(e.ttl("a").seconds==1,"last millisecond");
    now=3000;require(e.ttl("a").status==Status::not_found && !e.exists("a").exists && e.erase("a")==Status::not_found,"exact boundary");
    require(e.stats().keys==0 && e.stats().payload_bytes==0,"expired accounting");
    now=2000;require(e.get("a").status==Status::not_found,"clock backwards in process");
    require(e.set("b","x")==Status::ok && e.expire("b",0)==Status::ok && e.get("b").status==Status::not_found,"zero immediate");
    require(e.set("b","x")==Status::ok && e.expire("b",wal::max_ttl_seconds+1)==Status::invalid_request && e.ttl("b").seconds==-1,"upper bound");
    now=wal::max_timestamp-500;
    require(e.expire("b",1)==Status::invalid_request,"timestamp overflow");
}
void overwrite(){
    std::uint64_t now=1000;Engine e({},[&]{return now;});
    require(e.set("a","old")==Status::ok && e.expire("a",1)==Status::ok,"initial");
    for(int i=0;i<1000;++i) require(e.expire("a",2)==Status::ok,"refresh");
    require(e.stats().expiry_entries==1,"no obsolete index growth");
    now=2000;require(e.get("a").value=="old","old deadline not applied");
    require(e.set("a","new")==Status::ok && e.ttl("a").seconds==-1 && e.stats().expiry_entries==0,"SET clears TTL");
    require(e.expire("a",1)==Status::ok && e.erase("a")==Status::ok && e.stats().expiry_entries==0,"DELETE clears index");
    require(e.set("a","recreated")==Status::ok,"recreate");
    now=10000;require(e.get("a").value=="recreated","no stale timer");
}
void bounded(){
    std::uint64_t now=1000;Limits l;l.max_keys=150;Engine e(l,[&]{return now;});
    for(int i=0;i<150;++i){auto k=std::to_string(i);require(e.set(k,"v")==Status::ok && e.expire(k,1)==Status::ok,"fill");}
    require(e.set("other","v")==Status::limit_exceeded,"capacity");
    now=2000;require(e.sweep_expired(17)==17 && e.sweep_expired(0)==0,"bounded sweep");
    require(e.get("149").status==Status::not_found,"targeted lazy expiry");
    require(e.set("other","v")==Status::ok,"reclaimed capacity");
    auto s=e.stats();require(s.keys==1 && s.expiry_entries==0 && s.expired_keys==150 && s.payload_bytes==6,"accurate live stats");
}
void replay(){
    Temp t;std::uint64_t now=1000;Limits l;l.max_keys=1;auto o=options(t);
    {
        Engine e(l,o,[&]{return now;});
        require(e.set("a","v")==Status::ok && e.expire("a",1)==Status::ok,"legacy set then expiry");
        now=2000;require(e.set("b","v")==Status::ok && e.expire("b",4)==Status::ok,"reclaim capacity");
    }
    now=3000;
    {
        Engine e(l,o,[&]{return now;});require(e.get("a").status==Status::not_found && e.ttl("b").seconds==3,"timed replay");
        require(e.set("b","new")==Status::ok && e.ttl("b").seconds==-1,"persistent overwrite");
    }
    now=100000;
    {
        Engine e(l,o,[&]{return now;});require(e.get("b").value=="new","overwrite survives");
        require(e.expire("b",1)==Status::ok,"expire at restart");
    }
    now=101000;
    {Engine e(l,o,[&]{return now;});require(e.get("b").status==Status::not_found && e.stats().keys==0,"downtime expiry");}
    // A persisted high-water mark also prevents clock rollback below earlier mutation.
    now=500;
    {Engine e(l,o,[&]{return now;});require(e.ttl("b").seconds==1,"rollback only to persisted time, not read-only observation");}
}
void codec(){
    auto first=wal::encode(wal::Op::set,1,"k","v");
    auto frame=wal::encode(wal::Op::expire,2,"k",wal::encode_u64(2000),1000);
    require(hex(frame)=="22000000050200000000000000e80300000000000001000000080000006bd0070000000000006923f621","independent vector");
    auto r=wal::decode(frame,2);require(r.op==wal::Op::expire && r.at_ms==1000 && wal::read_u64(r.value,0)==2000,"decode");
    Temp t;const auto prefix=wal::header()+first;std::uint64_t now=1000;
    for(std::size_t n=1;n<frame.size();++n){
        put(t.path/"atlas.wal",prefix+frame.substr(0,n));
        {Engine e({},options(t),[&]{return now;});require(e.stats().repaired_bytes==n && e.ttl("k").seconds==-1,"timed truncation");}
        require(raw(t.path/"atlas.wal")==prefix,"exact repair");
    }
    auto bad=frame;bad.back()^=1;
    put(t.path/"atlas.wal",prefix+bad);rejects([&]{Engine e({},options(t),[&]{return now;});});
    require(raw(t.path/"atlas.wal")==prefix+bad,"corrupt not altered");
    rejects([&]{(void)wal::encode(wal::Op::expire,2,"k",wal::encode_u64(999),1000);});
    rejects([&]{(void)wal::encode(wal::Op::set_at,2,"k","v",0);});
    put(t.path/"atlas.wal",prefix+frame+wal::encode(wal::Op::set_at,3,"k","v",999));
    rejects([&]{Engine e({},options(t),[&]{return now;});});
    put(t.path/"atlas.wal",prefix+frame+wal::encode(wal::Op::set,3,"k","v"));
    rejects([&]{Engine e({},options(t),[&]{return now;});});
}
void faults(){
    for(auto point:{StorageFaultPoint::after_length_write,StorageFaultPoint::before_sync}){
        Temp t;std::uint64_t now=1000;bool fail=false;
        auto o=options(t);o.test_fault=[&](StorageFaultPoint p){if(fail&&p==point)throw StorageError("injected");};
        {
            Engine e({},o,[&]{return now;});require(e.set("a","v")==Status::ok,"seed");
            fail=true;require(e.expire("a",5)==Status::io_error && e.ttl("a").status==Status::io_error,"poison");
            require(e.stats().expiry_entries==0,"not published");
        }
        fail=false;
        {Engine e({},o,[&]{return now;});require(e.ttl("a").seconds==(point==StorageFaultPoint::before_sync?5:-1),"uncertain complete vs partial");}
    }
    Temp t;std::uint64_t now=1000;auto o=options(t);
    o.max_wal_bytes=wal::header_size+wal::encode(wal::Op::set,1,"a","v").size()+wal::encode(wal::Op::expire,2,"a",wal::encode_u64(2000),1000).size();
    Engine e({},o,[&]{return now;});
    require(e.set("a","v")==Status::ok && e.expire("a",1)==Status::ok,"fill WAL");
    require(e.expire("a",2)==Status::limit_exceeded && e.ttl("a").seconds==1 && e.stats().expiry_entries==1,"quota rollback");
    now=2000;require(e.sweep_expired()==1 && e.stats().keys==0 && e.stats().healthy,"expiry needs no WAL bytes");
    require(e.set("b","v")==Status::limit_exceeded,"WAL quota unchanged");
}
void checkpoint(){
    Temp t;std::uint64_t now=1000;auto o=options(t);
    {
        Engine e({},o,[&]{return now;});require(e.set("k","old")==Status::ok,"seed");(void)e.checkpoint();
        require(e.set("k","new")==Status::ok && e.expire("k",1)==Status::ok,"new timed value");
        require(e.checkpoint().tables==2,"mixed v1 and v2");
        require(e.checkpoint_get("k").value=="new","checkpoint value");
        now=1500;require(e.expire("k",2)==Status::ok,"TTL-only modification");(void)e.checkpoint();
        now=2000;require(e.checkpoint_get("k").value=="new","TTL-only delta");
        require(e.checkpoint(true).tables==1,"compact deadline retained");
    }
    now=3500;
    {Engine e({},o,[&]{return now;});require(e.get("k").status==Status::not_found && !e.checkpoint_get("k").value,"expired compacted checkpoint");
        (void)e.checkpoint();require(!e.checkpoint_get("k").value,"expired tombstone");}
    // A newer expired row masks a permanent older row even without refresh.
    Temp t2;now=1000;Engine e({},options(t2),[&]{return now;});
    require(e.set("k","old")==Status::ok,"base");(void)e.checkpoint();
    require(e.expire("k",1)==Status::ok,"deadline");(void)e.checkpoint();
    now=2000;require(!e.checkpoint_get("k").value,"no resurrection from old table");
}
void randomized(){
    Temp t;std::uint64_t now=1000;auto o=options(t);o.durability=Durability::buffered;
    std::map<std::string,std::pair<std::string,std::uint64_t>> ref;
    std::mt19937 rng(1729);
    std::unique_ptr<Engine> e;
    for(int i=0;i<600;++i){
        if(i%50==0){e.reset();e=std::make_unique<Engine>(Limits{},o,[&]{return now;});}
        now+=rng()%350;
        for(auto it=ref.begin();it!=ref.end();){if(it->second.second && it->second.second<=now)it=ref.erase(it);else ++it;}
        const auto k=std::to_string(rng()%15);auto it=ref.find(k);
        switch(rng()%4){
            case 0:{auto v=std::to_string(rng());require(e->set(k,v)==Status::ok,"rand set");ref[k]={v,0};break;}
            case 1:{auto n=rng()%4;require(e->expire(k,n)==(it==ref.end()?Status::not_found:Status::ok),"rand expire");
                if(it!=ref.end()){if(n==0)ref.erase(it);else it->second.second=now+n*1000;}break;}
            case 2:require(e->erase(k)==(it==ref.end()?Status::not_found:Status::ok),"rand delete");ref.erase(k);break;
            case 3:break;
        }
        for(int j=0;j<15;++j){auto key=std::to_string(j);auto f=ref.find(key);auto g=e->get(key);auto ttl=e->ttl(key);
            if(f==ref.end())require(g.status==Status::not_found && ttl.status==Status::not_found,"rand missing");
            else require(g.status==Status::ok && g.value==f->second.first && ttl.status==Status::ok &&
                ttl.seconds==(f->second.second?static_cast<std::int64_t>((f->second.second-now+999)/1000):-1),"rand value and TTL");
        }
    }
}
void concurrent(){
    std::atomic<std::uint64_t> now{1000};Engine e({},[&]{return now.load();});std::atomic<bool> ok{true};
    std::vector<std::thread> threads;
    for(int n=0;n<4;++n)threads.emplace_back([&,n]{
        auto key=std::to_string(n);
        for(int i=0;i<500;++i){
            if(e.set(key,"v")!=Status::ok || e.expire(key,2)!=Status::ok || e.ttl(key).status!=Status::ok)ok=false;
            now.fetch_add(1);(void)e.sweep_expired(1);
        }
    });
    for(auto& th:threads)th.join();
    require(ok && e.stats().expiry_entries==4,"concurrent index");
    now.fetch_add(2000);require(e.sweep_expired()==4 && e.stats().keys==0,"concurrent cleanup");
}
void cli(){
    std::uint64_t now=1000;Engine e({},[&]{return now;});
    std::istringstream in("SET a v\nTTL a\nEXPIRE a 2\nTTL a\nEXPIRE a -1\nEXPIRE a 31536001\nEXPIRE a 0\nTTL a\nEXPIRE missing 1\n");
    std::ostringstream out;require(run_cli(e,in,out,false)==0,"CLI");
    require(out.str()=="OK\n-1\nOK\n2\nINVALID_REQUEST\nINVALID_REQUEST\nOK\nNOT_FOUND\nNOT_FOUND\n","CLI transcript");
    using namespace wire;
    auto q=dispatch(e,{wire::Command::expire,{"a","18446744073709551616"}});require(q.code==Code::invalid_request,"overflow wire");
    require(e.set("a","v")==Status::ok,"set");
    require(dispatch(e,{wire::Command::expire,{"a","1"}}).code==Code::ok,"wire expire");
    auto r=dispatch(e,{wire::Command::ttl,{"a"}});require(r.code==Code::ok && r.fields==std::vector<std::string>{"1"},"wire ttl");
}
}
int main(int argc,char** argv){
    try{
        if(argc!=2)return 2;
        const std::string n=argv[1];
        if(n=="boundary")boundary();else if(n=="overwrite")overwrite();else if(n=="bounded")bounded();
        else if(n=="replay")replay();else if(n=="codec")codec();else if(n=="faults")faults();else if(n=="checkpoint")checkpoint();
        else if(n=="randomized")randomized();else if(n=="concurrent")concurrent();else if(n=="cli")cli();else return 2;
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
