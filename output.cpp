#include "output.h"
#include "scanner.h"
#include <sstream>
#include <iomanip>
#include <fstream>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#ifdef __APPLE__
#include <unistd.h>
#endif

bool enable_ansi_colors() {
#ifdef __APPLE__
    const char* term = std::getenv("TERM");
    return isatty(STDOUT_FILENO) && (!term || std::strcmp(term, "dumb") != 0);
#else
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut == INVALID_HANDLE_VALUE) return false;
    DWORD mode = 0;
    if (!GetConsoleMode(hOut, &mode)) return false;
    mode |= 0x0004; // ENABLE_VIRTUAL_TERMINAL_PROCESSING
    if (!SetConsoleMode(hOut, mode)) return false;
    DWORD check = 0;
    GetConsoleMode(hOut, &check);
    return (check & 0x0004) != 0;
#endif
}

// Plain reports must not consume input or wait for an escape-sequence reply.
Background background_hint() {
#ifdef __APPLE__
    const char* value = std::getenv("COLORFGBG");
    const char* bg = value ? std::strrchr(value, ';') : nullptr;
    if (!bg || !bg[1]) return Background::Unknown;
    char* end;
    long index = std::strtol(bg + 1, &end, 10);
    if (*end || index < 0 || index > 255) return Background::Unknown;
    if (index < 16) {
        if (index == 7 || index == 15) return Background::Light;
        if (index == 0 || index == 8) return Background::Dark;
        return Background::Unknown;  // Other ANSI palette entries are theme-specific.
    }
    if (index >= 232) return index >= 244 ? Background::Light : Background::Dark;
    index -= 16;
    return 3 * (index / 36) + 6 * (index / 6 % 6) + index % 6 >= 25
        ? Background::Light : Background::Dark;
#else
    return Background::Dark;
#endif
}

std::string color_for_size(long long bytes, bool ansi, bool light_text) {
    if (!ansi) return "";
    if (bytes == 0) return "\x1b[2m"; // dim for zero size

    // RGB gradient: green -> yellow -> red
    // 0-100MB: pure green (0, 200, 0)
    // 100MB-500MB: green to yellow (0,200,0) -> (255,255,0)
    // 500MB-1GB: yellow to red (255,255,0) -> (255,0,0)
    // >1GB: pure red (255, 0, 0)

    int r, g;
    long long mb = bytes / (1024 * 1024);

    if (mb <= 100) {
        r = 0;
        g = 200;
    } else if (mb <= 500) {
        // green to yellow: 0,200,0 -> 255,255,0
        double t = (double)(mb - 100) / 400.0;
        r = (int)(255 * t);
        g = 200 + (int)(55 * t);
    } else if (mb <= 1024) {
        // yellow to red: 255,255,0 -> 255,0,0
        double t = (double)(mb - 500) / 524.0;
        r = 255;
        g = 255 - (int)(255 * t);
    } else {
        r = 255;
        g = 0;
    }

    // Keep the bar gradient intact. Darken only labels on a light background.
    if (light_text) {
        r = r * 2 / 3;
        g = g * 2 / 5;
    }
    std::ostringstream ss;
    ss << "\x1b[38;2;" << r << ";" << g << ";0m";
    return ss.str();
}

std::string render_bar(double fraction, int width, bool ansi, long long size_bytes) {
    std::string result;
    int filled = (int)(fraction * width);
    if (filled > width) filled = width;
    if (filled < 0) filled = 0;
    // At least 1 block if size > 0
    if (filled == 0 && size_bytes > 0) filled = 1;

    if (ansi) {
        std::string clr = color_for_size(size_bytes, ansi);
        result += clr;
        for (int i = 0; i < filled; i++) result += "\xe2\x96\x88"; // U+2588 full block
        result += "\x1b[0m";
        for (int i = filled; i < width; i++) result += ' ';
    } else {
        // 无 ANSI 颜色时仍用 █ 实心块（控制台已设 UTF-8 代码页），不退化成 #
        for (int i = 0; i < filled; i++) result += "\xe2\x96\x88";
        for (int i = filled; i < width; i++) result += ' ';
    }
    return result;
}

