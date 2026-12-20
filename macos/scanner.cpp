#include "scanner.h"
#include "bundle.h"
#include <sys/attr.h>
#include <sys/stat.h>
#include <sys/vnode.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <memory>

void setup_interrupt_handler() {
    struct sigaction action = {};
    action.sa_handler = [](int) { g_interrupted.store(true, std::memory_order_relaxed); };
    sigemptyset(&action.sa_mask);
    for (int sig : {SIGINT, SIGTERM, SIGHUP, SIGQUIT}) sigaction(sig, &action, nullptr);
}

// The scanner keeps paths in native UTF-8. Convert only at the UI/cache boundary.
std::wstring utf8_to_wstring(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    std::mbstate_t state = {};
    for (size_t i = 0; i < s.size();) {
        unsigned char byte = s[i];
        if (byte < 128) {
            out += byte;
            ++i;
            continue;
        }
        wchar_t ch;
        size_t n = std::mbrtowc(&ch, s.data() + i, s.size() - i, &state);
        if (n == (size_t)-1 || n == (size_t)-2) {
            // Preserve an undecodable byte on non-APFS volumes for subsequent open().
            out += 0xdc00 + byte;
            state = {};
            ++i;
        } else {
            out += ch;
            i += n;
        }
    }
    return out;
}

std::string ws2s(const std::wstring& ws) {
    std::string out;
    out.reserve(ws.size());
    std::mbstate_t state = {};
    char buf[MB_LEN_MAX];
    for (wchar_t ch : ws) {
        if (ch < 128) out += (char)ch;
        else if (ch >= 0xdc80 && ch <= 0xdcff) out += (char)(ch - 0xdc00);
        else {
            size_t n = std::wcrtomb(buf, ch, &state);
            if (n != (size_t)-1) out.append(buf, n);
        }
    }
    return out;
}

std::wstring absolute_path(const wchar_t* input) {
    char* path = realpath(ws2s(input).c_str(), nullptr);
    if (!path) return input;
    std::wstring result = utf8_to_wstring(path);
    free(path);
    return result;
}

std::wstring join_path(const std::wstring& base, const wchar_t* name) {
    return base.empty() || base.back() == L'/' ? base + name : base + L'/' + name;
}

namespace {
const int dir_flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;

// A deep tree can exceed macOS's per-syscall PATH_MAX. Reopen it component
// by component only on that slow path, without retaining a descriptor per level.
int open_directory(const std::string& path) {
    int fd = open(path.c_str(), dir_flags);
    if (fd >= 0 || errno != ENAMETOOLONG) return fd;
    fd = open(path[0] == '/' ? "/" : ".", dir_flags);
    for (size_t i = 0; fd >= 0 && i < path.size();) {
        if (path[i] == '/') { ++i; continue; }
        size_t end = path.find('/', i);
        int child = openat(fd, path.substr(i, end - i).c_str(), dir_flags);
        close(fd);
        fd = child;
        i = end;
    }
    return fd;
}

bool smaller_first(const FileInfo& a, const FileInfo& b) { return a.size > b.size; }

struct Scan {
    ScanResult& result;
    ScanScope& scope;
    DirEntry* owner = nullptr;
    int top_n;
    std::vector<DirEntry>* children;
    std::vector<DirEntry>* direct_files = nullptr;
    Bundle* bundle = nullptr;
    const std::atomic<bool>* cancel;
    std::vector<std::string> stack;
    std::string base;

    Scan(ScanResult& out, ScanScope& scope, int n, std::vector<DirEntry>* dirs, const std::atomic<bool>* stop)
        : result(out), scope(scope), top_n(n), children(dirs), cancel(stop) {}

    bool stopped() const {
        return g_interrupted.load(std::memory_order_relaxed) ||
               (cancel && cancel->load(std::memory_order_relaxed));
    }

    void log(bool error, const char* name = nullptr) {
        auto& paths = error ? result.error_dirs : result.skipped_dirs;
        if (error) ++result.stats.errors;
        else ++result.stats.skipped;
        if (paths.size() < ScanResult::MAX_LOGGED_DIRS)
            paths.push_back(utf8_to_wstring(name ? base + name : base.substr(0, base.size() - 1)));
    }

