#ifndef SPACEMAP_TYPES_H
#define SPACEMAP_TYPES_H

#include <string>
#include <vector>
#include <unordered_map>
#include <atomic>
#ifdef _WIN32
#include <Windows.h>
#endif

enum class Background { Unknown, Dark, Light };

struct CliOptions {
    int workers;
    int top_n;
    std::string sort_mode;
    bool interactive;
    bool no_color;
    bool verbose;
    bool show_all;
    bool ansi_available;
    bool apparent_size = false;
    std::string output_file;
    std::wstring target_path;

    CliOptions()
        : workers(0), top_n(0), sort_mode("size"),
          interactive(false), no_color(false), verbose(false), show_all(false), ansi_available(false) {}
};

struct ScanStats {
    long long size = 0;
    unsigned long long files = 0;
    unsigned long long dirs = 0;
    unsigned long long skipped = 0;
    unsigned long long errors = 0;
};

struct FileInfo {
    std::wstring path;
    long long size;
};

struct DirEntry {
    std::wstring name;
    bool is_file = false;
    std::atomic<bool> partial{false};
    std::atomic<long long> size{0};
    std::atomic<unsigned long long> files{0};
    std::atomic<unsigned long long> dirs{0};

    DirEntry() = default;
    DirEntry(const DirEntry& o) : name(o.name) { copy_stats(o); }
    DirEntry(DirEntry&& o) noexcept : name(std::move(o.name)) { copy_stats(o); }
    DirEntry& operator=(const DirEntry& o) {
        name = o.name;
        copy_stats(o);
        return *this;
    }
    DirEntry& operator=(DirEntry&& o) noexcept {
        name = std::move(o.name);
        copy_stats(o);
        return *this;
    }

private:
    void copy_stats(const DirEntry& o) noexcept {
        is_file = o.is_file;
        partial.store(o.partial.load(std::memory_order_relaxed), std::memory_order_relaxed);
        size.store(o.size.load(std::memory_order_relaxed), std::memory_order_relaxed);
        files.store(o.files.load(std::memory_order_relaxed), std::memory_order_relaxed);
        dirs.store(o.dirs.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
};

struct FileTypeStats {
    std::string category;
    long long total_size = 0;
    unsigned long long count = 0;
};

struct ScanResult {
    ScanStats stats;
    std::vector<FileInfo> top_files;
    std::vector<FileTypeStats> file_types;
    void count_type(const std::string& ext, long long size);
    std::vector<std::wstring> skipped_dirs;
    std::vector<std::wstring> error_dirs;

    static const size_t MAX_LOGGED_DIRS = 1000;
};

#endif
