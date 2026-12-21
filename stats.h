#ifndef SPACEMAP_STATS_H
#define SPACEMAP_STATS_H

#include "types.h"
#include <vector>

#ifdef _WIN32
#include <algorithm>

// Preserve Windows ordering for ties. Build a path only for a qualifying file.
template<class MakePath>
void track_top_file(std::vector<FileInfo>& top, int limit, long long size, MakePath path) {
    if (limit <= 0) return;
    if ((int)top.size() < limit) {
        top.push_back({path(), size});
        if ((int)top.size() == limit)
            std::sort(top.begin(), top.end(),
                      [](const FileInfo& a, const FileInfo& b) { return a.size > b.size; });
    } else if (size > top.back().size) {
        top.back() = {path(), size};
        for (int i = limit - 1; i > 0 && top[i].size > top[i - 1].size; --i)
            std::swap(top[i], top[i - 1]);
    }
}
#endif

std::vector<FileTypeStats> aggregate_file_types(
    const std::vector<ScanResult>& results);

std::vector<FileInfo> merge_top_files(
    std::vector<ScanResult>&& results, int top_n);

#endif
