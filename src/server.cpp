#include "atlasdb/server.hpp"
#include "atlasdb/protocol.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace atlasdb {
namespace {
#ifdef _WIN32
using Handle=SOCKET;
using AddrLen=int;
constexpr Handle invalid=INVALID_SOCKET;
int last_error() { return WSAGetLastError(); }
bool again(int error) { return error==WSAEWOULDBLOCK || error==WSAEINTR; }
void close_socket(Handle handle) noexcept { closesocket(handle); }
class Network {
public:
    Network() { WSADATA data{}; if (WSAStartup(MAKEWORD(2,2),&data)!=0) throw std::runtime_error("WSAStartup failed"); }
    ~Network() { WSACleanup(); }
};
#else
using Handle=int;
using AddrLen=socklen_t;
constexpr Handle invalid=-1;
int last_error() { return errno; }
bool again(int error) { return error==EAGAIN || error==EWOULDBLOCK || error==EINTR; }
void close_socket(Handle handle) noexcept { ::close(handle); }
class Network {};
#endif
class Socket {
public:
    explicit Socket(Handle handle=invalid) noexcept : handle_(handle) {}
    ~Socket() { if (handle_!=invalid) close_socket(handle_); }
    Socket(const Socket&)=delete;
    Socket& operator=(const Socket&)=delete;
    Socket(Socket&& other) noexcept : handle_(std::exchange(other.handle_,invalid)) {}
    Socket& operator=(Socket&& other) noexcept {
        if (this!=&other) {
            if (handle_!=invalid) close_socket(handle_);
            handle_=std::exchange(other.handle_,invalid);
        }
        return *this;
    }
    Handle get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_!=invalid; }
    bool nonblocking() const noexcept {
#ifdef _WIN32
        u_long enabled=1;
        return ioctlsocket(handle_,FIONBIO,&enabled)==0;
#else
        const int flags=fcntl(handle_,F_GETFL,0);
        return flags>=0 && fcntl(handle_,F_SETFL,flags|O_NONBLOCK)==0 &&
            fcntl(handle_,F_SETFD,FD_CLOEXEC)==0;
#endif
    }
private:
    Handle handle_;
};
using Clock=std::chrono::steady_clock;
using Deadline=Clock::time_point;

bool ready(Handle handle,bool writing,Deadline until,const std::atomic<bool>& stop) {
    while (!stop.load(std::memory_order_relaxed)) {
        const auto now=Clock::now();
        if (now>=until) return false;
        const auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(until-now).count();
        const auto ms=static_cast<int>(std::max<std::int64_t>(1,std::min<std::int64_t>(100,remaining)));
#ifdef _WIN32
        fd_set set; FD_ZERO(&set); FD_SET(handle,&set);
        timeval timeout{0,static_cast<long>(ms)*1000};
        const int n=select(0,writing?nullptr:&set,writing?&set:nullptr,nullptr,&timeout);
#else
        pollfd p{handle,static_cast<short>(writing?POLLOUT:POLLIN),0};
        const int n=poll(&p,1,ms);
#endif
        if (n>0) return Clock::now()<until && !stop.load(std::memory_order_relaxed);
        if (n<0 && !again(last_error())) return false;
    }
    return false;
}
bool transfer(Handle handle,char* bytes,std::size_t size,Deadline until,const std::atomic<bool>& stop) {
    std::size_t offset=0;
    while (offset<size) {
        if (!ready(handle,false,until,stop)) return false;
#ifdef _WIN32
        const auto n=recv(handle,bytes+offset,static_cast<int>(size-offset),0);
#else
        const auto n=recv(handle,bytes+offset,size-offset,0);
#endif
        if (n==0) return false;
        if (n<0) { if (again(last_error())) continue; return false; }
        offset+=static_cast<std::size_t>(n);
    }
    return true;
}
bool write_all(Handle handle,std::string_view bytes,Deadline until,const std::atomic<bool>& stop) {
    std::size_t offset=0;
    while (offset<bytes.size()) {
        if (!ready(handle,true,until,stop)) return false;
#ifdef _WIN32
        const auto n=send(handle,bytes.data()+offset,static_cast<int>(bytes.size()-offset),0);
#else
        const auto n=send(handle,bytes.data()+offset,bytes.size()-offset,MSG_NOSIGNAL);
#endif
        if (n==0) return false;
        if (n<0) { if (again(last_error())) continue; return false; }
        offset+=static_cast<std::size_t>(n);
    }
    return true;
}
bool respond(Handle handle,const wire::Response& response,std::chrono::milliseconds timeout,
             const std::atomic<bool>& stop) {
    const auto frame=wire::encode_response(response);
    return write_all(handle,frame,Clock::now()+timeout,stop);
}
void session(Socket client,Engine& engine,const ServerOptions& options,const std::atomic<bool>& stop) noexcept {
    try {
        const auto handle=client.get();
        while (!stop.load(std::memory_order_relaxed)) {
            std::array<char,4> header{};
            // Idle wait for first byte, then one absolute deadline for the remaining frame.
            if (!transfer(handle,header.data(),1,Clock::now()+options.idle_timeout,stop)) return;
            const auto deadline=Clock::now()+options.request_timeout;
            if (!transfer(handle,header.data()+1,3,deadline,stop)) return;
            const auto size=wire::read_length(std::string_view(header.data(),header.size()));
            if (size<2 || size>wire::max_payload) {
                (void)respond(handle,{size>wire::max_payload?wire::Code::limit_exceeded:wire::Code::invalid_request,{}},
                              options.request_timeout,stop);
                return;
            }
            std::string payload(size,'\0');
            if (!transfer(handle,payload.data(),payload.size(),deadline,stop)) return;
            wire::Request request{wire::Command::ping,{}};
            if (!wire::decode_request(payload,request)) {
                (void)respond(handle,{wire::Code::invalid_request,{}},options.request_timeout,stop);
                return;
            }
            if (stop.load(std::memory_order_relaxed)) return;
            // Engine mutex is released before writing to the client socket.
            auto response=wire::dispatch(engine,request);
            if (!respond(handle,response,options.request_timeout,stop)) return;
        }
    } catch (...) {
        // Exceptions never escape a worker. The outcome of a dispatched write may be uncertain.
        // Closing is safer than emitting a misleading status.
    }
}
struct Worker {
    std::thread thread;
    std::atomic<bool> done{true};
};
class Workers {
public:
    explicit Workers(std::size_t count) {
        slots.reserve(count);
        for (std::size_t i=0;i<count;++i) slots.push_back(std::make_unique<Worker>());
    }
    ~Workers() {
        for (auto& slot:slots) if (slot->thread.joinable()) slot->thread.join();
    }
    std::vector<std::unique_ptr<Worker>> slots;
};
} // namespace

