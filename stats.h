#ifndef SPACEMAP_STATS_H
#define SPACEMAP_STATS_H

#include "types.h"
#include <vector>

std::vector<FileTypeStats> aggregate_file_types(
    const std::vector<ScanResult>& results);

std::vector<FileInfo> merge_top_files(
    const std::vector<ScanResult>& results, int top_n);

#endif
