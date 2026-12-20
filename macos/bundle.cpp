#include "bundle.h"
#include <fcntl.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cstring>

bool app_name(const std::wstring& name) {
    size_t n = name.size();
    return n > 4 && name[n-4] == '.' && (name[n-3] == 'a' || name[n-3] == 'A')
        && (name[n-2] == 'p' || name[n-2] == 'P') && (name[n-1] == 'p' || name[n-1] == 'P');
}

// Each path is relative to the selected app and ends in a slash. Classify
// once per directory, with .lproj taking precedence inside any component.
void Bundle::enter(const std::string& relative) {
    part = Other;
    framework.clear();
    for (size_t pos = 0; pos < relative.size();) {
        size_t end = relative.find('/', pos);
        auto name = relative.substr(pos, end - pos);
        pos = end + 1;
        if (name.size() > 6 && name.compare(name.size() - 6, 6, ".lproj") == 0)
            part = Localizations;
        if (part == Other) {
            if (name == "Frameworks") part = Frameworks;
            else if (name == "Resources") part = Resources;
            else if (name == "MacOS") part = Executables;
            else if (name == "PlugIns") part = Plugins;
        }
        // Foo.framework/Foo and Foo.framework/Versions/A/Foo may be 0644.
        if (name.size() > 10 && name.compare(name.size() - 10, 10, ".framework") == 0 &&
            (pos == relative.size() || (relative.compare(pos, 9, "Versions/") == 0 &&
             relative.find('/', pos + 9) == relative.size() - 1)))
            framework = name.substr(0, name.size() - 10);
    }
}

namespace {
using Slices = Bundle::Slices;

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

} // namespace

void Bundle::file(int parent, const char* name, long long size, long long length,
                  uint32_t mode, uint32_t flags) {
    parts[part] += size;
    // Mach-O offsets refer to the data fork, even for sparse or compressed files.
    if (length < 2 * (long long)sizeof(mach_header_64) || (flags & SF_DATALESS)) return;
    const char* ext = strrchr(name, '.');
    if (!(mode & 0111) && part != Executables && framework != name &&
        (!ext || (strcmp(ext, ".dylib") && strcmp(ext, ".so") && strcmp(ext, ".node")))) return;
    int fd = openat(parent, name, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return;
    fat_header h;
    if (pread(fd, &h, sizeof(h), 0) == sizeof(h)) {
        unsigned count = __builtin_bswap32(h.nfat_arch);
        if (h.magic == FAT_CIGAM) read_table<fat_arch>(fd, length, count, slices);
        if (h.magic == FAT_CIGAM_64) read_table<fat_arch_64>(fd, length, count, slices);
    }
    close(fd);
}

void Bundle::finish(Detail& result) const {
    const wchar_t* labels[] = {L"Frameworks", L"Resources", L"Executables", L"Localizations",
                               L"Plug-ins", L"Other"};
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
