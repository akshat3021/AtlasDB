#include "atlasdb/build_info.hpp"
#include "atlasdb/cli.hpp"
#include "atlasdb/server.hpp"

#include <charconv>
#include <csignal>

#include <exception>
#include <iostream>
#include <memory>
#include <string_view>

namespace {
std::atomic<bool> stop_server{false};
static_assert(std::atomic<bool>::is_always_lock_free, "signal stop flag must be lock-free");
void stop_handler(int) { stop_server.store(true,std::memory_order_relaxed); }
bool number(std::string_view text, unsigned& value) {
    if (text.empty()) return false;
    const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
    return result.ec==std::errc{} && result.ptr==text.data()+text.size();
}
void print_help() {
    std::cout << "AtlasDB " << atlasdb::version() << '\n'
              << "Phase 4 in-memory or persistent WAL engine with loopback TCP.\n"
              << "Usage: atlasdb [--batch | --serve] [--data-dir PATH [--durability sync|buffered]]\n"
              << "       Server options: --port N --max-clients N --idle-ms N --request-ms N\n"
              << "       atlasdb [--checkpoint | --compact | --checkpoint-get KEY] --data-dir PATH\n"
              << "       atlasdb [--help | --version]\n"
              << "No data directory: volatile. Persistent default: sync.\n";
}
int invalid() {
    std::cerr << "Invalid arguments. Run atlasdb --help.\n";
    return 2;
}
} // namespace

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view{argv[1]} == "--help") {
        print_help();
        return 0;
    }
    if (argc == 2 && std::string_view{argv[1]} == "--version") {
        std::cout << "AtlasDB " << atlasdb::version() << '\n';
        return 0;
    }
    try {
        bool batch = false, path_seen = false, mode_seen = false, serve = false;
        bool port_seen=false, clients_seen=false, idle_seen=false, request_seen=false;
        int checkpoint_mode=0;
        std::string checkpoint_key;
        atlasdb::ServerOptions server;
        atlasdb::StorageOptions options;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--batch" && !batch) batch = true;
            else if (arg=="--serve" && !serve) serve=true;
            else if (arg=="--checkpoint" && !checkpoint_mode) checkpoint_mode=1;
            else if (arg=="--compact" && !checkpoint_mode) checkpoint_mode=2;
            else if (arg=="--checkpoint-get" && !checkpoint_mode && i+1<argc) {
                checkpoint_mode=3; checkpoint_key=argv[++i];
                if (checkpoint_key.empty() || checkpoint_key.size()>1024 || checkpoint_key.substr(0,2)=="--") return invalid();
            }
            else if (arg=="--port" && !port_seen && i+1<argc) {
                unsigned n=0;
                if (!number(argv[++i],n) || n>65535) return invalid();
                server.port=static_cast<std::uint16_t>(n); port_seen=true;
            } else if (arg=="--max-clients" && !clients_seen && i+1<argc) {
                unsigned n=0;
                if (!number(argv[++i],n) || n<1 || n>64) return invalid();
                server.max_clients=n; clients_seen=true;
            } else if (arg=="--idle-ms" && !idle_seen && i+1<argc) {
                unsigned n=0;
                if (!number(argv[++i],n) || n<20 || n>120000) return invalid();
                server.idle_timeout=std::chrono::milliseconds(n); idle_seen=true;
            } else if (arg=="--request-ms" && !request_seen && i+1<argc) {
                unsigned n=0;
                if (!number(argv[++i],n) || n<20 || n>120000) return invalid();
                server.request_timeout=std::chrono::milliseconds(n); request_seen=true;
            }
            else if (arg == "--data-dir" && !path_seen && i+1 < argc) {
                path_seen = true;
                const std::string_view path = argv[++i];
                if (path.empty() || path.substr(0,2) == "--") return invalid();
                options.directory = std::filesystem::u8path(path);
            } else if (arg == "--durability" && !mode_seen && i+1 < argc) {
                mode_seen = true;
                const std::string_view mode = argv[++i];
                if (mode == "sync") options.durability = atlasdb::Durability::sync;
                else if (mode == "buffered") options.durability = atlasdb::Durability::buffered;
                else return invalid();
            } else return invalid();
        }
        if (mode_seen && !path_seen) return invalid();
        if (checkpoint_mode && (!path_seen || serve || batch || mode_seen)) return invalid();
        if ((serve && batch) || (!serve && (port_seen || clients_seen || idle_seen || request_seen))) return invalid();
        std::unique_ptr<atlasdb::Engine> engine;
        if (path_seen) engine = std::make_unique<atlasdb::Engine>(atlasdb::Limits{}, options);
        else engine = std::make_unique<atlasdb::Engine>();
        const auto repaired = engine->stats().repaired_bytes;
        if (repaired != 0) std::cerr << "WAL repaired incomplete tail: " << repaired << " bytes\n";
        if (checkpoint_mode) {
            const auto print_info=[](const atlasdb::sst::CheckpointInfo& info) {
                std::cout << "CHECKPOINT generation=" << info.generation << " tables=" << info.tables
                          << " wal_bytes=" << info.wal_bytes << '\n';
            };
            if (checkpoint_mode==3) {
                const auto r=engine->checkpoint_get(checkpoint_key);
                print_info(r.info);
                if (!r.value) std::cout << "NOT_FOUND\n";
                else {
                    constexpr char hex[]="0123456789abcdef";
                    std::cout << "VALUE_HEX ";
                    for (unsigned char c:*r.value) std::cout << hex[c>>4] << hex[c&15];
                    std::cout << '\n';
                }
            } else print_info(engine->checkpoint(checkpoint_mode==2));
            return 0;
        }
        if (serve) {
            if (std::signal(SIGINT,stop_handler)==SIG_ERR || std::signal(SIGTERM,stop_handler)==SIG_ERR)
                throw std::runtime_error("signal setup failed");
#ifdef _WIN32
#ifdef SIGBREAK
            if (std::signal(SIGBREAK,stop_handler)==SIG_ERR) throw std::runtime_error("signal setup failed");
#endif
#endif
            return atlasdb::run_server(*engine,server,stop_server,std::cout);
        }
        return atlasdb::run_cli(*engine, std::cin, std::cout, !batch);
    } catch (const atlasdb::StorageError& e) {
        std::cerr << "IO_ERROR: " << e.what() << '\n';
        return 1;
    } catch (const std::exception&) {
        std::cerr << "INTERNAL_ERROR: session terminated.\n";
        return 1;
    }
}