    void folder(const char* name) {
        if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))) return;
        std::wstring wide = utf8_to_wstring(name);
        if (should_skip(wide.c_str())) {
            log(false, name);
        } else if (children) {
            children->emplace_back();
            children->back().name = std::move(wide);
        } else {
            stack.push_back(base + name);
        }
    }

    void account(const char* name, off_t size) {
        ++result.stats.files;
        result.stats.size += size;
        // Only the current TUI level needs individual file names.
        if (direct_files) {
            direct_files->emplace_back();
            auto& entry = direct_files->back();
            entry.name = utf8_to_wstring(name);
            entry.is_file = true;
            entry.size = size;
        }
        if (!cancel) {
            const char* dot = strrchr(name, '.');
            std::string ext = dot && dot != name ? dot : "";
            for (char& c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            result.ext_sizes[ext] += size;
            ++result.ext_counts[ext];
        }
        if (top_n <= 0) return;
        auto& top = result.top_files;
        if ((int)top.size() == top_n) {
            if (size <= top.front().size) return;
            std::pop_heap(top.begin(), top.end(), smaller_first);
            top.pop_back();
        }
        top.push_back({utf8_to_wstring(base + name), size, {}});
        std::push_heap(top.begin(), top.end(), smaller_first);
    }

    void stat_entry(int fd, const char* name) {
        struct stat st;
        if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) log(true, name);
        else if (S_ISREG(st.st_mode)) {
            if (!scope.apparent && st.st_nlink > 1) {
                std::lock_guard<std::mutex> lock(scope.mutex);
                auto inserted = scope.links[st.st_dev].emplace(st.st_ino, ScanScope::Link{});
                auto& link = inserted.first->second;
                if (!inserted.second && (!owner || !link.owner || link.owner->name <= owner->name)) return;
                if (owner) {
                    link.owner = owner;
                    link.size = st.st_blocks * 512LL;
                    if (!cancel) link.path = top_n ? base + name : name;
                    return;
                }
            }
            off_t size = scope.apparent ? st.st_size : st.st_blocks * 512LL;
            account(name, size);
            if (bundle) bundle->file(fd, name, size, st.st_size, st.st_mode, st.st_flags);
        } else if (S_ISDIR(st.st_mode)) {
            struct stat parent;
            if (fstat(fd, &parent) != 0) log(true, name);
            else if (parent.st_dev != st.st_dev) log(false, name);
            else folder(name);
        } else log(false, name);
    }

    // Never mix readdir and getattrlistbulk on the same file description.
    void fallback(int fd) {
        int fresh = openat(fd, ".", dir_flags);
        if (fresh < 0) return log(true);
        std::unique_ptr<DIR, decltype(&closedir)> dir(fdopendir(fresh), closedir);
        if (!dir) { close(fresh); return log(true); }
        while (!stopped()) {
            errno = 0;
            dirent* entry = readdir(dir.get());
            if (!entry) {
                if (errno) log(true);
                return;
            }
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
                stat_entry(fresh, entry->d_name);
        }
    }

    void read_directory(int fd) {
        // Attribute groups begin on 8-byte boundaries. After the common fields
        // directories carry a uint32_t mount status, regular files an off_t.
        struct Record {
            uint32_t length;
            attribute_set_t returned;
            uint32_t error;
            attrreference_t name;
            fsobj_type_t type;
        };
        static_assert(sizeof(Record) == 40, "unexpected Darwin attribute layout");
        struct attrlist attrs = {};
        attrs.bitmapcount = ATTR_BIT_MAP_COUNT;
        attrs.commonattr = ATTR_BULK_REQUIRED | ATTR_CMN_ERROR | ATTR_CMN_OBJTYPE;
        // Only B needs mode bits and the dataless flag. With PACK_INVAL_ATTRS
        // these two uint32_t fields precede either directory or file data.
        const uint32_t extra = bundle ? ATTR_CMN_ACCESSMASK | ATTR_CMN_FLAGS : 0;
        attrs.commonattr |= extra;
        attrs.dirattr = ATTR_DIR_MOUNTSTATUS;
        // ALLOCSIZE covers all forks. Only bundle inspection also needs
        // the logical data length for validating offsets within binaries.
        attrs.fileattr = scope.apparent ? ATTR_FILE_DATALENGTH : ATTR_FILE_LINKCOUNT | ATTR_FILE_ALLOCSIZE;
        if (bundle) attrs.fileattr |= ATTR_FILE_DATALENGTH;
        alignas(8) char buffer[32768];
        bool first = true;
        while (!stopped()) {
            int n = getattrlistbulk(fd, &attrs, buffer, sizeof(buffer), FSOPT_PACK_INVAL_ATTRS);
            if (n == 0) return;
            if (n < 0) {
                if (errno == EINTR) continue;
                if (first) return fallback(fd);
                return log(true);
            }
            first = false;
            const char* p = buffer;
            for (int i = 0; i < n; ++i) {
                Record row;
                std::memcpy(&row, p, sizeof(row));
                const char* item = p;
                p += row.length;
                if (!(row.returned.commonattr & ATTR_CMN_NAME)) { log(true); continue; }
                const char* name = item + offsetof(Record, name) + row.name.attr_dataoffset;
                const char* data = item + sizeof(row) + (extra ? 8 : 0);
                if (row.error || !(row.returned.commonattr & ATTR_CMN_OBJTYPE)) {
                    stat_entry(fd, name);
                } else if (row.type == VDIR) {
                    uint32_t flags = 0;
                    if (row.returned.dirattr & ATTR_DIR_MOUNTSTATUS)
                        std::memcpy(&flags, data, sizeof(flags));
                    if (flags & (DIR_MNTSTATUS_MNTPOINT | DIR_MNTSTATUS_TRIGGER)) log(false, name);
                    else folder(name);
                } else if (row.type == VREG) {
                    if ((row.returned.fileattr & attrs.fileattr) != attrs.fileattr ||
                        (row.returned.commonattr & extra) != extra) {
                        stat_entry(fd, name);
                        continue;
                    }
                    if (!scope.apparent) {
                        // Darwin packs the off_t immediately after the 4-byte link count.
                        // Only multiply linked files need a device and inode lookup.
                        uint32_t links;
                        std::memcpy(&links, data, sizeof(links));
                        if (links > 1) {
                            stat_entry(fd, name);
                            continue;
                        }
                        data += sizeof(links);
                    }
                    off_t size;
                    std::memcpy(&size, data, sizeof(size));
                    account(name, size);
                    if (bundle) {
                        uint32_t access[2];
                        std::memcpy(access, item + sizeof(row), sizeof(access));
                        off_t length = size;
                        if (!scope.apparent) std::memcpy(&length, data + sizeof(size), sizeof(length));
                        bundle->file(fd, name, size, length, access[0], access[1]);
                    }
                } else {
                    log(false, name);
                }
            }
        }
    }
};

