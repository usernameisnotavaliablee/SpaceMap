// Compile the normal interactive browser with deterministic test inputs.
// No fixture code or test environment variables are linked into map.
#include "scanner.h"
#include <unistd.h>

static ScanResult controlled_scan(const std::wstring& path, int n,
                                  std::vector<DirEntry>* children,
                                  const std::atomic<bool>* cancel,
                                  std::vector<DirEntry>* files = nullptr) {
    if (!children && !n)
        while (!*cancel && !access("../hold-scan", F_OK)) usleep(1000);
    return get_dir_size(path, n, children, cancel, files);
}

#define get_dir_size controlled_scan
#include "../macos/terminal.cpp"
