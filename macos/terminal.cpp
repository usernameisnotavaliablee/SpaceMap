#include "tui.h"
#include "scanner.h"
#include "output.h"
#include "tips.h"
#include "detail.h"
#include <dispatch/dispatch.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <spawn.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <memory>

extern char** environ;

namespace {
long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Terminal {
    termios saved;
    struct sigaction previous_resize = {};
    bool active = false;
    bool fullscreen = false;

    bool enter(bool alternate = true) {
        if (!isatty(STDOUT_FILENO) || tcgetattr(STDIN_FILENO, &saved) != 0) return false;
        termios mode = saved;
        mode.c_lflag &= ~(ICANON | ECHO);
        mode.c_iflag &= ~IXON;
        // Deliver Ctrl+C as input only in the browser. SIGINT still interrupts.
        if (alternate) mode.c_cc[VINTR] = _POSIX_VDISABLE;
        mode.c_cc[VMIN] = 1;
        mode.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) != 0) return false;
        active = true;
        fullscreen = alternate;
        if (!fullscreen) return true;
        // Interrupt poll on resize so the next frame uses the new dimensions.
        struct sigaction resize = {};
        resize.sa_handler = [](int) {};
        sigemptyset(&resize.sa_mask);
        sigaction(SIGWINCH, &resize, &previous_resize);
        std::cout << "\x1b[?1049h\x1b[>1u\x1b[?25l\x1b[2J\x1b[H" << std::flush;
        return true;
    }

    ~Terminal() {
        if (!active) return;
        tcsetattr(STDIN_FILENO, TCSANOW, &saved);
        if (!fullscreen) return;
        sigaction(SIGWINCH, &previous_resize, nullptr);
        std::cout << "\x1b[0m\x1b[?25h\x1b[<u\x1b[?1049l" << std::flush;
    }
};

enum Key { idle = -1, up = 256, down, shift_up, shift_down, left, right, other,
           light_background, dark_background };

int read_byte(int timeout) {
    if (g_interrupted) return idle;
    pollfd input = {STDIN_FILENO, POLLIN, 0};
    int n = poll(&input, 1, timeout);
    if (n == 0 || (n < 0 && errno == EINTR)) return idle;
    if (n > 0 && !(input.revents & (POLLHUP | POLLERR | POLLNVAL))) {
        unsigned char ch;
        ssize_t bytes = read(STDIN_FILENO, &ch, 1);
        if (bytes == 1) return ch;
        if (bytes < 0 && (errno == EINTR || errno == EAGAIN)) return idle;
    }
    // A closing PTY may deliver EOF without SIGHUP. Cancel ongoing scans
    // even if the terminal vanished in the middle of an escape sequence.
    g_interrupted = true;
    return idle;
}

// Read an OSC reply as a single event, never as navigation or quit keys.
int background_reply() {
    std::string reply;
    const long long deadline = now_ms() + 60;
    for (;;) {
        int left = (int)(deadline - now_ms());
        if (left <= 0 || reply.size() >= 48) return idle;
        int ch = read_byte(left);
        if (ch == idle) return idle;
        if (ch == '\a') break;
        if (ch == 27) {
            if (read_byte(35) != '\\') return idle;
            break;
        }
        reply += (char)ch;
    }
    size_t pos = 0;
    if (reply.compare(0, 7, "11;rgb:") == 0) pos = 7;
    else if (reply.compare(0, 9, "4;-2;rgb:") == 0) pos = 9;
    else return idle;

    int rgb[3];
    for (int i = 0; i < 3; ++i) {
        size_t end = i == 2 ? reply.size() : reply.find('/', pos);
        if (end == std::string::npos || end <= pos || end - pos > 4) return idle;
        unsigned int value = 0, scale = 0;
        for (; pos < end; ++pos) {
            char c = reply[pos];
            if (c >= 'A' && c <= 'F') c += 'a' - 'A';
            if (c >= '0' && c <= '9') value = value * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') value = value * 16 + c - 'a' + 10;
            else return idle;
            scale = scale * 16 + 15;
        }
        rgb[i] = value * 255 / scale;
        ++pos;
    }
    return 299 * rgb[0] + 587 * rgb[1] + 114 * rgb[2] >= 128000
        ? light_background : dark_background;
}

