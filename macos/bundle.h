#pragma once

#include "detail.h"
#include <cstdint>

// Optional consumer of the normal scanner's directory and file records.
struct Bundle {
    enum Part { Frameworks, Resources, Executables, Localizations, Plugins, Other, Count };
    struct Slices {
        long long arm = 0, intel = 0;
        int files = 0;
    } slices;
    long long parts[Count] = {};
    Part part = Other;
    std::string framework;

    void enter(const std::string& relative);
    void file(int parent, const char* name, long long size, long long length,
              uint32_t mode, uint32_t flags);
    void finish(Detail& result) const;
};
