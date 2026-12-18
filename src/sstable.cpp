#include "atlasdb/sstable.hpp"
#include "atlasdb/wal_codec.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace atlasdb::sst {
namespace fs = std::filesystem;
namespace {
constexpr std::size_t header_size = 20;
constexpr std::size_t max_tables = 4;
constexpr std::size_t max_live_bytes = 32 * 1024 * 1024;
constexpr std::size_t max_live_keys = 100000;
[[noreturn]] void bad(const char* message) { throw StorageError(std::string("SSTable: ") + message); }
void put32(std::string& s, std::uint32_t v) {
    for (unsigned i=0; i<4; ++i) s.push_back(static_cast<char>((v >> (8*i)) & 255u));
}
void put64(std::string& s, std::uint64_t v) {
    for (unsigned i=0; i<8; ++i) s.push_back(static_cast<char>((v >> (8*i)) & 255u));
}
std::uint64_t get64(std::string_view s, std::size_t i) {
    return wal::read_u32(s,i) | (static_cast<std::uint64_t>(wal::read_u32(s,i+4)) << 32u);
}
void append_crc(std::string& s) { put32(s,wal::crc32(s)); }
void validate_crc(std::string_view s) {
    if (s.size()<4 || wal::read_u32(s,s.size()-4)!=wal::crc32(s.substr(0,s.size()-4))) bad("checksum mismatch");
}
bool exists_regular(const fs::path& p) {
    std::error_code ec;
    auto st=fs::symlink_status(p,ec);
    if (st.type()==fs::file_type::not_found) return false;
    if (ec || !fs::is_regular_file(st) || fs::hard_link_count(p)!=1) bad("expected regular private file");
    return true;
}
void remove_file(const fs::path& p) {
    if (exists_regular(p) && !fs::remove(p)) bad("cannot remove temporary file");
}
void sync_file(const fs::path& p) {
#ifdef _WIN32
    auto h=CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h==INVALID_HANDLE_VALUE) bad("cannot open file for sync");
    const auto ok=FlushFileBuffers(h); CloseHandle(h);
    if (!ok) bad("file sync failed");
#else
    const auto fd=::open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd<0) bad("cannot open file for sync");
    const auto ok=::fsync(fd); ::close(fd);
    if (ok!=0) bad("file sync failed");
#endif
}
void sync_directory(const fs::path& p) {
#ifndef _WIN32
    const auto fd=::open(p.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd<0) bad("cannot open directory for sync");
    const auto ok=::fsync(fd); ::close(fd);
    if (ok!=0) bad("directory sync failed");
#else
    (void)p; // MoveFileExW WRITE_THROUGH below; no independent directory flush claim.
#endif
}
void replace(const fs::path& src, const fs::path& dst) {
    (void)exists_regular(dst);
#ifdef _WIN32
    if (!MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        bad("publication rename failed");
#else
    fs::rename(src,dst);
#endif
}
void output(std::ofstream& out, std::string_view bytes) {
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    if (!out) bad("write failed");
}
std::string input(std::ifstream& in, std::size_t count) {
    std::string bytes(count,'\0');
    in.read(bytes.data(),static_cast<std::streamsize>(count));
    if (!in) bad("truncated file");
    return bytes;
}
void finish(std::ofstream& out, const fs::path& path) {
    out.close();
    if (!out) bad("close failed");
    sync_file(path);
}
struct Manifest {
    std::uint64_t generation=0;
    std::uint64_t wal_bytes=0;
    std::vector<std::uint64_t> ids;
};
fs::path table_path(const fs::path& dir, std::uint64_t id) { return dir / ("atlas-" + std::to_string(id) + ".sst"); }
Manifest load(const fs::path& dir) {
    auto path=dir/"atlas.manifest";
    if (!exists_regular(path)) return {};
    const auto size=fs::file_size(path);
    if (size<44 || size>36+8*max_tables) bad("manifest size");
    std::ifstream in(path,std::ios::binary);
    auto s=input(in,static_cast<std::size_t>(size));
    validate_crc(s);
    if (s.substr(0,8)!="ATLASMAN" || wal::read_u32(s,8)!=1) bad("manifest version");
    Manifest m{get64(s,12),get64(s,20),{}};
    const auto n=wal::read_u32(s,28);
    if (n==0 || n>max_tables || size!=36+8*n || m.wal_bytes<wal::header_size) bad("manifest fields");
    for (std::size_t i=0; i<n; ++i) {
        auto id=get64(s,32+8*i);
        if (id==0 || (!m.ids.empty() && id<=m.ids.back())) bad("manifest ordering");
        m.ids.push_back(id);
    }
    if (m.ids.back()!=m.generation) bad("manifest generation");
    return m;
}
void save(const fs::path& path,const Manifest& m) {
    std::string s="ATLASMAN"; put32(s,1); put64(s,m.generation); put64(s,m.wal_bytes);
    put32(s,static_cast<std::uint32_t>(m.ids.size()));
    for (auto id:m.ids) put64(s,id);
    append_crc(s);
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    output(out,s); finish(out,path);
}
CheckpointInfo info(const Manifest& m) { return {m.generation,m.ids.size(),m.wal_bytes}; }
void validate_snapshot(const Snapshot& rows) {
    std::size_t bytes=0;
    if (rows.size()>max_live_keys) bad("snapshot key limit");
    for (const auto& e:rows) {
        if (e.first.empty() || e.first.size()>wal::max_key_size || e.second.bytes.size()>wal::max_value_size || e.second.deadline_ms>wal::max_timestamp)
            bad("snapshot record limit");
        auto size=e.first.size()+e.second.bytes.size();
        if (size>max_live_bytes-bytes) bad("snapshot payload limit");
        bytes+=size;
    }
}
Snapshot materialize(const fs::path& dir,const Manifest& m) {
    Snapshot old;
    std::size_t bytes=0;
    for (auto id:m.ids) {
        Table t(table_path(dir,id));
        t.visit([&](const Entry& e) {
            auto it=old.find(e.key);
            if (it!=old.end()) { bytes-=it->first.size()+it->second.bytes.size(); old.erase(it); }
            if (e.value) {
                auto cost=e.key.size()+e.value->size();
                // During a sorted delta, inserts may precede deletes. Bound intermediate state too.
                if (old.size()>=max_rows || cost>2*max_live_bytes-bytes) bad("merge limit");
                old.emplace(e.key,SnapshotValue{*e.value,e.deadline_ms}); bytes+=cost;
            }
        });
        validate_snapshot(old);
    }
    return old;
}
} // namespace

