#include "wal.hpp"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace atlasdb {
namespace fs = std::filesystem;
namespace {
[[noreturn]] void io_error(const char* stage) {
#ifdef _WIN32
    const auto code = GetLastError();
#else
    const auto code = errno;
#endif
    throw StorageError(std::string(stage) + " (OS error " + std::to_string(code) + ")");
}
[[noreturn]] void corrupt(std::uint64_t offset, const char* reason) {
    throw StorageError("WAL offset " + std::to_string(offset) + ": " + reason);
}
// Stable lock file acquired before opening or creating the WAL. Never unlink it:
// releasing its handle (including on process death) releases ownership.
class DirectoryLock {
public:
    explicit DirectoryLock(const fs::path& directory) {
        std::error_code ec;
        fs::create_directory(directory, ec);
        if (ec || !fs::is_directory(fs::symlink_status(directory)))
            throw StorageError("data path must be a real directory with an existing parent");
        const auto path = directory / "atlas.lock";
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) io_error("lock data directory");
        try {
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(handle_, &info)) io_error("inspect directory lock");
            if (GetFileType(handle_) != FILE_TYPE_DISK ||
                (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0 ||
                info.nNumberOfLinks != 1) throw StorageError("lock must be a regular single-link file");
        } catch (...) { CloseHandle(handle_); throw; }
#else
        fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
        if (fd_ < 0) io_error("open directory lock");
        try {
            struct stat info{};
            if (::fstat(fd_, &info) != 0) io_error("inspect directory lock");
            if (!S_ISREG(info.st_mode) || info.st_nlink != 1)
                throw StorageError("lock must be a regular single-link file");
            if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) io_error("lock data directory");
        } catch (...) { ::close(fd_); throw; }
#endif
    }
    ~DirectoryLock() {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        ::close(fd_);
#endif
    }
    DirectoryLock(const DirectoryLock&) = delete;
    DirectoryLock& operator=(const DirectoryLock&) = delete;
private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};
} // namespace

class Wal::File {
public:
    explicit File(const fs::path& directory) : lock_(directory) {
        const auto path = directory / "atlas.wal";
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ != INVALID_HANDLE_VALUE) created_ = true;
        else {
            if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) io_error("create WAL");
            handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (handle_ == INVALID_HANDLE_VALUE) io_error("open/lock WAL");
        }
        try {
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(handle_, &info)) io_error("inspect WAL");
            if (GetFileType(handle_) != FILE_TYPE_DISK ||
                (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0 ||
                info.nNumberOfLinks != 1) throw StorageError("WAL must be a regular single-link file");
        } catch (...) { CloseHandle(handle_); throw; }
#else
        // Nonblocking open avoids hanging on special files. O_NOFOLLOW rejects final symlinks.
        constexpr int flags = O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
        fd_ = ::open(path.c_str(), flags | O_CREAT | O_EXCL, 0600);
        if (fd_ >= 0) created_ = true;
        else {
            if (errno != EEXIST) io_error("create WAL");
            fd_ = ::open(path.c_str(), flags);
            if (fd_ < 0) io_error("open WAL");
        }
        try {
            struct stat info{};
            if (::fstat(fd_, &info) != 0) io_error("inspect WAL");
            if (!S_ISREG(info.st_mode) || info.st_nlink != 1)
                throw StorageError("WAL must be a regular single-link file");
            if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) io_error("lock WAL");
        } catch (...) { ::close(fd_); throw; }
#endif
    }
    ~File() {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        ::close(fd_); // Releases the lifetime flock.
#endif
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool created() const noexcept { return created_; }
    std::uint64_t size() const {
#ifdef _WIN32
        LARGE_INTEGER n{};
        if (!GetFileSizeEx(handle_, &n) || n.QuadPart < 0) io_error("size WAL");
        return static_cast<std::uint64_t>(n.QuadPart);
#else
        struct stat info{};
        if (::fstat(fd_, &info) != 0 || info.st_size < 0) io_error("size WAL");
        return static_cast<std::uint64_t>(info.st_size);
#endif
    }
    void seek(std::uint64_t offset) {
#ifdef _WIN32
        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(handle_, pos, nullptr, FILE_BEGIN)) io_error("seek WAL");
#else
        if (::lseek(fd_, static_cast<off_t>(offset), SEEK_SET) < 0) io_error("seek WAL");
#endif
    }
    std::string read(std::uint64_t offset, std::size_t count) {
        seek(offset);
        std::string data(count, '\0');
        std::size_t done = 0;
        while (done < count) {
#ifdef _WIN32
            DWORD n = 0;
            const auto chunk = static_cast<DWORD>(std::min<std::size_t>(count-done, 1024*1024));
            if (!ReadFile(handle_, data.data()+done, chunk, &n, nullptr)) io_error("read WAL");
#else
            const auto n = ::read(fd_, data.data()+done, count-done);
            if (n < 0) { if (errno == EINTR) continue; io_error("read WAL"); }
#endif
            if (n == 0) throw StorageError("unexpected EOF while reading WAL");
            done += static_cast<std::size_t>(n);
        }
        return data;
    }
    void write(std::uint64_t offset, std::string_view data) {
        seek(offset);
        std::size_t done = 0;
        while (done < data.size()) {
#ifdef _WIN32
            DWORD n = 0;
            const auto chunk = static_cast<DWORD>(std::min<std::size_t>(data.size()-done, 1024*1024));
            if (!WriteFile(handle_, data.data()+done, chunk, &n, nullptr)) io_error("write WAL");
#else
            const auto n = ::write(fd_, data.data()+done, data.size()-done);
            if (n < 0) { if (errno == EINTR) continue; io_error("write WAL"); }
#endif
            if (n == 0) throw StorageError("zero-byte WAL write");
            done += static_cast<std::size_t>(n);
        }
    }
    void sync() {
#ifdef _WIN32
        if (!FlushFileBuffers(handle_)) io_error("sync WAL");
#else
        while (::fsync(fd_) != 0) { if (errno != EINTR) io_error("sync WAL"); }
#endif
    }
    void truncate(std::uint64_t size) {
#ifdef _WIN32
        seek(size);
        if (!SetEndOfFile(handle_)) io_error("truncate WAL");
#else
        if (::ftruncate(fd_, static_cast<off_t>(size)) != 0) io_error("truncate WAL");
#endif
    }