int read_key(int timeout) {
    int ch = read_byte(timeout);
    if (ch != 27) return ch;
    int prefix = read_byte(35);
    if (prefix == idle) return 27;
    if (prefix == ']') return background_reply();
    if (prefix != '[' && prefix != 'O') return other;
    // CSI and application cursor sequences may arrive in separate reads.
    std::string params;
    while ((ch = read_byte(35)) >= 0x20 && ch < 0x40) {
        if (params.size() < 32) params += (char)ch;
    }
    // CSI-u encodes Ctrl, Super (Command) and Meta as modifiers 5, 9 and 33.
    if (ch == 'u') {
        if (params == "99;5" || params == "99;9" || params == "99;33") return 3;
        if (params == "27") return 27;
        if (params == "13") return '\r';
        if (params == "127") return 127;
    }
    // xterm sends CSI 1;2 A/B for Shift. Some terminals omit the default 1.
    if (params == "1;2" || params == ";2" || (prefix == 'O' && params == "2")) {
        if (ch == 'A') return shift_up;
        if (ch == 'B') return shift_down;
    }
    return ch == 'A' ? up : ch == 'B' ? down : ch == 'C' ? right : ch == 'D' ? left : other;
}

bool copy_path(const std::wstring& path) {
    // Send literal bytes via stdin. No quoting, shell expansion or trailing newline.
    std::string bytes = ws2s(path);
    FILE* pipe = popen("LC_ALL=en_US.UTF-8 /usr/bin/pbcopy", "w");
    if (!pipe) return false;
    fcntl(fileno(pipe), F_SETNOSIGPIPE, 1);
    bool ok = fwrite(bytes.data(), 1, bytes.size(), pipe) == bytes.size() && fflush(pipe) == 0;
    return pclose(pipe) == 0 && ok;
}

// Pass one absolute path as a single argument. Neither helper owns the TTY.
struct SystemAction {
    pid_t pid = 0;
    std::string active_path;
    std::vector<pid_t> retiring;

    bool start(const char* tool, const char* flag, const std::wstring& target, bool replace = false) {
        reap(); // The previous process may have exited while poll waited for a key.
        std::string path = ws2s(target);
        if (pid && path == active_path) return true;
        char* args[] = {const_cast<char*>(tool), const_cast<char*>(flag), &path[0], nullptr};
        posix_spawn_file_actions_t io;
        if (posix_spawn_file_actions_init(&io)) return false;
        pid_t child = 0;
        bool ok = !posix_spawn_file_actions_addopen(&io, 0, "/dev/null", O_RDWR, 0) &&
                  !posix_spawn_file_actions_adddup2(&io, 0, 1) &&
                  !posix_spawn_file_actions_adddup2(&io, 0, 2) &&
                  !posix_spawn(&child, tool, &io, nullptr, args, environ);
        posix_spawn_file_actions_destroy(&io);
        if (!ok) return false;
        if (pid) {
            // Close our old preview, but let Finder finish an in-flight reveal.
            if (replace) kill(pid, SIGTERM);
            retiring.push_back(pid);
        }
        pid = child;
        active_path = std::move(path);
        return true;
    }

    bool reap() {
        retiring.erase(std::remove_if(retiring.begin(), retiring.end(), [](pid_t old) {
            pid_t result = waitpid(old, nullptr, WNOHANG);
            return result == old || (result < 0 && errno == ECHILD);
        }), retiring.end());
        if (!pid) return false;
        int status = 0;
        pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == 0 || (result < 0 && errno == EINTR)) return false;
        pid = 0;
        return result < 0 || (WIFEXITED(status) && WEXITSTATUS(status) != 0);
    }
};

