// Compile the normal interactive browser with deterministic test inputs.
// No fixture code or test environment variables are linked into map.
#include "scanner.h"
#include "macos/detail.h"
#include <sys/mount.h>
#include <cstdio>
#include <spawn.h>
#include <unistd.h>

static ScanResult controlled_scan(ScanScope& scope, const std::wstring& path, int n,
                                  std::vector<DirEntry>* children,
                                  const std::atomic<bool>* cancel,
                                  std::vector<DirEntry>* files = nullptr, DirEntry* owner = nullptr) {
    if (!children && !n)
        while (!*cancel && !access("../hold-scan", F_OK)) usleep(1000);
    return get_dir_size(scope, path, n, children, cancel, files, owner);
}

// Keep the child alive across several keystrokes, without opening any windows.
static int record_action(pid_t* pid, const char*, const posix_spawn_file_actions_t* io,
                         const posix_spawnattr_t* attr, char* const args[], char* const env[]) {
    char sleep[] = "/bin/sleep", duration[] = "1";
    char* stub[] = {sleep, duration, nullptr};
    int rc = posix_spawn(pid, sleep, io, attr, stub, env);
    if (!rc) fprintf(stderr, "REQUEST %s %s\n", args[1], args[2]);
    return rc;
}

static std::vector<Snapshot> test_snapshots(const std::wstring& path) {
    struct statfs fs;
    if (access("../recent", F_OK) || statfs(".", &fs)) return {};
    return {{path + L"/../recent", L"recent", fs.f_mntfromname},
            {path + L"/../older", L"older", fs.f_mntfromname}};
}

static void controlled_compare(Detail& result, const Snapshot& snapshot, int workers) {
    if (snapshot.date == L"older")
        while (!result.cancel && !access("../hold-history", F_OK)) usleep(1000);
    compare_snapshot(result, snapshot, workers);
}

#define local_snapshots test_snapshots
#define compare_snapshot controlled_compare
#define posix_spawn record_action
#define get_dir_size controlled_scan
#include "../macos/terminal.cpp"
