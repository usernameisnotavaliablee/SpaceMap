#pragma once

#include "types.h"
#include <memory>
#include <mutex>

struct LevelSizes {
    long long direct = 0;
    std::vector<DirEntry> dirs;
};

// A timeline visit owns its baseline independently of any one snapshot job.
struct HistoryBaseline {
    std::once_flag once;
    std::atomic<bool> cancel{false};
    bool valid = false;
    LevelSizes sizes;
};

// Written by one background job. The UI reads the result only after ready.
struct Detail {
    bool apparent_size = false;
    std::atomic<bool> cancel{false}, ready{false};
    std::wstring path, summary;
    std::vector<DirEntry> rows;
    long long total = 0;
    int slices = -1;
    std::shared_ptr<HistoryBaseline> live;
    int history = -1;
    std::vector<long long> changes;
    bool partial = false;

    void stop() {
        cancel = true;
        if (live) live->cancel = true;
    }

    void row(const std::wstring& name, long long bytes) {
        rows.emplace_back();
        rows.back().name = name;
        rows.back().size = bytes;
    }
};

bool app_name(const std::wstring& name);
void inspect_app(Detail& result);

struct Snapshot {
    std::wstring path, date;
    std::string source;
};
std::vector<Snapshot> local_snapshots(const std::wstring& path);
void compare_snapshot(Detail& result, const Snapshot& snapshot, int workers);
