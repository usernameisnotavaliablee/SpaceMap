# SpaceMap

[**English**](./README_EN.md) | **中文**

![Platform](https://img.shields.io/badge/platform-macOS%20%7C%20Windows%2010+-blue)
![License](https://img.shields.io/badge/license-MIT-green)
![C++](https://img.shields.io/badge/C%2B%2B-11-orange)

SpaceMap 在终端里按大小排列目录和文件，帮你找出空间用在了哪里。

## 快速开始

```sh
map
map -i
map -t 10
```

在目标文件夹打开终端。`map` 扫描当前目录，列出各子目录的大小和文件类型分布。`map -i` 打开交互界面。`map -t 10` 在报表末尾列出当前目录及其子目录中最大的 10 个文件。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./docs/macos-dark.png">
  <img src="./docs/macos-light.png" alt="macOS 交互模式按大小混排 6 个文件和 4 个目录。选中 Night Train.mov，底栏显示 Ctrl+C 复制路径。">
</picture>

上图由 macOS 版 `map -i` 的终端输出渲染，使用自建样本。[浅色预览](./docs/macos-light.png) · [深色预览](./docs/macos-dark.png)

## 安装

### macOS

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build build --parallel
cmake --install build --prefix "$HOME/.local" --strip
export PATH="$HOME/.local/bin:$PATH"
command -v map
map -h
```

在含有 `macos/` 目录的项目根目录执行。构建需要 Apple Clang 和 CMake，运行只需系统自带的库与工具。`command -v map` 应指向 `~/.local/bin/map`。如果新开的 zsh 找不到命令，把上面的 `export` 行加入 `~/.zshrc` 一次即可。

- 只想本地试用时，构建后在项目根目录运行 `./build/map -i`，可省略安装。
- 双击 `build/map.command` 会扫描它所在的目录。扫描结束后按 `i` 进入交互界面，按其他键退出。它和 `build/map` 是同一文件的两个硬链接。

### Windows

把 `map.exe` 放入 `PATH` 中的目录，即可在终端或文件资源管理器的地址栏运行 `map`。也可以在装有 MinGW-w64 的 Windows 10 或更新版本上从项目根目录编译。

```bat
build.bat
map.exe -i -t 20 D:\
```

<details>
<summary>Windows 原版报表、交互界面与演示</summary>

![Windows 11 上的目录报表](./demo.png)

![Windows 交互界面](./TUI.png)

[查看 Windows 扫描演示（GIF，约 42 MB）](./demo.gif)

</details>

## 用法

```sh
map -i -t 30 "$HOME/Downloads"
map -a -s name
map -v -t 20 -o ../spacemap-report.txt
```

`map [选项] [路径]` 接受一个目录。路径含空格时请加引号。最后一条命令把当前目录的报告写入上一级目录，同名文件会被覆盖。

| 选项 | 用途 |
| --- | --- |
| `-i`, `--interactive` | 进入交互界面，需要可交互的终端 |
| `-t N`, `--top N` | 报表追加最大的 N 个文件。省略时不列大文件。在 macOS 交互模式中设置 `T` 的列表长度 |
| `-a`, `--all` | 展开折叠的目录，包括 0 B 目录。普通报表可复用 3 分钟内的缓存 |
| `-s size`, `-s name`, `--sort MODE` | 默认按大小降序排列，`name` 按名称升序排列 |
| `-v`, `--verbose` | 在报表中列出跳过项和读取错误的路径，每类最多 1,000 条 |
| `-w N`, `--workers N` | 指定并行扫描的工作线程数，默认自动选择 |
| `-o FILE`, `--output FILE` | 输出纯文本报表。要导出，请单独运行不带 `-i` 的命令 |
| `--no-color` | 禁用颜色，保留柱状图 |
| `-h`, `--help` | 显示帮助 |

## 交互浏览

macOS 交互界面至少需要 26 列、10 行。运行 `map -i` 后，用方向键选中一行。要定位最大的文件，按 `T`，选中目标后按 `Ctrl+C` 复制路径，再按 `T` 回到目录列表。

| 按键 | 操作 |
| --- | --- |
| `↑` / `↓` | 移动选择，超过可见范围时滚动 |
| `Enter` | 进入选中的目录。混排列表中的文件不会被打开 |
| `Backspace` | 返回上级目录，可以退到启动目录的上层 |
| `S` | 切换大小排序和名称排序 |
| `A` | 在 macOS 上展开或折叠小目录和 0 B 目录 |
| `T` | 异步查找当前目录及其所有子目录中的大文件。macOS 默认列出 20 个，再按一次返回 |
| `Ctrl+C` | 在 macOS 交互模式下复制选中项的绝对路径，大文件列表也支持 |
| `Q` / `Esc` | 退出交互模式 |

**文件什么时候出现？** 当前目录直属文件的合计大小超过总大小的 50% 时，文件和子目录一起排序。目录名以 `/` 结尾，长文件名优先保留后缀。恰好各占一半时只列目录。如果没有子目录，就直接列出文件。

例如，当前层有 60 MB 的 `photo.jpg` 和 40 MB 的 `music/`，交互列表会显示两行。普通报表的目录表只列 `music/`，总大小仍是 100 MB。按 `T` 可跨层查找文件，不受混排条件限制。

**复制的是完整路径。** 屏幕上的省略号和目录标记 `/` 不会写入剪贴板。底栏会短暂显示 `Copied`、`No selection` 或 `Copy failed`。终端转发 `⌘C` 时也能复制。若 iTerm2 将它用于复制选区，直接用 `Ctrl+C`。普通扫描仍用 `Ctrl+C` 中断。

**终端配色。** macOS 交互模式启动时查询终端背景色。没有收到答复时先参考 `COLORFGBG`，再使用终端默认前景色。普通报表只参考环境提示。扫描进度和贴士在扫描结束后收起，列表多显示一行。

## 怎样读报表

| 字段 | 含义 |
| --- | --- |
| `folders` / `dirs` | `folders` 是当前层参与统计的子目录数，含被折叠的目录。macOS 普通报表中的 `dirs` 是递归目录数，含扫描起点 |
| `total` / `files` | 所有已统计文件的逻辑大小和数量，包含直属文件与折叠目录里的文件 |
| `Bar` / `%` | 每组最长的柱条对应组内最大项。百分比以整个扫描目录的总大小为分母，所以满条也可能只占 40% |
| `File Types` / `Other` | 按最后一个扩展名归类。macOS 将无扩展名和未匹配规则的文件计入 `Other`。用 `map -t 20` 查看具体的大文件 |
| `skipped` / `errors` | 前者是主动跳过的条目，后者是读取失败的次数。出现错误时，总量可能不完整。用 `map -v` 查看路径 |

**大小与占用。** 程序按 1,024 进位显示 KB、MB、GB。稀疏磁盘镜像的逻辑大小可能远大于已分配的磁盘空间。macOS 逐个路径计数，同一文件的多个硬链接可被重复统计。删除后能释放的空间可能小于报表总量。

例如，我们用一个逻辑大小为 1 GiB、未写入数据的稀疏文件 `example.qcow2` 测试。`map -t 1` 显示 `1.00 GB`，`du -k ./example.qcow2` 显示 `0`。想核对单个文件的磁盘占用，可以用 `du -k` 查看以 KiB 表示的已分配空间。

**折叠与跳过。** 折叠只影响显示。默认隐藏 0 B 目录。至少有 3 个子目录且其中至少 40% 达到 5 MiB 时，普通目录表还会折叠小于 5 MiB 的目录。macOS 混排时保留所有非空子目录。

以点开头的目录（如 `.git`、`.cache`）照常扫描。常规遍历会跳过名为 `$RECYCLE.BIN`、`System Volume Information`、`$WinREAgent`、`Recovery` 和 `PerfLogs` 的子目录。macOS 还跳过遍历中遇到的符号链接、嵌套挂载点和特殊文件。Windows 跳过目录重解析点。`-a` 不改变扫描范围。

### 文件变了，数字怎么还没变？

```sh
map
map -i
```

先按 `Q` 退出旧界面，在要更新的目录执行上面两条命令。若在界面里已经进入子目录，退出时 shell 仍停在原位置，可给两条命令传入相同的目标路径。

| 操作 | 读取方式 |
| --- | --- |
| `map` | 重新扫描，并在可用时更新最近一次报表快照 |
| `map -a` | 可复用同一路径 3 分钟内的快照。快照缺少 `-t N` 或 `-v` 所需的明细时重扫 |
| `map -i` | macOS 启动时会重新列出当前层。若同一路径的快照未超过 24 小时，同名子目录可能沿用旧大小。返回已浏览的目录时也会优先用本次会话的结果 |

macOS 将最近一次报表快照写入用户私有临时目录中的 `spacemap_cache.json`。快照可能包含完整路径。`-o` 导出文本报告，当前版本不提供 `-j` 或 `--json`。

## 开发与验证

```sh
python3 tests/macos.py build/map
```

在项目根目录执行。测试用临时目录与伪终端验证当前路径、中文文件名、链接环、缓存、文本导出、混排边界、配色和退出恢复。复制快捷键在无选中项时测试，不会覆盖剪贴板。测试成功时输出 `macOS CLI, cache, TUI and launch checks passed`。仅运行 SpaceMap 无需 Python。

<details>
<summary>扫描、统计与界面实现</summary>

| 入口 | 负责的行为 |
| --- | --- |
| [map.cpp](./map.cpp) | 参数、路径、报表缓存、线程分工、输出文件 |
| [macos/scanner.cpp](./macos/scanner.cpp) | macOS 批量读取、遍历回退、超长路径、直接文件和大文件候选 |
| [macos/terminal.cpp](./macos/terminal.cpp) | 后台扫描、目录切换、按键、路径复制、背景色查询和终端恢复 |
| [scanner.cpp](./scanner.cpp) | Windows 常规遍历、线程数、宽字符列宽、进度显示 |
| [mft.cpp](./mft.cpp) | Windows NTFS 的 MFT 读取与目录汇总 |
| [types.h](./types.h) · [stats.cpp](./stats.cpp) | `DirEntry::is_file` 区分文件和目录。按扩展名统计，合并分类与大文件列表 |
| [output.cpp](./output.cpp) · [tui.cpp](./tui.cpp) · [tips.cpp](./tips.cpp) | 文本报表、终端界面、折叠、颜色和扫描贴士 |
| [CMakeLists.txt](./CMakeLists.txt) · [build.bat](./build.bat) | C++11 构建和平台源文件选择 |

### 扫描与线程

- **macOS** 使用 `getattrlistbulk` 分批读取名称、类型和逻辑大小。首次批量读取失败时，另开目录描述符，通过 `readdir` 和 `fstatat` 遍历。路径过长时，按路径分量用 `openat` 打开。
- **Windows** 普通报表只在 NTFS 卷根目录尝试 MFT 快速路径。交互模式也会对 NTFS 子目录尝试 MFT。读取失败时退回常规遍历。
- **常规报表** 先统计当前层文件，再按直属子目录分发任务。线程通过原子索引领取目录，用显式栈遍历子树。自动选取的线程数受子目录数限制，最多 32 个。只有一个大子目录时，提高 `-w` 不会把这棵子树拆给更多线程。
- **进度** 按完成的一级目录数计算。主线程至多每隔 100 毫秒更新一次常规扫描进度，最后一个任务会立即唤醒它。进度百分比不代表已经扫过的字节比例。

### 大文件与分类

在 macOS 报表中启用 `-t N` 后，各线程用最小堆保留最多 N 个候选文件，只为进入候选集的文件构造完整路径。根目录的直属文件也参加最终合并。Windows 常规遍历维护有序候选列表。`map -i` 只为浏览中的当前层收集直属文件名，按 `T` 时单独启动后台遍历。

| 分类 | 扩展名示例 |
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
| Other | 未匹配以上分类的扩展名 |

### 显示与缓存

柱条颜色由绝对大小决定。100 MiB 及以下为绿色，500 MiB 附近为黄色，达到 1 GiB 后为红色。多个大目录可以同为红色，长度仍按本组最大项缩放。终端按显示列宽截断名称，支持中日韩宽字符。VT 渲染器保留前一帧，只写变化的行，窗口尺寸变化时整屏重绘。Windows 旧控制台另有 `WriteConsoleOutputW` 渲染路径。

macOS 交互模式用系统并发队列扫描。切换目录时取消未完成的旧任务，旧任务不能写入新列表。退出时最多等待后台任务组 200 毫秒。普通报表会等待扫描线程结束。

### Windows MFT 快速路径

1. 通过 `FSCTL_ENUM_USN_DATA` 枚举文件引用、父引用、名称与属性。
2. 从 MFT 记录的 `$DATA` 属性读取逻辑大小。以 512 MiB 为批量读取与逐条读取的切换阈值。
3. 沿父引用链向上累加文件数和大小，生成各子目录的统计。相关结构和兼容性处理见 [mft.cpp](./mft.cpp)。

</details>

<details>
<summary>原项目的 Windows 性能记录与工具对比</summary>

以下为原项目记录的 Windows 11、NVMe SSD 样本。文件分布、存储设备和系统缓存都会影响耗时，不能据此推算 macOS 的扫描时间。

|目录大小|文件数|耗时|模式|
|-|-|-|-|
|2.2 GB|892|0.1s|普通扫描|
|106 GB (`C:\`)|65 万|≈7 s|MFT 直读|
|207 GB (`D:\`)|48 万|≈15 s|普通扫描|

|功能|SpaceMap|WinDirStat|TreeSize Free|du (GNU)|
|-|-|-|-|-|
|价格|免费开源（MIT）|免费|免费（功能受限）|免费|
|启动速度|即时|慢（需扫描）|较快|即时|
|颜色/图表|渐变 + █ 柱状图|有，但 GUI|有，但 GUI|无|
|交互模式|有（TUI）|有（GUI）|有（GUI）|无|
|命令行|原生|需要 GUI|需要 GUI|原生|
|依赖|无第三方运行时（单文件）|需安装|需安装|需安装|
|性能|多线程 + MFT 直读，2-5s/NTFS|慢|MFT 直读，快|单线程|
|文件类型分类|✓|✓|✗（专业版才有）|✗|
|脚本/自动化|✓（CLI 原生）|✗|✗|✓|

</details>

## 许可证

[MIT License](./LICENSE)
