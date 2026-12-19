// Compile the normal interactive browser with deterministic test inputs.
// No fixture code or test environment variables are linked into map.
#include "scanner.h"
#include <cstdio>
#include <spawn.h>
#include <unistd.h>

static ScanResult controlled_scan(const std::wstring& path, int n,
                                  std::vector<DirEntry>* children,
                                  const std::atomic<bool>* cancel,
                                  std::vector<DirEntry>* files = nullptr) {
    if (!children && !n)
        while (!*cancel && !access("../hold-scan", F_OK)) usleep(1000);
    return get_dir_size(path, n, children, cancel, files);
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

#define posix_spawn record_action
#define get_dir_size controlled_scan
#include "../macos/terminal.cpp"