std::wstring breadcrumb(const std::wstring& path) {
    std::wstring text = L" /";
    for (size_t start = 1; start < path.size();) {
        size_t end = path.find(L'/', start);
        text += L" > " + path.substr(start, end - start);
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return text;
}

void restore_sizes(const std::wstring& path, std::vector<DirEntry>& entries, bool apparent) {
    std::wstring file = get_cache_path();
    if (!is_cache_valid(file, 86400)) return;
    std::vector<DirEntry> cached;
    std::vector<FileTypeStats> types;
    std::vector<FileInfo> top;
    ScanStats totals;
    double elapsed;
    std::wstring root;
    if (!load_cache(file, cached, totals.size, totals.files, totals.dirs,
                    totals.skipped, totals.errors, types, top, elapsed, root, apparent) ||
        root != path || totals.errors) return; // The cache lacks per-folder error flags.
    std::unordered_map<std::wstring, const DirEntry*> sizes;
    for (const auto& e : cached) sizes.emplace(e.name, &e);
    for (auto& e : entries) {
        auto it = sizes.find(e.name);
        if (it != sizes.end()) e = *it->second;
    }
}

// A scan publishes its immutable list once, then updates only atomic counters.
// A cancelled scan never owns the terminal, selection or the next directory.
struct Scan {
    std::atomic<bool> cancel{false};
    std::atomic<int> completed{-1};
    long long direct_size = 0;
    bool read_error = false;
    std::vector<DirEntry> entries, direct_files;
    std::vector<FileInfo> top;
    std::vector<Snapshot> history;

    void list(const std::wstring& path, int workers, bool initial, bool apparent) {
        ScanScope scope(apparent);
        auto direct = get_dir_size(scope, path, 0, &entries, &cancel, &direct_files).stats;
        direct_size = direct.size;
        read_error = direct.errors != 0;
        if (cancel || g_interrupted) return;
        if (initial) restore_sizes(path, entries, apparent);
        history = local_snapshots(path);
        int cached = 0;
        size_t last = 0;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].dirs > 0) ++cached;
            else last = i;
        }
        completed = cached;
        int count = worker_count_for((int)entries.size() - cached, workers);
        if (!count) return;
        std::atomic<size_t> next(0);
        auto* cursor = &next;
        auto* shared = &scope;
        dispatch_apply(count, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t) {
            while (!cancel && !g_interrupted) {
                size_t i = cursor->fetch_add(1);
                if (i >= entries.size()) break;
                DirEntry& e = entries[i];
                if (e.dirs > 0) continue;
                auto stats = get_dir_size(*shared, join_path(path, e.name.c_str()), 0,
                                          nullptr, &cancel, nullptr, &e).stats;
                if (cancel || g_interrupted) break;
                e.size = stats.size;
                e.partial = stats.errors != 0;
                e.files = stats.files;
                e.dirs = stats.dirs;
                if (i != last) ++completed;
            }
        });
        if (cancel || g_interrupted) return;
        scope.finish();
        ++completed; // Publish the final sorted view only after hard-link attribution.
    }

    bool done() const {
        int n = completed;
        return n >= 0 && n == (int)entries.size();
    }
};

struct Browser {
    const CliOptions& opts;
    dispatch_group_t work = dispatch_group_create();
    std::shared_ptr<Scan> current, top;
    std::shared_ptr<Detail> detail;
    int detail_index = 0, detail_scroll = 0;
    std::unordered_map<std::wstring, std::shared_ptr<Scan>> cache;
    std::wstring path, trail, reselect;
    bool reselect_file = false;
    SystemAction preview, finder;
    // The scan owns the rows. Sort pointers without copying names on each refresh.
    std::vector<const DirEntry*> visible;
    DirEntry pinned_file;
    TuiState frame;
    int selected = 0, scroll = 0, top_selected = 0, top_scroll = 0;
    int width = 0, height = 0;
    bool by_size, show_all;
    long long notice_until = 0;

    explicit Browser(const CliOptions& options)
        : opts(options), by_size(opts.sort_mode != "name"), show_all(opts.show_all) {
        frame.color = opts.ansi_available;
        frame.apparent_size = opts.apparent_size;
        if (frame.color) {
            frame.background = background_hint();
            // iTerm2's default background is palette index -2. Other terminals
            // can report it via OSC 11. Do not delay drawing while waiting.
            const char* program = std::getenv("TERM_PROGRAM");
            bool iterm = program && !std::getenv("TMUX") &&
                         (!std::strcmp(program, "iTerm.app") || !std::strcmp(program, "iTerm2"));
            std::cout << (iterm ? "\x1b]4;-2;?\x1b\\" : "\x1b]11;?\x1b\\") << std::flush;
        }
        open_dir(opts.target_path);
    }

