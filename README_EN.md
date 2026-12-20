# SpaceMap

[English](./README_EN.md) | [**中文**](./README.md)

![Platform](https://img.shields.io/badge/platform-macOS%20%7C%20Windows%2010+-blue)
![License](https://img.shields.io/badge/license-MIT-green)
![C++](https://img.shields.io/badge/C%2B%2B-11-orange)

SpaceMap ranks folders and files by size so you can see where your disk space goes, right in the terminal.

## Quick start

```sh
map
map -i
map -t 10
```

Open a terminal in the folder you want to inspect. On macOS, SpaceMap defaults to allocated disk space (`On disk`). `map` reports subfolder sizes and file types. `map -i` opens the interactive browser. `map -t 10` adds the ten largest files anywhere in the tree to the report.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./docs/macos-dark.png">
  <img src="./docs/macos-light.png" alt="SpaceMap on macOS lists six files and four directories by size. Night Train.mov is selected and the footer shows Ctrl+C to copy.">
</picture>

Rendered from the terminal output of `map -i` on macOS using sample files. [Light preview](./docs/macos-light.png) · [Dark preview](./docs/macos-dark.png)

## Installation

### macOS

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build build --parallel
cmake --install build --prefix "$HOME/.local" --strip
export PATH="$HOME/.local/bin:$PATH"
command -v map
map -h
```

Run these commands from the checkout containing the `macos/` directory. Build with Apple Clang and CMake. At runtime the executable uses only system libraries and tools. `command -v map` should point to `~/.local/bin/map`. If a new zsh session cannot find it, add the `export` line to `~/.zshrc` once.

- To try the build without installing it, run `./build/map -i` from the project root.
- Double-click `build/map.command` to scan the folder containing the executable. Press `i` after the scan to browse, or another key to exit. Both `build/map.command` and `build/map` are hard links to the same file.

### Windows

Place `map.exe` in a folder on your `PATH`. Run `map` in a terminal or in File Explorer’s address bar. To build from source on Windows 10 or later with MinGW-w64, run these commands from the project root.

```bat
build.bat
map.exe -i -t 20 D:\
```

<details>
<summary>Original Windows report, interactive browser and demo</summary>

![Folder report on Windows 11](./demo.png)

![Interactive browser on Windows](./TUI.png)

[Watch the Windows scan demo (GIF, about 42 MB)](./demo.gif)

</details>

## Usage

```sh
map -i -t 30 "$HOME/Downloads"
map -a -s name
map -v -t 20 -o ../spacemap-report.txt
```

`map [OPTIONS] [PATH]` accepts one directory. Quote paths with spaces. The last command writes a report about the current directory to its parent, overwriting any file with the same name.

| Option | Effect |
| --- | --- |
| `-i`, `--interactive` | Browse in an interactive terminal |
| `-t N`, `--top N` | Include the N largest files in the report. Omit to hide this section. On macOS this also sets the length of the `T` list |
| `-a`, `--all` | Expand folded folders, including zero-byte folders. Reports may reuse a snapshot up to three minutes old |
| `-s size`, `-s name`, `--sort MODE` | Sort by descending size (default) or ascending name |
| `-v`, `--verbose` | List skipped paths and read errors in the report, up to 1,000 paths per group |
| `-w N`, `--workers N` | Set the number of scan workers. The default is automatic |
| `-o FILE`, `--output FILE` | Export plain text without `-i`. Open or write failures report an error and return a nonzero exit status |
| `--apparent-size` | On macOS, use logical file lengths. Works with `-i`, `-t`, `-a` and `-o` |
| `--no-color` | Disable colors while keeping the bars |
| `-h`, `--help` | Show help |

## Interactive browsing

The macOS browser needs at least 26 columns and 10 rows. Run `map -i` and select a row with the arrow keys. Press `T` to find large files, select one, then press Space to preview it or `O` to reveal it in Finder. Back in the terminal, press `T` again to return.

| Key | Action |
| --- | --- |
| `↑` / `↓` | Move one item and scroll as needed |
| `Shift+↑` / `Shift+↓` | On macOS, move five selectable items, skipping section headings and stopping at either end. The terminal must forward the shortcut |
| `Enter` | Enter a directory. Files in a mixed list stay closed |
| `Backspace` | Go to the parent directory, even above the starting folder |
| `S` | Switch between sorting by size and by name |
| `A` | On macOS, show or hide folded folders, including zero-byte folders |
| `T` | Load the largest files across the current tree in the background. On macOS the default is 20. Press again to return |
| `Space` | On macOS, preview a file with Quick Look in a mixed list or the largest-files view |
| `O` | On macOS, reveal the selected file or directory in Finder, including files in the largest-files view |
| `R` | On macOS, bypass caches and rescan the current directory. Keeps the selection when possible. From the largest-files view, returns to the directory |
| `B` | Inspect a selected macOS `.app`. Press `B` or Backspace to return |
| `←` / `→` | Only when `← History` appears. Move to older or newer local Time Machine snapshots |
| `Ctrl+C` | Copy the selected item’s absolute path in the macOS browser, including in the largest-files view |
| `Q` / `Esc` | Quit the browser and return to the shell |

**What takes up space inside an app?** Run `map -i /Applications` on macOS, select an app and press `B`. The table breaks the bundle down into frameworks, resources, executables, localizations, plug-ins and other files. Nested `.lproj` folders count only toward localizations. Enter still browses the bundle like any other folder.

`Universal (N)` means SpaceMap found N universal binaries. The `arm64` and `x86_64` rows show logical slice lengths for Apple silicon and Intel. They are for comparison only and do not contribute additional bytes to totals. Only `B` reads candidate binary headers, skipping offline placeholders for architecture counts. SpaceMap never launches or modifies the app.

**What changed?** When `← History` appears, press `←` to start with the latest snapshot. The table shows only changes in size. `[Files here]` groups files directly in this folder. `Size` comes from a fresh scan when you enter the comparison. `Change` subtracts the selected snapshot from that size, so `+2.00 GB` means the folder grew by 2 GiB. Moving between snapshots keeps the same baseline. Press Backspace or move right past the latest snapshot to return. `Partial` flags incomplete results. The comparison omits subtrees with read errors.

[Local Time Machine snapshots](https://support.apple.com/guide/mac-help/mh35933/mac) require APFS and automatic backups. SpaceMap uses only snapshots already mounted read-only from the same volume with a readable matching directory. Without one, the history control stays hidden. SpaceMap never creates or mounts snapshots or requests elevated privileges. After mounts change, press `R` in the directory view to check again.

**Incomplete sizes.** `Read failed` indicates an unreadable directory. `Partial` marks incomplete results. Affected folders stay visible with `Read error` for an unknown size or a trailing `+` for a lower bound. Press `R` after restoring access.

**When do files appear?** Once the current level finishes scanning, macOS compares the combined size of files at this level with the recursive size of all subdirectories. When the files outweigh the subdirectories, both appear in one sorted list. Directory names end in `/` and long filenames keep their suffixes. Folders containing only files show them directly. A tie defaults to the directory view. After `R`, the selected file stays visible if it still exists, even if the proportions change.

For example, a 60 MB `photo.jpg` next to a 40 MB `music/` gives you two interactive rows. The report’s folder table lists only `music/`, while the total still includes all 100 MB. Press `T` to search across levels regardless of the split.

**Copying paths.** The clipboard receives the full path without the display ellipsis or the directory marker. The footer briefly shows `Copied`, `No selection` or `Copy failed`. `⌘C` also works when forwarded by the terminal. If iTerm2 reserves it for selected text, use `Ctrl+C`. In a regular scan, `Ctrl+C` still interrupts the scan.

**Closing the terminal.** On macOS, when closing a window or tab disconnects the terminal, `map -i` cancels scans, closes its preview and exits. Detaching from tmux leaves the program running in that session.

**Terminal colors.** On startup, the macOS browser queries the terminal’s background. Without a reply it uses `COLORFGBG` or falls back to the terminal’s default foreground. Plain reports use the environment hint alone. When scanning finishes, the progress and tip row gives its space back to the list.

## Reading the report

| Field | Meaning |
| --- | --- |
| `folders` / `dirs` | `folders` counts immediate subdirectories included in the scan, even folded ones. In macOS reports `dirs` counts directories recursively, including the scan root |
| `total` / `files` | Size and number of files counted, including files at the root and in folded directories. macOS defaults to allocated bytes. Windows uses logical sizes |
| `Bar` / `%` | The longest bar represents the largest entry in that group. Percentages use the entire scan total, so a full bar might represent only 40% |
| `File Types` / `Other` | Files are grouped by their final extension. On macOS, missing and unrecognized extensions count as `Other`. Try `map -t 20` to identify large files |
| `skipped` / `errors` | Entries skipped by design and failed reads, respectively. Errors can leave totals incomplete. Use `map -v` to see the paths |

**Why does a virtual disk have two sizes?** Two sparse disk images with a capacity of 20 GiB each might occupy just 2.51 GiB together. In that case `map` shows `2.51 GB on disk` and `map --apparent-size` shows `40.0 GB logical`. KB, MB and GB use powers of 1,024. Sorting, bars, file types, mixed lists, top files and snapshot comparisons use the selected measure.

Compare with `du -sk .` in KiB, keeping the exclusions below in mind. By default, hard links count once per scan. Direct files take priority, then the first immediate subdirectory in name order. `--apparent-size` counts each path. [APFS clones](https://developer.apple.com/documentation/foundation/about-apple-file-system) and snapshots may share blocks, so deleting a file can free less space than shown.

**Folding and skipping.** Folding affects only the display. Zero-byte folders are hidden by default. With at least three subdirectories, if 40% or more reach 5 MiB, the regular folder table also folds smaller ones. Mixed lists on macOS retain all nonempty subdirectories.

Dot directories such as `.git` and `.cache` are included. Regular traversal skips directories named `$RECYCLE.BIN`, `System Volume Information`, `$WinREAgent`, `Recovery` and `PerfLogs`. macOS also skips symbolic links encountered during traversal, nested mounts and special files. Windows skips directory reparse points. `-a` keeps the same scan scope.

### Why do old sizes still appear?

```sh
map
map -i
```

Press `R` in the macOS browser to rescan the current directory and invalidate cached ancestors and descendants in this session. To update the report cache too, quit and run the two commands above in the target folder.

| Command | What it reads |
| --- | --- |
| `map` | Scans again and replaces the last report snapshot when caching is available |
| `map -a` | Can reuse a snapshot for the same path for three minutes. Scans again if the snapshot lacks the requested `-t N` or `-v` details |
| `map -i` | On macOS, lists the starting directory again but may reuse sizes for matching subdirectories from a snapshot up to 24 hours old if it recorded no read errors. Revisiting a folder can reuse results from the current session |

On macOS the snapshot is `spacemap_cache.json` in the user’s private temporary directory. It can contain full paths. Older caches and those using a different size measure are ignored. `-o` exports text. This version does not support `-j` or `--json`.

## Development and verification

```sh
cmake --build build --target check-macos --parallel
```

Run from the project root after configuring CMake. Temporary files and a pseudo-terminal exercise scanning, export failures, permission changes, bundle sizes and rendering. A separate test build pauses scans and simulates rapid selection changes, Quick Look, Finder and Time Machine snapshots without opening windows or changing the clipboard. Only `map` is installed. It runs without Python.

<details>
<summary>Scanning, aggregation and rendering</summary>

| Source | Responsibility |
| --- | --- |
| [map.cpp](./map.cpp) | Arguments, paths, report snapshots, work distribution and file output |
| [macos/scanner.cpp](./macos/scanner.cpp) | Bulk metadata reads, fallback traversal, long paths, direct files and largest-file candidates |
| [macos/terminal.cpp](./macos/terminal.cpp) | Background scans, navigation, keys, path copying, background queries and terminal restoration |
| [macos/bundle.cpp](./macos/bundle.cpp) | App components and universal Mach-O slices |
| [macos/history.cpp](./macos/history.cpp) | Readable local snapshots and directory size changes |
| [scanner.cpp](./scanner.cpp) | Regular Windows traversal, worker count, display width and progress |
| [mft.cpp](./mft.cpp) | Windows NTFS MFT reads and directory aggregation |
| [types.h](./types.h) · [stats.cpp](./stats.cpp) | `DirEntry::is_file` distinguishes files from directories. Extension totals, categories and largest-file lists are merged here |
| [output.cpp](./output.cpp) · [tui.cpp](./tui.cpp) · [tips.cpp](./tips.cpp) | Reports, the terminal interface, folding, colors and scan tips |
| [CMakeLists.txt](./CMakeLists.txt) · [build.bat](./build.bat) | C++11 build and platform selection |

### Traversal and workers

- **macOS** uses `getattrlistbulk` to read names, types and allocated bytes (`ATTR_FILE_ALLOCSIZE`) in batches. The fallback uses `st_blocks × 512`. If the first bulk read fails, it opens a separate directory descriptor for `readdir` and `fstatat`. Long paths can be opened one component at a time with `openat`.
- **Windows** tries the MFT fast path at NTFS volume roots for regular reports. The interactive browser can also try it in NTFS subdirectories. Failure falls back to ordinary traversal.
- **Regular reports** count files at the root first, then distribute immediate subdirectories via an atomic index. Workers traverse subtrees using explicit stacks. Automatic worker counts are limited by the number of immediate subdirectories and capped at 32. Increasing `-w` cannot split a single large subtree across more workers.
- **Progress** tracks completed immediate subdirectories rather than bytes. The regular report updates progress at most once every 100 ms. The final task wakes the main thread immediately.

### Large files and categories

When a macOS report requests `-t N`, each worker maintains a min-heap with at most N candidates and constructs a full path only when a file qualifies. Files at the root participate in the final merge. Regular Windows traversal uses a sorted candidate list. The macOS browser collects direct filenames for the current level. Pressing `T` starts a separate background traversal.

| Category | Example Extensions |
|------|-----------|
| Video | mp4, mkv, avi, mov, wmv, flv, webm |
| Image | jpg, png, gif, svg, webp, heic, avif |
| Audio | mp3, wav, flac, aac, ogg, wma |
| Document | pdf, doc, docx, xls, xlsx, ppt, txt, csv, log |
| Archive | zip, rar, 7z, tar, gz, iso, vmdk, vhd |
| Code | cpp, h, py, js, ts, java, go, rs, html, css, json, yaml |
| Executable | exe, dll, sys, msi, bat, cmd |
| Database | db, sqlite, mdb, accdb |
| Font | ttf, otf, woff, woff2 |
| Design | psd, ai, sketch, fig, xcf |
| Other | Anything not matching the above |

### Rendering and caching

Bars are green up to 100 MiB, turn yellow near 500 MiB and reach red at 1 GiB. Several large directories can all be red. Length is relative to the largest item in each group. Names are clipped by display columns, including wide CJK characters. The VT renderer updates changed lines and redraws the full screen on resize. Legacy Windows consoles have a separate `WriteConsoleOutputW` path.

The macOS browser uses system dispatch queues. Changing folders cancels unfinished work and isolates results from the previous folder. On exit, the browser waits up to 200 ms for the background group. Regular reports wait for their scan workers to finish.

### Windows MFT fast path

1. Enumerate file references, parent references, names and attributes with `FSCTL_ENUM_USN_DATA`.
2. Read logical sizes from the `$DATA` attributes in MFT records. The scanner switches between bulk and individual reads at a 512 MiB threshold.
3. Walk parent references to accumulate sizes and file counts for each directory. See [mft.cpp](./mft.cpp) for structures and compatibility handling.

</details>

<details>
<summary>Original Windows benchmarks and tool comparison</summary>

The original project recorded these samples on Windows 11 with an NVMe SSD. File distribution, storage and system caches affect elapsed time. These figures do not predict macOS scan times.

|Directory Size|Files|Time|Mode|
|-|-|-|-|
|2.2 GB|892|0.1s|Normal scan|
|106 GB (`C:\`)|650K|≈7 s|MFT direct read|
|207 GB (`D:\`)|480K|≈15 s|Normal scan|

|Feature|SpaceMap|WinDirStat|TreeSize Free|du (GNU)|
|-|-|-|-|-|
|Price|Free & open-source (MIT)|Free|Free (limited features)|Free|
|Startup|Instant|Slow (scans first)|Fast-ish|Instant|
|Colors/Charts|Gradient + █ bars|Yes, but GUI|Yes, but GUI|None|
|Interactive|Yes (TUI)|Yes (GUI)|Yes (GUI)|None|
|CLI-native|Yes|Needs GUI|Needs GUI|Yes|
|Dependencies|None (single executable)|Requires install|Requires install|Requires install|
|Performance|Multi-threaded + MFT direct read, 2-5s/NTFS|Slow|MFT direct read, fast|Single-threaded|
|File type stats|✓|✓|✗ (Pro only)|✗|
|Scripting|✓ (native CLI)|✗|✗|✓|

</details>

## License

[MIT License](./LICENSE)