std::string escape_json(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        }
        else out += (char)c;
    }
    return out;
}

std::string fmt_time(double seconds) {
    if (seconds < 60) {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(1) << seconds << "s";
        return ss.str();
    }
    int m = (int)(seconds / 60);
    int s = (int)seconds % 60;
    std::ostringstream ss;
    ss << m << "m" << s << "s";
    return ss.str();
}

void print_help(std::ostream& out) {
    out << "\n  SpaceMap - disk space analyzer\n"
        << "\n  Usage: map [OPTIONS] [PATH]\n"
        << "\n  Options:\n"
        << "    -w, --workers N      Worker thread count (default: auto)\n"
        << "    -t, --top N          Show top N largest files (default: 0, disabled)\n"
        << "    -s, --sort MODE      Sort by: size, name (default: size)\n"
        << "    -o, --output FILE    Write results to file\n"
#ifdef __APPLE__
        << "        --apparent-size  Show logical file lengths instead of allocated disk space\n"
#endif
        << "    -i, --interactive    Enter interactive TUI mode\n"
        << "    -a, --all            Show all folders (cached, 3min TTL)\n"
        << "    -v, --verbose        Show skipped/error directories\n"
        << "        --no-color       Disable ANSI colors\n"
        << "    -h, --help           Show this help\n"
#ifdef __APPLE__
        << "\n  Interactive keys:\n"
        << "    Up/Down move one item   Shift+Up/Down move five items\n"
        << "    Enter open   Backspace back   S sort   A all   T top files   Q quit\n"
        << "    Space preview file   O reveal in Finder   Ctrl+C copy path\n"
        << "    R rescan directory   B inspect .app\n"
#endif
        << std::endl;
}

static void print_separator(std::ostream& out, bool ansi, int width) {
    if (ansi) {
        out << "  \x1b[2m";
        for (int i = 0; i < width; i++) out << "\xe2\x94\x80"; // U+2500
        out << "\x1b[0m\n";
    } else {
        out << "  ";
        for (int i = 0; i < width; i++) out << '-';
        out << "\n";
    }
}

long long fold_threshold(const std::vector<DirEntry>& folders) {
    const long long threshold = 5LL * 1024 * 1024;
    size_t big = 0;
    for (const auto& folder : folders)
        if (folder.size.load(std::memory_order_relaxed) >= threshold) ++big;
    // Always fold zero-byte folders. Fold <5 MiB if at least 40% are large.
    return folders.size() >= 3 && big * 5 >= folders.size() * 2 ? threshold : 1;
}

