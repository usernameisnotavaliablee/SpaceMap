#ifndef SPACEMAP_TUI_H
#define SPACEMAP_TUI_H

#include "types.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <thread>
#include <atomic>
#include <mutex>
#ifdef _WIN32
#include <Windows.h>

// Forward declaration — defined in scanner.h/scanner.cpp
extern std::atomic<bool> g_interrupted;

struct TuiState {
    std::wstring current_path;
    std::vector<DirEntry> entries;
    int selected_index;
    int scroll_offset;
    int viewport_height;
    int viewport_width;
    std::vector<std::wstring> breadcrumb;
    std::atomic<bool> running;
    std::unordered_map<std::wstring, ScanResult> scan_cache;
    std::mutex mtx;
    int top_n;
    std::vector<std::wstring> path_stack;
    bool sort_by_size;
    std::atomic<bool> show_top_files;
    std::vector<FileInfo> top_files_list;
    std::atomic<bool> scanning;
    std::atomic<bool> scan_active;   // separate signal for scan thread lifecycle
    std::atomic<bool> top_files_active; // signal for top files thread
    std::thread scan_thread;
    std::atomic<bool> top_files_loading;
    std::thread top_files_thread;
    int tip_start = 0;                       // 贴士轮换起始下标
    std::atomic<long long> scan_start_ms;    // 本次扫描开始时刻(ms)，用于贴士轮换计时

    TuiState() : selected_index(0), scroll_offset(0),
                 viewport_height(25), viewport_width(80),
                 running(true), top_n(20),
                 sort_by_size(true), show_top_files(false), scanning(false),
                 scan_active(false), top_files_active(false), top_files_loading(false),
                 scan_start_ms(0) {}

    ~TuiState() {
        running = false;
        scan_active = false;
        top_files_active = false;
        g_interrupted.store(true);
        if (scan_thread.joinable()) scan_thread.join();
        if (top_files_thread.joinable()) top_files_thread.join();
    }
};

void tui_run(const std::wstring& initial_path, int top_n);
#else
struct Detail;
struct TuiState {
    const Detail* detail = nullptr;
    bool has_history = false;
    bool apparent_size = false;
    bool partial = false;
    bool unreadable = false;
    bool color = true;
    Background background = Background::Unknown;
    int tip_start = 0;
    long long scan_start_ms = 0;
    long long total_size = 0, max_size = 1;
    int total_dirs = 0;
    size_t file_count = 0;
    int completed = 0;
    bool redraw = true;
    std::wstring notice;
};

void tui_render_vt(TuiState& state, int width, int height, int selected, int& scroll,
                   const std::wstring& breadcrumb, bool show_top, bool scanning,
                   bool loading, const std::vector<const DirEntry*>& entries,
                   const std::vector<FileInfo>& top_files);
int tui_run(const CliOptions& opts);
int offer_interactive(const CliOptions& opts);
#endif

#endif
