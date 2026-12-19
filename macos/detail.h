#pragma once

#include "types.h"

// Written by one background job. The UI reads the result only after ready.
struct Detail {
    std::atomic<bool> cancel{false}, ready{false};
    std::wstring path, summary;
    std::vector<DirEntry> rows;
    long long total = 0;
    int slices = -1;
    bool partial = false;

    void row(const std::wstring& name, long long bytes) {
        rows.emplace_back();
        rows.back().name = name;
        rows.back().size = bytes;
    }
};

bool app_name(const std::wstring& name);
void inspect_app(Detail& result);