private:
    DirectoryLock lock_;
    bool created_ = false;
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

Wal::Wal(StorageOptions options, const Replay& replay) : options_(std::move(options)) {
    // Bound on-disk size and offsets even with custom options.
    if (options_.directory.empty() || options_.max_wal_bytes < wal::header_size ||
        options_.max_wal_bytes > 1024ull * 1024 * 1024 ||
        (options_.durability != Durability::sync && options_.durability != Durability::buffered))
        throw StorageError("invalid storage options");
    file_ = std::make_unique<File>(options_.directory);
    auto size = file_->size();
    if (file_->created()) {
        if (size != 0) throw StorageError("new WAL was modified unexpectedly");
        file_->write(0, wal::header());
        file_->sync(); // Always sync the new header, even in buffered mode.
        size = wal::header_size;
    }
    if (size > options_.max_wal_bytes) throw StorageError("WAL exceeds configured disk limit");
    if (size < wal::header_size || file_->read(0, wal::header_size) != wal::header())
        corrupt(0, "invalid header/version");
    bytes_ = wal::header_size;
    while (bytes_ < size) {
        const auto remaining = size - bytes_;
        auto frame = file_->read(bytes_, static_cast<std::size_t>(std::min<std::uint64_t>(remaining, 4)));
        std::uint64_t frame_size = 0;
        if (frame.size() == 4) {
            const auto body = wal::read_u32(frame, 0);
            if (!wal::valid_body_size(body)) corrupt(bytes_, "invalid record length");
            frame_size = static_cast<std::uint64_t>(body) + 8;
            frame += file_->read(bytes_+4, static_cast<std::size_t>(std::min(remaining, frame_size)-4));
        }
        try {
            wal::validate_prefix(frame, sequence_+1);
            if (frame_size == 0 || remaining < frame_size) break;
            replay(wal::decode(frame, sequence_+1));
        } catch (const std::exception& e) {
            // Codec and replay errors contain no user data.
            corrupt(bytes_, e.what());
        }
        bytes_ += frame_size;
        ++sequence_;
    }
    if (bytes_ != size) {
        // All previous frames were verified and replayed before modifying the file.
        file_->truncate(bytes_);
        file_->sync();
        repaired_ = size - bytes_;
    }
}
Wal::~Wal() = default;

AppendResult Wal::append(wal::Op op, std::string_view key, std::string_view value, std::uint64_t at_ms) {
    if (!healthy_) return AppendResult::failed;
    if (key.size() > wal::max_key_size || value.size() > wal::max_value_size ||
        sequence_ == std::numeric_limits<std::uint64_t>::max()) return AppendResult::full;
    const auto size = wal::fixed_body_size + key.size() + value.size() + 8;
    if (size > options_.max_wal_bytes - bytes_) return AppendResult::full;
    std::string frame;
    try { frame = wal::encode(op, sequence_+1, key, value, at_ms); }
    catch (const std::bad_alloc&) { return AppendResult::allocation_failed; }
    catch (const std::length_error&) { return AppendResult::allocation_failed; }
    catch (...) { healthy_ = false; return AppendResult::failed; }
    try {
        if (options_.test_fault) {
            file_->write(bytes_, std::string_view(frame).substr(0, 4));
            options_.test_fault(StorageFaultPoint::after_length_write);
            file_->write(bytes_+4, std::string_view(frame).substr(4));
        } else {
            file_->write(bytes_, frame);
        }
        if (options_.durability == Durability::sync) {
            if (options_.test_fault) options_.test_fault(StorageFaultPoint::before_sync);
            file_->sync();
        }
    } catch (...) {
        // A partial or complete record may exist. Never blindly retry.
        healthy_ = false;
        return AppendResult::failed;
    }
    bytes_ += frame.size();
    ++sequence_;
    return AppendResult::ok;
}
} // namespace atlasdb