void print_text_report(
    std::ostream& out,
    const std::wstring& target,
    const std::vector<DirEntry>& folders,
    long long total_size,
    unsigned long long total_files,
    unsigned long long total_dirs,
    unsigned long long total_skipped,
    unsigned long long total_errors,
    const std::vector<FileTypeStats>& file_types,
    const std::vector<FileInfo>& top_files,
    double elapsed,
    bool ansi,
    bool verbose,
    bool show_all,
    const std::vector<std::wstring>& skipped_dirs,
    const std::vector<std::wstring>& error_dirs, bool apparent_size) {

    const bool light = ansi && background_hint() == Background::Light;
    int console_w = console_width(120);
#ifdef __APPLE__
    const bool terminal = &out == &std::cout && isatty(STDOUT_FILENO);
#endif
    int sep_width = console_w > 4 ? console_w - 4 : 76;
    long long threshold = fold_threshold(folders);

    // Split into big and small folders
    std::vector<DirEntry> display_folders;
    std::vector<DirEntry> small_folders;
    long long small_total = 0;

    for (size_t i = 0; i < folders.size(); i++) {
        long long fsize = folders[i].size.load(std::memory_order_relaxed);
        // Always hide 0B folders (unless show_all); additionally hide <5MB if threshold met
        if (!show_all && fsize < threshold) {
            small_folders.push_back(folders[i]);
            small_total += fsize;
        } else {
            display_folders.push_back(folders[i]);
        }
    }

    // Two spaces at either edge, plus size, percentage and column gutters.
    int name_w = 20;
    long long max_size = 0;
    for (const auto& folder : display_folders) {
        name_w = std::max(name_w, display_width(folder.name));
        max_size = std::max(max_size, folder.size.load(std::memory_order_relaxed));
    }
#ifdef __APPLE__
    if (terminal) name_w = std::min(name_w, std::max(10, (console_w - 26) / 2));
#else
    name_w = std::min(name_w, std::max(10, console_w - 36));
#endif
    int bar_max = std::max(1, std::min(60, console_w - name_w - 26));

    // Header
    out << "\n";
    if (ansi) {
        out << (light ? "  \x1b[1;38;2;0;102;112m" : "  \x1b[1;36m") << ws2s(display_text(target)) << "\x1b[0m\n";
    } else {
        out << "  " << ws2s(display_text(target)) << "\n";
    }

    // Stats line
    out << "  " << folders.size() << " folders  |  "
        << "total " << fmt_size(total_size)
#ifdef __APPLE__
        << (apparent_size ? " logical" : " on disk")
#endif
        << "  |  files " << total_files
        << "  |  dirs " << total_dirs << "\n";
    if (total_skipped || total_errors) {
        if (ansi) {
            out << "  \x1b[2mskipped " << total_skipped << " folders  |  errors "
                << total_errors << "\x1b[0m\n";
        } else {
            out << "  skipped " << total_skipped << " folders  |  errors "
                << total_errors << "\n";
        }
    }
    out << "\n";

    print_separator(out, ansi, sep_width);

    // Folder chart
    if (ansi) {
        out << "  \x1b[1m" << std::left << std::setw(name_w) << "Folder"
            << "  " << std::right << std::setw(10) << "Size"
            << "  Bar\x1b[0m\n";
    } else {
        out << "  " << std::left << std::setw(name_w) << "Folder"
            << "  " << std::right << std::setw(10) << "Size"
            << "  Bar\n";
    }

    for (size_t i = 0; i < display_folders.size(); i++) {
        long long dsize = display_folders[i].size.load(std::memory_order_relaxed);
        double pct = total_size > 0 ? (double)dsize / total_size * 100.0 : 0.0;
        double frac = max_size > 0 ? (double)dsize / max_size : 0.0;
        std::string bar = render_bar(frac, bar_max, ansi, dsize);
        std::string clr = color_for_size(dsize, ansi, light);
        std::string rst = ansi ? "\x1b[0m" : "";

        std::wstring name = fit_columns(display_text(display_folders[i].name), name_w);
        out << "  " << clr << ws2s(name) << std::string(name_w - display_width(name), ' ') << rst
            << "  " << std::right << std::setw(10) << fmt_size(dsize)
            << "  " << bar
            << "  " << std::fixed << std::setprecision(1) << std::setw(5) << pct << "%"
            << "\n";
    }

    // Show folded small folders
    if (!small_folders.empty()) {
        if (ansi) {
            out << "  \x1b[2m" << small_folders.size() << " folders hidden ("
                << fmt_size(small_total) << ")\x1b[0m\n";
        } else {
            out << "  " << small_folders.size() << " folders hidden ("
                << fmt_size(small_total) << ")\n";
        }
    }

    // File types section
    if (!file_types.empty()) {
        out << "\n";
        print_separator(out, ansi, sep_width);
        if (ansi) {
            out << "  \x1b[1mFile Types\x1b[0m\n";
        } else {
            out << "  File Types\n";
        }

        long long max_cat_size = file_types.empty() ? 1 : file_types[0].total_size;

        for (size_t i = 0; i < file_types.size(); i++) {
            double pct = total_size > 0 ? (double)file_types[i].total_size / total_size * 100.0 : 0.0;
            double frac = max_cat_size > 0 ? (double)file_types[i].total_size / max_cat_size : 0.0;
            std::string bar = render_bar(frac, bar_max, ansi, file_types[i].total_size);

            out << "  " << std::left << std::setw(name_w) << file_types[i].category
                << "  " << std::right << std::setw(10) << fmt_size(file_types[i].total_size)
                << "  " << bar
                << "  " << std::fixed << std::setprecision(1) << std::setw(5) << pct << "%"
                << "\n";
        }
    }

    // Top files section
    if (!top_files.empty()) {
        out << "\n";
        print_separator(out, ansi, sep_width);
        if (ansi) {
            out << "  \x1b[1mTop " << top_files.size() << " Largest Files\x1b[0m\n";
        } else {
            out << "  Top " << top_files.size() << " Largest Files\n";
        }

        // ③ Convert target once outside the loop
#ifndef _WIN32
        std::wstring prefix = target;
        if (!prefix.empty() && prefix.back() != L'/') prefix += L'/';
#endif

        for (size_t i = 0; i < top_files.size(); i++) {
            std::wstring path = top_files[i].path;
#ifdef _WIN32
            if (path.find(L"\\\\?\\") == 0) path.erase(0, 4);
            if (path.find(target) == 0) {
                path.erase(0, target.size());
                if (!path.empty() && (path[0] == L'\\' || path[0] == L'/')) path.erase(0, 1);
            }
#else
            if (path.find(prefix) == 0) path.erase(0, prefix.size());
#endif
            path = display_text(std::move(path));
#ifdef __APPLE__
            if (terminal) path = fit_columns(path, console_w - 22, true);
#endif
            int path_w = std::max(1, std::min(50, console_w - 22));
            int padding = std::max(0, path_w - display_width(path));

            std::string clr = color_for_size(top_files[i].size, ansi, light);
            std::string rst = ansi ? "\x1b[0m" : "";

            out << "  " << std::right << std::setw(3) << (i + 1) << ".  "
                << clr << ws2s(path) << std::string(padding, ' ') << rst
                << "  " << std::right << std::setw(10) << fmt_size(top_files[i].size)
                << "\n";
        }
    }

    // Verbose: show skipped directories
    if (verbose && !skipped_dirs.empty()) {
        out << "\n";
        print_separator(out, ansi, sep_width);
        if (ansi) {
            out << "  \x1b[1mSkipped Directories (" << skipped_dirs.size() << ")\x1b[0m\n";
        } else {
            out << "  Skipped Directories (" << skipped_dirs.size() << ")\n";
        }
        for (size_t i = 0; i < skipped_dirs.size(); i++) {
            std::string dir_str = ws2s(display_text(skipped_dirs[i]));
            // Strip \\?\ prefix
            if (dir_str.find("\\\\?\\") == 0) {
                dir_str = dir_str.substr(4);
            }
            if (ansi) {
                out << "  \x1b[2m" << dir_str << "\x1b[0m\n";
            } else {
                out << "  " << dir_str << "\n";
            }
        }
    }

    // Verbose: show error directories
    if (verbose && !error_dirs.empty()) {
        out << "\n";
        print_separator(out, ansi, sep_width);
        if (ansi) {
            out << "  \x1b[1;31mError Directories (" << error_dirs.size() << ")\x1b[0m\n";
        } else {
            out << "  Error Directories (" << error_dirs.size() << ")\n";
        }
        for (size_t i = 0; i < error_dirs.size(); i++) {
            std::string dir_str = ws2s(display_text(error_dirs[i]));
            // Strip \\?\ prefix
            if (dir_str.find("\\\\?\\") == 0) {
                dir_str = dir_str.substr(4);
            }
            if (ansi) {
                out << "  \x1b[31m" << dir_str << "\x1b[0m\n";
            } else {
                out << "  " << dir_str << "\n";
            }
        }
    }

    // Footer
    out << "\n";
    print_separator(out, ansi, sep_width);
    if (ansi) {
        out << "  \x1b[2mDone in " << fmt_time(elapsed) << "\x1b[0m\n\n";
        out << "  \x1b[2m-h help  -i interactive  -t N top files  -a show all folders\x1b[0m\n\n";
    } else {
        out << "  Done in " << fmt_time(elapsed) << "\n\n";
        out << "  -h help  -i interactive  -t N top files  -a show all folders\n\n";
    }
}
