#include "stats.h"
#include <algorithm>
#include <initializer_list>
#include <iterator>

namespace {
struct Category {
    const char* name;
    std::initializer_list<const char*> extensions;
};

// Alphabetical order preserves the input order for equal-size categories.
const Category categories[] = {
    {"Archive", {".zip", ".rar", ".7z", ".tar", ".gz", ".bz2", ".xz", ".iso", ".cab", ".img",
                  ".vmdk", ".vhd", ".vhdx", ".lz", ".lz4", ".zst"}},
    {"Audio", {".mp3", ".wav", ".flac", ".aac", ".ogg", ".wma", ".m4a"}},
    {"Code", {".cpp", ".h", ".c", ".py", ".js", ".ts", ".java", ".cs", ".go", ".rs", ".html",
               ".css", ".json", ".xml", ".yaml", ".yml", ".toml", ".gradle", ".lock", ".md",
               ".sh", ".rb", ".php", ".swift", ".kt", ".dart", ".vue", ".tsx", ".jsx", ".lua",
               ".r", ".pl", ".scala", ".groovy", ".sln", ".csproj", ".vcxproj", ".cmake", ".wasm",
               ".sql"}},
    {"Database", {".db", ".sqlite", ".sqlite3", ".mdb", ".accdb"}},
    {"Design", {".psd", ".ai", ".sketch", ".fig", ".xcf", ".indd"}},
    {"Document", {".pdf", ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx", ".txt", ".rtf",
                   ".odt", ".csv", ".log", ".ini", ".cfg", ".env", ".conf", ".properties",
                   ".rst"}},
    {"Executable", {".exe", ".dll", ".sys", ".msi", ".bat", ".cmd"}},
    {"Font", {".ttf", ".otf", ".woff", ".woff2", ".eot"}},
    {"Image", {".jpg", ".jpeg", ".png", ".gif", ".bmp", ".svg", ".webp", ".ico", ".tiff", ".heic",
                ".heif", ".avif"}},
    {"Other", {""}},
    {"Video", {".mp4", ".mkv", ".avi", ".mov", ".wmv", ".flv", ".webm", ".m4v", ".mpg", ".mpeg"}},
};
const size_t category_count = sizeof(categories) / sizeof(categories[0]);
}

// One lookup per file, with bounded storage even for millions of unique suffixes.
void ScanResult::count_type(const std::string& ext, long long size) {
    static const auto index = [] {
        std::unordered_map<std::string, size_t> table;
        for (size_t i = 0; i < category_count; ++i)
            for (auto suffix : categories[i].extensions) table.emplace(suffix, i);
        return table;
    }();
    static const size_t other = index.at("");
    if (file_types.empty()) file_types.resize(category_count);
    auto it = index.find(ext);
    auto& type = file_types[it == index.end() ? other : it->second];
    type.total_size += size;
    ++type.count;
}

std::vector<FileTypeStats> aggregate_file_types(const std::vector<ScanResult>& results) {
    std::vector<FileTypeStats> types;
    for (size_t i = 0; i < category_count; ++i) {
        FileTypeStats type;
        for (const auto& result : results) {
            if (result.file_types.empty()) continue;
            type.total_size += result.file_types[i].total_size;
            type.count += result.file_types[i].count;
        }
        if (type.count) {
            type.category = categories[i].name;
            types.push_back(std::move(type));
        }
    }

    std::sort(types.begin(), types.end(),
              [](const FileTypeStats& a, const FileTypeStats& b) { return a.total_size > b.total_size; });

    return types;
}

std::vector<FileInfo> merge_top_files(
    std::vector<ScanResult>&& results, int top_n) {

    std::vector<FileInfo> all;
    for (auto& result : results) {
        if (all.empty()) all.swap(result.top_files);
        else std::move(result.top_files.begin(), result.top_files.end(), std::back_inserter(all));
    }

    std::sort(all.begin(), all.end(),
              [](const FileInfo& a, const FileInfo& b) { return a.size > b.size; });

    if ((int)all.size() > top_n) {
        all.resize(top_n);
    }
    return all;
}