void walk(Scan& scan, const std::wstring& root) {
    scan.stack.push_back(ws2s(root));
    const size_t prefix = scan.stack.back().size() + (root.back() == L'/' ? 0 : 1);
    while (!scan.stack.empty() && !scan.stopped()) {
        scan.base = std::move(scan.stack.back());
        scan.stack.pop_back();
        ++scan.result.stats.dirs;
        int fd = open_directory(scan.base);
        if (scan.base.back() != '/') scan.base += '/';
        if (fd < 0) {
            scan.log(true);
            continue;
        }
        if (scan.bundle) scan.bundle->enter(scan.base.substr(prefix));
        scan.read_directory(fd);
        close(fd);
    }
}
} // namespace

void inspect_app(Detail& result) {
    ScanResult out;
    ScanScope scope(result.apparent_size);
    Scan scan(out, scope, 0, nullptr, &result.cancel);
    Bundle bundle;
    scan.bundle = &bundle;
    walk(scan, result.path);
    result.total = out.stats.size;
    result.partial = out.stats.errors != 0;
    bundle.finish(result);
}

ScanResult ScanScope::finish(int top_n) {
    ScanResult result;
    Scan scan(result, *this, top_n, nullptr, nullptr);
    for (auto& volume : links) {
        for (auto& item : volume.second) {
            if (g_interrupted) return result;
            const auto& link = item.second;
            if (!link.owner || link.owner->size < 0) continue;
            link.owner->size += link.size;
            ++link.owner->files;
            if (!link.path.empty()) {
                size_t prefix = top_n ? link.path.rfind('/') + 1 : 0;
                scan.base.assign(link.path, 0, prefix);
                scan.account(link.path.c_str() + prefix, link.size);
            }
        }
    }
    return result;
}

void accumulate_dir_size(ScanResult& result, const std::wstring& root, int top_n,
                         ScanScope& scope, DirEntry& owner) {
    Scan scan(result, scope, top_n, nullptr, nullptr);
    scan.owner = &owner;
    walk(scan, root);
}

ScanResult get_dir_size(ScanScope& scope, const std::wstring& root, int top_n,
                        std::vector<DirEntry>* children, const std::atomic<bool>* cancel,
                        std::vector<DirEntry>* direct_files, DirEntry* owner) {
    ScanResult result;
    Scan scan(result, scope, top_n, children, cancel);
    scan.owner = owner;
    scan.direct_files = children ? direct_files : nullptr;
    walk(scan, root);
    std::sort_heap(result.top_files.begin(), result.top_files.end(), smaller_first);
    return result;
}