int run_server(Engine& engine,const ServerOptions& options,const std::atomic<bool>& stop,std::ostream& output) {
    if (options.max_clients<1 || options.max_clients>64 ||
        options.idle_timeout.count()<20 || options.idle_timeout.count()>120000 ||
        options.request_timeout.count()<20 || options.request_timeout.count()>120000)
        throw std::invalid_argument("invalid server limits");
    [[maybe_unused]] Network network;
    Socket listener(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
    if (!listener || !listener.nonblocking()) throw std::runtime_error("listener setup failed");
    const int one=1;
#ifdef _WIN32
    if (setsockopt(listener.get(),SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&one),sizeof(one))!=0)
        throw std::runtime_error("listener exclusive address failed");
#else
    if (setsockopt(listener.get(),SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one))!=0)
        throw std::runtime_error("listener option failed");
#endif
    sockaddr_in address{};
    address.sin_family=AF_INET;
    address.sin_port=htons(options.port);
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if (bind(listener.get(),reinterpret_cast<const sockaddr*>(&address),sizeof(address))!=0 ||
        listen(listener.get(),static_cast<int>(options.max_clients))!=0)
        throw std::runtime_error("bind/listen failed");
    AddrLen length=sizeof(address);
    if (getsockname(listener.get(),reinterpret_cast<sockaddr*>(&address),&length)!=0)
        throw std::runtime_error("getsockname failed");

    // Internal cancellation is also used on unexpected accept-loop exceptions.
    std::atomic<bool> cancel{false};
    Workers workers(options.max_clients);
    output<<"LISTENING 127.0.0.1:"<<ntohs(address.sin_port)<<'\n'<<std::flush;
    if (!output) return 1;
    try {
        while (!stop.load(std::memory_order_relaxed)) {
            (void)engine.sweep_expired();
            if (!ready(listener.get(),false,Clock::now()+std::chrono::milliseconds(100),stop)) continue;
            Socket client(accept(listener.get(),nullptr,nullptr));
            if (!client) {
                if (again(last_error())) continue;
                throw std::runtime_error("accept failed");
            }
            if (!client.nonblocking()) continue;
            Worker* available=nullptr;
            for (auto& slot:workers.slots) {
                if (slot->done.load(std::memory_order_acquire)) {
                    if (slot->thread.joinable()) slot->thread.join();
                    available=slot.get();
                    break;
                }
            }
            if (available==nullptr) {
                // An unsolicited SERVER_BUSY frame and close, best effort; no additional worker.
                (void)respond(client.get(),{wire::Code::server_busy,{}},std::chrono::milliseconds(100),stop);
                continue;
            }
            available->done.store(false,std::memory_order_relaxed);
            try {
                available->thread=std::thread([slot=available,client=std::move(client),&engine,&options,&cancel]() mutable {
                    session(std::move(client),engine,options,cancel);
                    slot->done.store(true,std::memory_order_release);
                });
            } catch (...) {
                available->done.store(true,std::memory_order_release);
                throw;
            }
        }
    } catch (...) {
        cancel.store(true,std::memory_order_relaxed);
        listener=Socket{};
        throw; // Workers destructor joins after cancellation.
    }
    cancel.store(true,std::memory_order_relaxed);
    listener=Socket{}; // No new connections while existing workers finish.
    return 0;
}
} // namespace atlasdb
