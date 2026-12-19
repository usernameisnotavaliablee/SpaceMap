#pragma once

#include "types.h"
#include <memory>

struct LevelSizes;

// Written by one background job. The UI reads the result only after ready.
struct Detail {
    std::atomic<bool> cancel{false}, ready{false};
    std::wstring path, summary;
    std::vector<DirEntry> rows;
    long long total = 0;
    int slices = -1;
    std::shared_ptr<LevelSizes> live;
    int history = -1;
    std::vector<long long> changes;
    bool partial = false;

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