    ~Browser() {
        if (preview.pid) kill(preview.pid, SIGTERM);
        if (detail) detail->stop();
        if (current) current->cancel = true;
        if (top) top->cancel = true;
        // Only self-contained scans can outlive a slow/unresponsive volume.
        dispatch_group_wait(work, dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC));
        dispatch_release(work);
    }

    void remember_selection() {
        if (visible.empty()) return;
        reselect = visible[selected]->name;
        reselect_file = visible[selected]->is_file;
    }

    void open_dir(std::wstring target, bool fresh = false) {
        bool initial = !current;
        if (!fresh) reselect.clear();
        else if (reselect.empty()) remember_selection();
        if (current) {
            if (!fresh && current->done()) cache[path] = current;
            else current->cancel = true;
        }
        if (fresh) {
            // A changed subtree also makes its ancestors' totals stale.
            auto contains = [](const std::wstring& parent, const std::wstring& child) {
                return parent == L"/" || (child.compare(0, parent.size(), parent) == 0 &&
                       (child.size() == parent.size() || child[parent.size()] == L'/'));
            };
            for (auto it = cache.begin(); it != cache.end();) {
                if (contains(path, it->first) || contains(it->first, path)) it = cache.erase(it);
                else ++it;
            }
        }
        path = std::move(target);
        trail = breadcrumb(path);
        selected = scroll = 0;
        visible.clear();
        frame.completed = -1;
        frame.total_dirs = 0;
        frame.file_count = 0;
        frame.has_history = false;
        frame.partial = frame.unreadable = false;
        frame.total_size = 0;
        frame.scan_start_ms = now_ms();
        frame.tip_start = tips_random_start();
        auto it = cache.find(path);
        if (it != cache.end()) {
            current = it->second;
            return;
        }
        auto job = std::make_shared<Scan>();
        current = job;
        std::wstring root = path;
        int workers = opts.workers;
        bool apparent = opts.apparent_size;
        dispatch_group_async(work, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            job->list(root, workers, initial, apparent);
        });
    }

    void show_top() {
        auto job = std::make_shared<Scan>();
        top = job;
        top_selected = top_scroll = 0;
        int n = opts.top_n > 0 ? opts.top_n : 20;
        bool apparent = opts.apparent_size;
        std::wstring root = path;
        dispatch_group_async(work, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            ScanScope scope(apparent);
            auto result = get_dir_size(scope, root, n, nullptr, &job->cancel);
            job->read_error = result.stats.errors != 0;
            job->top = std::move(result.top_files);
            job->completed = 0;
        });
    }

    void show_app() {
        if (visible.empty() || visible[selected]->is_file || !app_name(visible[selected]->name))
            return notify(L"Select an .app folder");
        auto job = std::make_shared<Detail>();
        job->apparent_size = opts.apparent_size;
        job->path = join_path(path, visible[selected]->name.c_str());
        detail = job;
        detail_index = detail_scroll = 0;
        dispatch_group_async(work, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            inspect_app(*job);
            job->ready = true;
        });
    }

    void show_history(int index) {
        if (!current->done() || index >= (int)current->history.size()) return;
        if (index < 0) {
            detail->stop();
            detail.reset();
            return;
        }
        if (detail) detail->cancel = true;
        auto job = std::make_shared<Detail>();
        job->apparent_size = opts.apparent_size;
        job->path = path;
        job->history = index;
        job->live = detail ? detail->live : std::make_shared<HistoryBaseline>();
        detail = job;
        detail_index = detail_scroll = 0;
        auto snapshot = current->history[index];
        int workers = opts.workers;
        dispatch_group_async(work, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            compare_snapshot(*job, snapshot, workers);
            job->ready = true;
        });
    }

    void refresh(int completed) {
        if (completed < 0) return;
        frame.completed = completed;
        frame.total_dirs = (int)current->entries.size();
        frame.total_size = current->direct_size;
        bool finished = completed == frame.total_dirs;
        frame.has_history = finished && !current->history.empty();
        frame.partial = current->read_error;
        frame.unreadable = current->read_error && current->entries.empty() && current->direct_files.empty();
        for (const auto& entry : current->entries) {
            frame.total_size += entry.size;
            if (entry.partial) frame.partial = true;
        }
        // Compare bytes only after all subtrees are counted. Individual files
        // are already in direct_size and must not be added to the total twice.
        const long long subtree_size = frame.total_size - current->direct_size;
        bool mixed = finished && (current->direct_size > subtree_size || current->entries.empty());
        frame.file_count = mixed ? current->direct_files.size() : 0;
        long long threshold = !finished || show_all ? 0 :
                              frame.file_count ? 1 : fold_threshold(current->entries);
        visible.clear();
        visible.reserve(current->entries.size() + frame.file_count);
        frame.max_size = 1;
        auto show = [&](const DirEntry& entry) {
            visible.push_back(&entry);
            frame.max_size = std::max(frame.max_size, entry.size.load(std::memory_order_relaxed));
        };
        auto remembered = [&](const DirEntry& entry) {
            return !reselect.empty() && entry.is_file == reselect_file && entry.name == reselect;
        };
        for (const auto& entry : current->entries) {
            if (entry.size >= threshold || entry.partial || remembered(entry)) show(entry);
        }
        auto& files = current->direct_files;
        if (mixed) {
            for (const auto& file : files) show(file);
        } else {
            // R already knows the direct files before subtrees finish. Keep
            // the selected one actionable even if the new split would hide it.
            if (reselect_file && !reselect.empty()) {
                auto it = std::find_if(files.begin(), files.end(), remembered);
                if (it != files.end()) {
                    pinned_file = *it; // The direct file list is released below.
                    show(pinned_file);
                    frame.file_count = 1;
                }
            }
            if (finished) std::vector<DirEntry>().swap(files);
        }
        if (finished || !by_size) {
            std::sort(visible.begin(), visible.end(), [&](const DirEntry* a, const DirEntry* b) {
                if (by_size && a->size != b->size) return a->size > b->size;
                return a->name < b->name;
            });
        }
        selected = std::max(0, std::min(selected, (int)visible.size() - 1));
        if (!reselect.empty()) {
            auto it = std::find_if(visible.begin(), visible.end(),
                                   [&](const DirEntry* e) { return remembered(*e); });
            if (it != visible.end()) selected = (int)(it - visible.begin());
            if (finished) reselect.clear();
        }
    }

    void draw(bool loading) {
        if (width < 26 || height < 10) {
            std::cout << "\x1b[2J\x1b[H" << ws2s(fit_columns(L"Resize terminal  Q: Quit", width))
                      << std::flush;
            frame.redraw = true;
            return;
        }
        static const std::vector<FileInfo> empty;
        if (detail) {
            TuiState panel = frame;
            panel.detail = detail.get();
            panel.partial = panel.unreadable = false;
            panel.total_size = loading ? 0 : detail->total;
            panel.file_count = 0;
            tui_render_vt(panel, width, height, detail_index, detail_scroll, breadcrumb(detail->path),
                          false, false, loading, visible, empty);
            frame.redraw = false;
            return;
        }
        bool dir_partial = frame.partial;
        if (top && !loading && top->read_error) frame.partial = true;
        tui_render_vt(frame, width, height, top ? top_selected : selected, top ? top_scroll : scroll,
                      trail, !!top, frame.completed < frame.total_dirs, loading, visible,
                      top && !loading ? top->top : empty);
        frame.partial = dir_partial;
    }

    void notify(std::wstring message) {
        frame.notice = std::move(message);
        notice_until = now_ms() + 1500;
    }

    void act_on_selection(int ch) {
        std::wstring target;
        if (top) {
            if (top->done() && !top->top.empty()) target = top->top[top_selected].path;
        } else if (!visible.empty()) {
            target = join_path(path, visible[selected]->name.c_str());
        }
        if (target.empty()) return notify(L"No selection");
        if (ch == 3) {
            notify(copy_path(target) ? L"Copied  " + display_text(target) : L"Copy failed");
        } else if (ch == ' ') {
            if (!top && !visible[selected]->is_file) return notify(L"Select a file");
            if (!preview.start("/usr/bin/qlmanage", "-p", target, true)) notify(L"Preview failed");
        } else if (!finder.start("/usr/bin/open", "-R", target)) notify(L"Finder failed");
    }

    void move_selection(int direction, int steps) {
        if ((detail && !detail->ready) || (top && !top->done())) return;
        int& index = detail ? detail_index : top ? top_selected : selected;
        int count = detail ? (int)detail->rows.size() : top ? (int)top->top.size() : (int)visible.size();
        // Count selectable rows only. Draw once, even when jumping across the
        // Universal section heading or scrolling beyond the viewport.
        for (int i = 0; i < steps; ++i) {
            int next = index + direction;
            if (detail && next == detail->slices) next += direction;
            if (next < 0 || next >= count) break;
            index = next;
        }
        if (!detail && !top && frame.completed < frame.total_dirs) remember_selection();
    }

    void key(int ch) {
        frame.notice.clear();
        switch (ch) {
            case up:         return move_selection(-1, 1);
            case down:       return move_selection(1, 1);
            case shift_up:   return move_selection(-1, 5);
            case shift_down: return move_selection(1, 5);
        }
        if (ch == left || ch == right) {
            if (detail && detail->history >= 0)
                show_history(detail->history + (ch == left ? 1 : -1));
            else if (ch == left && !detail && !top && frame.has_history) show_history(0);
            return;
        }
        if (detail) {
            if (ch == 'b' || ch == 'B' || ch == 127 || ch == 8) {
                detail->stop();
                detail.reset();
            }
            return;
        }
        if (ch == 3 || ch == ' ' || ch == 'o' || ch == 'O') {
            act_on_selection(ch);
        } else if (ch == 'r' || ch == 'R') {
            if (top) { top->cancel = true; top.reset(); }
            open_dir(path, true);
        } else if (top) {
            top->cancel = true;
            top.reset();
        } else if (ch == '\r' || ch == '\n') {
            if (!visible.empty() && !visible[selected]->is_file)
                open_dir(join_path(path, visible[selected]->name.c_str()));
        } else if (ch == 127 || ch == 8) {
            if (path != L"/") open_dir(path.substr(0, std::max<size_t>(1, path.rfind(L'/'))));
        } else if (ch == 's' || ch == 'S' || ch == 'a' || ch == 'A') {
            if (ch == 's' || ch == 'S') by_size = !by_size;
            else show_all = !show_all;
            selected = scroll = 0;
            refresh(current->completed);
        } else if (ch == 't' || ch == 'T') {
            show_top();
        } else if (ch == 'b' || ch == 'B') {
            show_app();
        }
    }

    int run() {
        bool dirty = true, was_loading = false;
        long long last_tip = -1;
        while (!g_interrupted.load()) {
            struct winsize size = {};
            ioctl(STDOUT_FILENO, TIOCGWINSZ, &size);
            int w = size.ws_col ? size.ws_col : 80;
            int h = size.ws_row ? size.ws_row : 25;
            if (width != w || height != h) { width = w; height = h; dirty = true; }
            int completed = current->completed;
            if (completed != frame.completed) { refresh(completed); dirty = true; }
            if (preview.reap()) { notify(L"Preview failed"); dirty = true; }
            if (finder.reap()) { notify(L"Finder failed"); dirty = true; }
            if (!frame.notice.empty() && now_ms() >= notice_until) {
                frame.notice.clear();
                dirty = true;
            }
            bool scanning = frame.completed < frame.total_dirs;
            bool loading = detail ? !detail->ready : top && !top->done();
            long long tip = (now_ms() - frame.scan_start_ms) / 2500;
            if (dirty || was_loading != loading || (scanning && last_tip != tip)) draw(loading);
            was_loading = loading;
            last_tip = tip;
            int ch = read_key(scanning || loading ? 40 : 200);
            if (g_interrupted) break;
            if (ch == 'q' || ch == 'Q' || ch == 27) return 0;
            dirty = ch != idle;
            if (ch == light_background || ch == dark_background) {
                frame.background = ch == light_background ? Background::Light : Background::Dark;
            } else if (dirty) key(ch);
        }
        return 130;
    }
};
} // namespace

int tui_run(const CliOptions& opts) {
    Terminal terminal;
    if (!terminal.enter()) {
        std::cerr << "error: interactive mode requires a terminal\n";
        return 1;
    }
    return Browser(opts).run();
}

int offer_interactive(const CliOptions& opts) {
    int key;
    {
        Terminal terminal;
        if (!terminal.enter(false)) return 0;
        std::cout << "\nPress [i] for interactive mode, any other key to exit..." << std::flush;
        key = read_key(-1);
        std::cout << '\n' << std::flush;
    }
    if (g_interrupted || key == 3) return 130;
    return key == 'i' || key == 'I' ? tui_run(opts) : 0;
}
