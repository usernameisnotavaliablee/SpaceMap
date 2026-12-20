#include "detail.h"
#include "scanner.h"
#include <dispatch/dispatch.h>
#include <sys/mount.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cstring>
#include <map>

namespace {
// macOS reports the source as com.apple.TimeMachine.YYYY-MM-DD-HHMMSS.local@/dev/...
std::string timestamp(const char* source, const char* device) {
    static const char prefix[] = "com.apple.TimeMachine.";
    if (strncmp(source, prefix, sizeof(prefix) - 1)) return {};
    source += sizeof(prefix) - 1;
    for (int i = 0; i < 17; ++i) {
        if (i == 4 || i == 7 || i == 10) {
            if (source[i] != '-') return {};
        } else if (source[i] < '0' || source[i] > '9') return {};
    }
    const char* suffix = source + 17;
    if (!strncmp(suffix, ".local", 6)) suffix += 6;
    if (*suffix != '@' || strcmp(suffix + 1, device)) return {};
    return std::string(source, 10) + " " + std::string(source + 11, 2) + ":" +
           std::string(source + 13, 2) + ":" + std::string(source + 15, 2);
}

bool readable(const std::string& path, const char* source) {
    int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW_ANY);
    if (fd < 0) return false;
    struct statfs volume;
    bool ok = !fstatfs(fd, &volume) && !strcmp(volume.f_mntfromname, source);
    close(fd);
    return ok;
}

struct Pair {
    long long before = 0, now = 0;
    bool incomplete = false;
};

using Sizes = std::map<std::wstring, Pair>;

// Only collect per-directory totals, including small, new and removed entries.
// A root read failure must never show up as mass deletion or growth.
bool measure(const std::atomic<bool>& cancel, const std::wstring& path, int workers, LevelSizes& out,
             bool apparent) {
    ScanScope scope(apparent);
    auto& dirs = out.dirs;
    auto direct = get_dir_size(scope, path, 0, &dirs, &cancel).stats;
    if (direct.errors || cancel || g_interrupted) return false;
    out.direct = direct.size;
    auto* entries = dirs.data();
    size_t n = dirs.size();
    std::atomic<size_t> index{0};
    auto* next = &index;
    auto* shared = &scope;
    dispatch_apply(worker_count_for((int)n, workers),
                   dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t) {
        while (!cancel && !g_interrupted) {
            size_t i = next->fetch_add(1);
            if (i >= n) break;
            auto& e = entries[i];
            auto stats = get_dir_size(*shared, join_path(path, e.name.c_str()), 0,
                                      nullptr, &cancel, nullptr, &e).stats;
            e.size = stats.errors ? -1 : stats.size;
        }
    });
    if (cancel || g_interrupted) return false;
    scope.finish();
    return true;
}

void collect(Detail& result, const LevelSizes& data, bool live, Sizes& sizes) {
    if (live) result.total = data.direct;
    auto& files = sizes[L"[Files here]"];
    (live ? files.now : files.before) = data.direct;
    for (const auto& e : data.dirs) {
        auto& pair = sizes[e.name + L"/"];
        if (e.size < 0) { pair.incomplete = result.partial = true; continue; }
        (live ? pair.now : pair.before) = e.size;
        if (live) result.total += e.size;
    }
}
} // namespace

std::vector<Snapshot> local_snapshots(const std::wstring& path) {
    // Inspect the kernel's cached mount table only. No tmutil, mounting or prompts.
    std::vector<Snapshot> snapshots;
    int n = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (n <= 0) return snapshots;
    std::vector<struct statfs> mounts(n);
    n = std::min(n, getfsstat(mounts.data(), n * sizeof(struct statfs), MNT_NOWAIT));
    struct statfs live;
    std::string relative;
    for (int i = 0; i < n; ++i) {
        const auto& m = mounts[i];
        if (!(m.f_flags & MNT_RDONLY) || strcmp(m.f_fstypename, "apfs") ||
            strncmp(m.f_mntfromname, "com.apple.TimeMachine.", 22)) continue;
        if (relative.empty()) {
            relative = ws2s(path);
            if (statfs(relative.c_str(), &live) || strncmp(live.f_mntfromname, "/dev/", 5)) break;
            std::string root = live.f_mntonname;
            if (relative == root) relative = "/";
            else if (relative.compare(0, root.size() + 1, root + "/") == 0)
                relative.erase(0, root.size());
            else if (root != "/" && root != "/System/Volumes/Data") break;
        }
        auto date = timestamp(m.f_mntfromname, live.f_mntfromname);
        if (date.empty()) continue;
        auto folder = m.f_mntonname + relative;
        if (readable(folder, m.f_mntfromname))
            snapshots.push_back({utf8_to_wstring(folder), utf8_to_wstring(date), m.f_mntfromname});
    }
    std::sort(snapshots.begin(), snapshots.end(),
              [](const Snapshot& a, const Snapshot& b) { return a.date > b.date; });
    return snapshots;
}

void compare_snapshot(Detail& result, const Snapshot& snapshot, int workers) {
    LevelSizes past;
    result.summary = L"Comparison unavailable";
    const auto folder = ws2s(snapshot.path);
    if (result.cancel || !readable(folder, snapshot.source.c_str())) return;
    auto& live = *result.live;
    std::call_once(live.once, [&] {
        live.valid = measure(live.cancel, result.path, workers, live.sizes, result.apparent_size);
    });
    if (!live.valid || result.cancel || !measure(result.cancel, snapshot.path, workers, past, result.apparent_size) ||
        !readable(folder, snapshot.source.c_str())) return;
    Sizes sizes;
    collect(result, past, false, sizes);
    collect(result, live.sizes, true, sizes);
    result.summary = snapshot.date + L" → now";
    using Change = std::pair<long long, Sizes::const_iterator>;
    std::vector<Change> changed;
    for (auto it = sizes.cbegin(); it != sizes.cend(); ++it) {
        auto& pair = it->second;
        if (!pair.incomplete && pair.now != pair.before)
            changed.emplace_back(pair.now - pair.before, it);
    }
    std::stable_sort(changed.begin(), changed.end(),
                     [](const Change& a, const Change& b) { return a.first > b.first; });
    for (const auto& change : changed) {
        result.row(change.second->first, change.second->second.now);
        result.changes.push_back(change.first);
    }
    if (changed.empty() && !result.partial) result.summary += L"  No changes";
}
