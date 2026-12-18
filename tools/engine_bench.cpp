// Single-threaded direct engine baseline; no sockets, filesystem or external libraries.
#include "atlasdb/engine.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Clock=std::chrono::steady_clock;
std::uint32_t number(const char* arg,std::uint32_t min,std::uint32_t max) {
    std::string_view s(arg);std::uint32_t n=0;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(r.ec!=std::errc{} || r.ptr!=s.data()+s.size() || n<min || n>max)
        throw std::invalid_argument("benchmark argument out of range");
    return n;
}
void require(bool ok) {if(!ok)throw std::runtime_error("engine benchmark correctness check failed");}
}
int main(int argc,char** argv) {
    try {
        if(argc!=6)throw std::invalid_argument("usage: atlasdb_engine_bench keys operations value_bytes seed read|write|mixed");
        const auto keys=number(argv[1],1,10000), count=number(argv[2],1,200000);
        const auto size=number(argv[3],1,4096), seed=number(argv[4],0,UINT32_MAX);
        if(static_cast<std::uint64_t>(keys)*(size+16)>32ull*1024*1024)throw std::invalid_argument("payload limit");
        const std::string workload=argv[5];
        if(workload!="read" && workload!="write" && workload!="mixed")throw std::invalid_argument("workload");
        atlasdb::Engine engine;
        std::vector<std::string> names, expected;
        names.reserve(keys);expected.reserve(keys);
        for(std::uint32_t i=0;i<keys;++i) {
            names.push_back("key"+std::to_string(i));
            expected.emplace_back(size,'A');
            require(engine.set(names.back(),expected.back())==atlasdb::Status::ok);
        }
        const auto warmup=std::min<std::uint32_t>(keys,100);
        for(std::uint32_t i=0;i<warmup;++i) {auto r=engine.get(names[i]);require(r.status==atlasdb::Status::ok && r.value==expected[i]);}
        struct Op {std::uint32_t index;bool write;char value;};
        std::vector<Op> plan;plan.reserve(count);
        std::mt19937 rng(seed);
        for(std::uint32_t i=0;i<count;++i) {
            const auto idx=static_cast<std::uint32_t>(rng()%keys);
            const bool write=workload=="write" || (workload=="mixed" && rng()%5==0);
            plan.push_back({idx,write,static_cast<char>('a'+rng()%26)});
        }
        std::vector<std::uint64_t> read_ns,write_ns;
        read_ns.reserve(count);write_ns.reserve(count);
        const auto start=Clock::now();
        for(const auto& op:plan) {
            if(op.write) {
                std::string value(size,op.value);
                auto t=Clock::now();
                auto status=engine.set(names[op.index],value);
                auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-t).count();
                require(status==atlasdb::Status::ok);
                write_ns.push_back(static_cast<std::uint64_t>(ns));expected[op.index]=std::move(value);
            } else {
                auto t=Clock::now();
                auto r=engine.get(names[op.index]);
                auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-t).count();
                require(r.status==atlasdb::Status::ok && r.value==expected[op.index]);
                read_ns.push_back(static_cast<std::uint64_t>(ns));
            }
        }
        const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
        for(std::size_t i=0;i<names.size();++i) {auto r=engine.get(names[i]);require(r.status==atlasdb::Status::ok && r.value==expected[i]);}
        auto stats=engine.stats();require(stats.keys==keys && stats.healthy && read_ns.size()+write_ns.size()==count);
        const auto array=[](const std::vector<std::uint64_t>& v){
            std::cout<<'[';
            for(std::size_t i=0;i<v.size();++i){if(i)std::cout<<',';std::cout<<v[i];}
            std::cout<<']';
        };
        std::cout<<"{\"elapsed_ns\":"<<elapsed<<",\"keys\":"<<stats.keys<<",\"payload_bytes\":"<<stats.payload_bytes
                 <<",\"warmup_reads\":"<<warmup<<",\"read_ns\":";
        array(read_ns);std::cout<<",\"write_ns\":";array(write_ns);std::cout<<"}\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
