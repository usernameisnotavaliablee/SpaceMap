#include "detail.h"
#include "scanner.h"
#include <fts.h>
#include <fcntl.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstring>

bool app_name(const std::wstring& name) {
    size_t n = name.size();
    return n > 4 && name[n-4] == '.' && (name[n-3] == 'a' || name[n-3] == 'A')
        && (name[n-2] == 'p' || name[n-2] == 'P') && (name[n-1] == 'p' || name[n-1] == 'P');
}

namespace {
enum Part { Frameworks, Resources, Executables, Localizations, Plugins, Other, Count };
const wchar_t* labels[] = {L"Frameworks", L"Resources", L"Executables", L"Localizations",
                           L"Plug-ins", L"Other"};

Part classify(const FTSENT& e) {
    if (e.fts_level == 0) return Other;
    Part parent = (Part)e.fts_parent->fts_number;
    const char* name = e.fts_name;
    if (e.fts_namelen > 6 && !strcmp(name + e.fts_namelen - 6, ".lproj")) return Localizations;
    if (parent != Other) return parent;
    if (!strcmp(name, "Frameworks")) return Frameworks;
    if (!strcmp(name, "Resources")) return Resources;
    if (!strcmp(name, "MacOS")) return Executables;
    if (!strcmp(name, "PlugIns")) return Plugins;
    return Other;
}

struct Slices {
    long long arm = 0, intel = 0;
    int files = 0;
};

// Universal binaries store the table in big endian. Validate each range and
// inner Mach-O header before counting anything (Java classes share FAT_MAGIC).
template<class Arch>
void read_table(int fd, uint64_t bytes, unsigned count, Slices& total) {
    Arch table[32];
    if (count < 2 || count > 32) return;
    const size_t length = count * sizeof(Arch);
    if (pread(fd, table, length, sizeof(fat_header)) != (ssize_t)length) return;
    Slices found;
    uint64_t offsets[32], ends[32];
    for (unsigned i = 0; i < count; ++i) {
        const auto& a = table[i];
        uint64_t start = sizeof(a.offset) == 8 ? __builtin_bswap64(a.offset) : __builtin_bswap32(a.offset);
        uint64_t size = sizeof(a.size) == 8 ? __builtin_bswap64(a.size) : __builtin_bswap32(a.size);
        if (start < length + sizeof(fat_header) || start > bytes ||
            size < sizeof(mach_header) || size > bytes - start) return;
        for (unsigned j = 0; j < i; ++j)
            if (start < ends[j] && start + size > offsets[j]) return;
        offsets[i] = start;
        ends[i] = start + size;
        cpu_type_t type = __builtin_bswap32(a.cputype);
        if (type != CPU_TYPE_ARM64 && type != CPU_TYPE_X86_64) continue;
        mach_header_64 h;
        if (size < sizeof(h) || pread(fd, &h, sizeof(h), start) != sizeof(h) ||
            h.magic != MH_MAGIC_64 || h.cputype != type || h.sizeofcmds > size - sizeof(h)) return;
        (type == CPU_TYPE_ARM64 ? found.arm : found.intel) += size;
    }
    if (!found.arm && !found.intel) return;
    ++total.files;
    total.arm += found.arm;
    total.intel += found.intel;
}

void inspect_binary(const FTSENT& e, Slices& slices) {
    const auto& st = *e.fts_statp;
    if (st.st_size < 2 * (off_t)sizeof(mach_header_64) || (st.st_flags & SF_DATALESS)) return;
    const char* ext = strrchr(e.fts_name, '.');
    if (!(st.st_mode & 0111) && e.fts_parent->fts_number != Executables &&
        (!ext || (strcmp(ext, ".dylib") && strcmp(ext, ".so") && strcmp(ext, ".node")))) return;
    int fd = open(e.fts_path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return;
    fat_header h;
    if (pread(fd, &h, sizeof(h), 0) == sizeof(h)) {
        unsigned count = __builtin_bswap32(h.nfat_arch);
        if (h.magic == FAT_CIGAM) read_table<fat_arch>(fd, st.st_size, count, slices);
        if (h.magic == FAT_CIGAM_64) read_table<fat_arch_64>(fd, st.st_size, count, slices);
    }
    close(fd);
}
} // namespace

void inspect_app(Detail& result) {
    std::string root = ws2s(result.path);
    char* paths[] = {&root[0], nullptr};
    FTS* tree = fts_open(paths, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, nullptr);
    if (!tree) { result.partial = true; return; }
    long long parts[Count] = {};
    Slices slices;
    while (!result.cancel && !g_interrupted) {
        errno = 0;
        FTSENT* e = fts_read(tree);
        if (!e) { if (errno) result.partial = true; break; }
        switch (e->fts_info) {
            case FTS_D: e->fts_number = classify(*e); break;
            case FTS_F:
                if (!e->fts_level) { result.partial = true; break; }
                parts[e->fts_parent->fts_number] += e->fts_statp->st_size;
                result.total += e->fts_statp->st_size;
                inspect_binary(*e, slices);
                break;
            case FTS_DNR: case FTS_ERR: case FTS_NS: result.partial = true; break;
        }
    }
    fts_close(tree);
    for (int i = 0; i < Count; ++i)
        if (parts[i]) result.row(labels[i], parts[i]);
    std::sort(result.rows.begin(), result.rows.end(),
              [](const DirEntry& a, const DirEntry& b) { return a.size > b.size; });
    result.summary = L"App breakdown";
    if (slices.files) {
        result.slices = (int)result.rows.size();
        result.row(L"Universal (" + std::to_wstring(slices.files) + L")", 0);
        if (slices.arm) result.row(L"arm64", slices.arm);
        if (slices.intel) result.row(L"x86_64", slices.intel);
    }
}