void write_table(const fs::path& path, const std::vector<Entry>& rows) {
    if (rows.size()>max_rows || exists_regular(path)) bad("invalid table destination or row count");
    const bool timed=std::any_of(rows.begin(),rows.end(),[](const Entry& e){return e.deadline_ms!=0;});
    std::string header="ATLASSST"; put32(header,timed?2:1); put32(header,static_cast<std::uint32_t>(rows.size()));
    append_crc(header);
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    output(out,header);
    std::uint64_t bytes=header.size();
    std::string previous;
    for (std::size_t i=0; i<rows.size(); ++i) {
        const auto& e=rows[i];
        if (e.key.empty() || (i && !(previous<e.key))) bad("keys must be strictly sorted");
        if(!e.value && e.deadline_ms) bad("tombstone with deadline");
        // In table v2, set_at stores a deadline, not a mutation timestamp.
        auto frame=wal::encode(e.value ? (e.deadline_ms?wal::Op::set_at:wal::Op::set) : wal::Op::erase,
            i+1,e.key,e.value ? std::string_view(*e.value) : std::string_view{},e.deadline_ms);
        if (frame.size()>max_table_bytes-bytes) bad("table byte limit");
        output(out,frame); bytes+=frame.size(); previous=e.key;
    }
    finish(out,path);
}
Table::Table(const fs::path& path) {
    if (!exists_regular(path)) bad("missing table");
    bytes_=fs::file_size(path);
    if (bytes_<header_size || bytes_>max_table_bytes) bad("table size");
    file_.open(path,std::ios::binary);
    const auto header=input(file_,header_size);
    validate_crc(header);
    version_=wal::read_u32(header,8);
    if (header.substr(0,8)!="ATLASSST" || (version_!=1 && version_!=2)) bad("table version");
    count_=wal::read_u32(header,12);
    if (count_>max_rows || count_>(bytes_-header_size)/34) bad("row count");
    std::string previous;
    std::uint64_t offset=header_size;
    for (std::size_t i=0; i<count_; ++i) {
        const auto start=offset; auto row=read(offset,i);
        if (i && !(previous<row.key)) bad("table ordering");
        if (i%index_stride==0) index_.push_back({row.key,start,i});
        previous=std::move(row.key);
    }
    if (offset!=bytes_) bad("trailing bytes");
}
Entry Table::read(std::uint64_t& offset,std::size_t ordinal) {
    if (offset>bytes_ || bytes_-offset<8) bad("frame outside table");
    file_.clear(); file_.seekg(static_cast<std::streamoff>(offset));
    auto frame=input(file_,4);
    auto length=wal::read_u32(frame,0);
    if (!wal::valid_body_size(length) || length+8ull>bytes_-offset) bad("frame length");
    frame+=input(file_,static_cast<std::size_t>(length)+4);
    wal::Record r;
    try { r=wal::decode(frame,ordinal+1); }
    catch (const std::runtime_error&) { bad("invalid record or checksum"); }
    offset+=frame.size();
    if(r.op!=wal::Op::set && r.op!=wal::Op::erase && !(version_==2 && r.op==wal::Op::set_at))
        bad("invalid table opcode");
    return {std::move(r.key),r.op!=wal::Op::erase ? std::optional<std::string>(std::move(r.value)) : std::nullopt,r.at_ms};
}
std::optional<Entry> Table::find(const std::string& key) {
    if (key.empty() || key.size()>wal::max_key_size) bad("lookup key limit");
    const std::lock_guard<std::mutex> lock(mutex_);
    auto it=std::upper_bound(index_.begin(),index_.end(),key,[](const auto& k,const auto& anchor){return k<anchor.key;});
    if (it==index_.begin()) return std::nullopt;
    --it;
    auto offset=it->offset;
    for (auto i=it->ordinal; i<std::min(count_,it->ordinal+index_stride); ++i) {
        auto e=read(offset,i);
        if (e.key==key) return e;
        if (key<e.key) break;
    }
    return std::nullopt;
}
void Table::visit(const std::function<void(const Entry&)>& visitor) {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::uint64_t offset=header_size;
    for (std::size_t i=0;i<count_;++i) visitor(read(offset,i));
}
CheckpointInfo publish(const fs::path& dir,const Snapshot& current,std::uint64_t wal_bytes,bool compact,
                       const std::function<void(Fault)>& fault) {
    validate_snapshot(current);
    if (wal_bytes<wal::header_size) bad("invalid WAL boundary");
    auto old=load(dir);
    auto previous=materialize(dir,old);
    const bool full=compact || old.ids.empty() || old.ids.size()==max_tables;
    if (old.generation==std::numeric_limits<std::uint64_t>::max()) bad("generation exhausted");
    // Reconcile newest live snapshot against the materialized preceding tables.
    // A full compaction covers every table, so obsolete tombstones can be dropped.
    std::vector<Entry> rows;
    if (full) {
        for (const auto& e:current) rows.push_back({e.first,e.second.bytes,e.second.deadline_ms});
    } else {
        auto a=previous.cbegin(), b=current.cbegin();
        while (a!=previous.cend() || b!=current.cend()) {
            if (b==current.cend() || (a!=previous.cend() && a->first<b->first)) {
                rows.push_back({a->first,std::nullopt}); ++a;
            } else if (a==previous.cend() || b->first<a->first) {
                rows.push_back({b->first,b->second.bytes,b->second.deadline_ms}); ++b;
            } else {
                if (a->second!=b->second) rows.push_back({b->first,b->second.bytes,b->second.deadline_ms});
                ++a; ++b;
            }
        }
    }
    Manifest next{old.generation+1,wal_bytes,full ? std::vector<std::uint64_t>{} : old.ids};
    next.ids.push_back(next.generation);
    auto temp=dir/"atlas-table.tmp", manifest_temp=dir/"atlas-manifest.tmp";
    remove_file(temp); remove_file(manifest_temp);
    write_table(temp,rows);
    // Read back and validate all rows before adding the file to a manifest.
    {
        Table check(temp);
        if (check.rows()!=rows.size()) bad("verification row count");
        std::size_t i=0;
        check.visit([&](const Entry& e) {
            if (e.key!=rows[i].key || e.value!=rows[i].value || e.deadline_ms!=rows[i].deadline_ms) bad("verification row mismatch");
            ++i;
        });
    }
    replace(temp,table_path(dir,next.generation)); sync_directory(dir);
    if (fault) fault(Fault::table_ready);
    save(manifest_temp,next);
    if (fault) fault(Fault::before_publish);
    replace(manifest_temp,dir/"atlas.manifest"); sync_directory(dir);
    if (fault) fault(Fault::after_publish);
    // No readers can coexist with this operation: the caller owns atlas.lock.
    // Cleanup only AFTER successful publication; interruption may leave orphan tables.
    for (const auto& item:fs::directory_iterator(dir)) {
        const auto name=item.path().filename().u8string();
        if (name.size()<=10 || name.compare(0,6,"atlas-")!=0 ||
            name.compare(name.size()-4,4,".sst")!=0) continue;
        const auto digits=std::string_view(name).substr(6,name.size()-10);
        std::uint64_t id=0;
        auto parsed=std::from_chars(digits.data(),digits.data()+digits.size(),id);
        if (parsed.ec!=std::errc{} || parsed.ptr!=digits.data()+digits.size() ||
            id==0 || std::to_string(id)!=digits) continue;
        if (std::find(next.ids.begin(),next.ids.end(),id)==next.ids.end())
            remove_file(item.path());
    }
    sync_directory(dir);
    return info(next);
}
CheckpointLookup lookup(const fs::path& dir,const std::string& key,std::uint64_t now_ms) {
    if (key.empty() || key.size()>wal::max_key_size) bad("lookup key limit");
    auto m=load(dir);
    if (m.ids.empty()) bad("no checkpoint");
    // Validate all referenced tables, even if a newer one shadows an old key.
    std::optional<std::string> value;
    for (auto id:m.ids) {
        Table table(table_path(dir,id));
        auto row=table.find(key);
        if (row) value=(row->deadline_ms && row->deadline_ms<=now_ms) ? std::nullopt : std::move(row->value);
    }
    return {info(m),std::move(value)};
}
} // namespace atlasdb::sst
