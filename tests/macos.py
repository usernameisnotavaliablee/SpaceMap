"""Run from the checkout with python3 tests/macos.py build/map."""
import fcntl
import json
import os
from pathlib import Path
import pty
import re
import resource
import select
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time

SHIFT_UP, SHIFT_DOWN = b"\x1b[1;2A", b"\x1b[1;2B"
CLOSE_TERMINAL = object()


def selected_names(screen):
    # In --no-color mode, reverse video marks the selected row.
    plain = re.sub(rb"\x1b\[(?!7m)[\d;]*m", b"", screen).decode()
    return [name.strip() for name in re.findall(r"\x1b\[7m│ ([^│]*)│", plain)]


def terminal(command, root, env, actions, status=0):
    master, slave = pty.openpty()
    saved = termios.tcgetattr(slave)
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 100, 0, 0))
    process = subprocess.Popen(command, cwd=root, env=env, stdin=slave, stdout=slave, stderr=slave)
    try:
        pending = output = b""
        for key, expected in actions:
            if key is CLOSE_TERMINAL:
                # No controlling terminal here: closing the PTY must work
                # even when no shell forwards a hangup signal.
                os.close(master)
                master = -1
                assert process.wait(timeout=5) == status
                return output
            if callable(key):
                key = key()
            if isinstance(key, int):
                process.send_signal(key)
            else:
                os.write(master, key)
            end = time.monotonic() + 5
            token = expected.encode()
            while token not in pending:
                if not select.select([master], [], [], max(0, end - time.monotonic()))[0]:
                    raise AssertionError((expected, pending[-600:]))
                chunk = os.read(master, 65536)
                pending += chunk
                output += chunk
            pending = pending.split(token, 1)[1]
        assert process.wait(timeout=5) == status
        restored = termios.tcgetattr(slave)
        # Darwin marks pending input for reprocessing when returning to ICANON.
        for attrs in (restored, saved):
            attrs[3] &= ~termios.PENDIN
        assert restored == saved
        return output
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        if master >= 0:
            os.close(master)
        os.close(slave)


def check_allocated(app, tmp):
    env = dict(os.environ, TMPDIR=str(tmp), TERM="xterm-256color")
    cache = tmp / "spacemap_cache.json"
    root = tmp / "space"
    vm = root / "vm"
    vm.mkdir(parents=True)
    image = vm / "disk.img"
    with image.open("wb") as f:
        f.truncate(20 * 1024**3)
    (root / "movie.mov").write_bytes(b"x" * 262144)
    (root / "small.txt").write_bytes(b"x")

    def report(*args):
        text = subprocess.check_output([app, *args], cwd=root, env=env, text=True, timeout=10)
        return text, json.loads(cache.read_text())

    logical, old = report("--apparent-size", "-t", "1")
    assert old["size_mode"] == "apparent" and old["top_files"][0]["path"] == str(image)
    assert "20.0 GB logical" in logical
    # Neither the initial TUI nor -a may accept an old, untagged logical cache.
    legacy = cache.read_bytes().replace(b'  "size_mode": "apparent",\n', b'')
    assert b"size_mode" not in legacy
    cache.write_bytes(legacy)
    terminal([app, "-i"], root, env, [
        (b"", "260 KB total"), (b"", "On disk"), (b"", "movie.mov"),
        (b"t", "movie.mov"), (b"q", "\x1b[?1049l")])
    disk, now = report("-a", "-t", "1")
    assert now["size_mode"] == "allocated" and "260 KB on disk" in disk
    assert now["total"]["size"] == 260 * 1024 and now["folders"][0]["size"] == 0
    assert sum(t["size"] for t in now["file_types"]) == now["total"]["size"]
    assert now["top_files"] == [{"path": str(root / "movie.mov"), "size": 262144}]
    terminal([app, "-i", "--apparent-size"], root, env, [
        (b"", "20.0 GB total"), (b"", "Logical"), (b"", "vm"), (b"q", "\x1b[?1049l")])
    assert report("-a", "--apparent-size")[1]["total"] == old["total"]
    assert report("-a")[1]["total"] == now["total"]
    # Write into a hole without changing the logical length. The allocation
    # (including any filesystem preallocation) must agree with stat and du.
    with image.open("r+b") as f:
        f.write(b"x" * 131072)
    expected = image.stat().st_blocks * 512
    assert 0 < expected < image.stat().st_size
    _, changed = report()
    assert changed["folders"][0]["size"] == expected
    assert changed["total"]["size"] == int(subprocess.check_output(["du", "-sk", root]).split()[0]) * 1024
    # Only paths sharing a device and inode count once in allocated mode.
    other = root / "second"
    other.mkdir()
    os.link(image, other / "same-disk.img")
    for workers in (1, 4):
        _, linked = report("-w", str(workers), "-t", "5")
        assert linked["total"]["size"] == changed["total"]["size"]
        assert sum(row["size"] for row in linked["folders"]) == expected
        assert next(row["name"] for row in linked["folders"] if row["size"]) == "second"
        assert sum(row["size"] for row in linked["file_types"]) == linked["total"]["size"]
        assert str(other / "same-disk.img") in [f["path"] for f in linked["top_files"]]
        assert len(linked["top_files"]) == 3
    assert report("--apparent-size")[1]["total"]["size"] == old["total"]["size"] + image.stat().st_size


def check(app, tmp):
    env = dict(os.environ, TMPDIR=str(tmp), TERM="xterm-256color")
    root = tmp / '目录 "空格" ]'
    cache = tmp / "spacemap_cache.json"
    mib = 1024 * 1024
    sizes = {"大目录/video.MOV": 12*mib, "归档/子目录/a.zip": 7*mib,
             ".git/index": 4096, "小目录/notes.txt": 8192, "root.py": 16384}
    for name, size in sizes.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x" * size)
    (root / "空目录").mkdir()
    (root / "归档/loop").symlink_to(root)
    (root / "link").symlink_to("root.py")

    def run(*args):
        return subprocess.check_output([app, *args], cwd=root, env=env, text=True, timeout=10)

    report = run()
    assert str(root) in report and "3 folders hidden" in report and "\x1b" not in report
    assert "大目录" in report and "归档" in report and "File Types" in report
    assert "Top " not in report and ".git" not in report
    snapshot = json.loads(cache.read_text())
    assert snapshot["total"] == dict(size=sum(sizes.values()), files=5, dirs=7, skipped=2, errors=0)
    assert {t["category"]: (t["size"], t["count"]) for t in snapshot["file_types"]} == {
        "Video": (12*mib, 1), "Archive": (7*mib, 1), "Other": (4096, 1),
        "Document": (8192, 1), "Code": (16384, 1)}
    assert cache.stat().st_mode & 0o077 == 0

    verbose = run("-w", "1", "-v", "-t", "3")
    assert "Skipped Directories (2)" in verbose and "loop" in verbose and "link" in verbose
    assert verbose.index("video.MOV") < verbose.index("a.zip") < verbose.index("root.py")
    fresh = run("-a", "-t", "3")
    assert "5 folders" in fresh and ".git" in fresh and "空目录" in fresh
    assert fresh == run("--all", "--top=3")
    assert "Top 5 Largest Files" in run("-a", "--top=10")
    assert "Top 1 Largest Files" in run("-a", "-t", "1")
    cached = cache.read_text()
    assert len(json.loads(cached)["top_files"]) == 5
    # A bad size past the requested limit must still invalidate the cache.
    cache.write_text(cached.replace('"size": 4096}', '"size": bad}'))
    assert "Top 1 Largest Files" in run("-a", "-t", "1")
    assert len(json.loads(cache.read_text())["top_files"]) == 1
    ordered = run("-a", "--sort=name")
    assert ordered.index(".git") < ordered.index("大目录") and "Top " not in ordered
    output = tmp / "扫描 结果.txt"
    assert not run("--no-color", "-o", output)
    assert "\x1b" not in output.read_text() and "Done in " in output.read_text()

    # Limit only this child process. Exercise a late write failure without
    # filling a disk or changing the parent shell's resource limits.
    def short_write():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (256, 256))

    for target, limit, message in [(tmp / "missing/report.txt", None, "cannot open"),
                                   (tmp / "short.txt", short_write, "cannot write")]:
        proc = subprocess.run([app, "-o", target], cwd=root, env=env, text=True,
                              capture_output=True, preexec_fn=limit, timeout=10)
        assert proc.returncode == 1 and not proc.stdout and message in proc.stderr
        assert str(target) in proc.stderr

    (root / "extra").write_bytes(b"+")
    assert "files 5 " in run("-a")
    os.utime(cache, (1, 1))
    assert "files 6 " in run("-a")
    assert "files 0 " in run("-a", "空目录")
    assert "files 6 " in run("-a")
    cache.write_text('{"path": "x", "scan_time_seconds": bad}\n')
    assert "files 6 " in run("-a")

    terminal([app, "-i"], root, env, [
        (b"", "12.0 MB"), (b"\x1b[B\r", "子目录"), (b"t", "a.zip"),
        (b"t\x7f", "大目录"), (b"a", "空目录"), (b"s", ".git"),
        (b"t", "video.MOV"), (b"q", "\x1b[?1049l")])
    terminal([app, "-i", "--no-color"], root, env, [
        (b"", "Distribution"), (signal.SIGINT, "\x1b[?1049l")], 130)
    terminal([app, "-i"], root / "空目录", env, [
        (b"", "Ctrl+C: Copy"), (b"\x03", "No selection"), (signal.SIGHUP, "\x1b[?1049l")], 130)
    terminal([app, "-i"], root, env, [
        (b"", "R: Refresh"), (b"t", "video.MOV"), (CLOSE_TERMINAL, None)], 130)
    # No selection: exercise copy shortcuts without changing the user's clipboard.
    for copy_key in (b"\x03", b"\x1b[99;5u", b"\x1b[99;9u"):
        terminal([app, "-i"], root / "空目录", env, [
            (b"", "Ctrl+C: Copy"), (copy_key, "No selection"), (b"\x1b[27u", "\x1b[?1049l")])
    for key in (b"o", b"O", b" "):
        terminal([app, "-i"], root / "空目录", env, [
            (b"", "R: Refresh"), (key, "No selection"), (b"q", "\x1b[?1049l")])
    # A new temporary folder has no counterpart in previously mounted snapshots.
    no_history = terminal([app, "-i"], root, env, [
        (b"", "R: Refresh"), (b"\x1b[D\x1bOC\r", "video.MOV"), (b"q", "\x1b[?1049l")])
    assert b"History" not in no_history and b"Comparison unavailable" not in no_history
    # R bypasses report sizes, keeps the selection as it moves and invalidates
    # both parent and child results previously visited in this session.
    tree = tmp / "refresh"
    leaf = tree / "one" / "leaf"
    leaf.mkdir(parents=True)
    payload = leaf / "old.txt"
    payload.write_bytes(b"x" * 250)
    (tree / "two").mkdir()
    (tree / "two" / "keep.txt").write_bytes(b"x" * 110)
    run("--apparent-size", tree)
    payload.write_bytes(b"x" * 30)
    def change_leaf():
        payload.rename(leaf / "new.txt")
        (leaf / "new.txt").write_bytes(b"x" * 146)
        return b"r"
    terminal([app, "-i", "--apparent-size"], tree, env, [
        (b"", "360 B total"), (b" ", "Select a file"), (b"R", "140 B total"),
        (b"\r", "leaf"), (b"\r", "old.txt"), (b"", "Space: Preview"),
        (b"\x7f", "leaf"), (change_leaf, "146 B total"),
        (b"\r", "new.txt"), (b"\x7f\x7f", "256 B total"), (b"t", "new.txt"),
        (b"R", "R: Refresh"), (b"q", "\x1b[?1049l")])
    # An inaccessible directory must not masquerade as a successful empty scan.
    moved = tree / "moved"
    def rename_and_refresh(src, dest):
        src.rename(dest)
        return b"r"
    failed = terminal([app, "-i", "--apparent-size", leaf.parent], tree, env, [
        (b"", "146 B total"), (b"", "leaf"),
        (lambda: rename_and_refresh(leaf.parent, moved), "Read failed"),
        (b"t", "Read failed"), (b"t", "Distribution"),
        (lambda: rename_and_refresh(moved, leaf.parent), "146 B total"), (b"q", "\x1b[?1049l")])
    assert b"0.00 B total" not in failed
    terminal([app, "-i"], root / "空目录", env, [(b"", "0.00 B total"), (b"q", "\x1b[?1049l")])
    if os.geteuid() != 0:
        denied = tree / "denied"
        denied.mkdir()
        (denied / "private").write_bytes(b"x" * 123)
        denied.chmod(0)
        try:
            assert "errors 1" in run(tree)
            def allow():
                denied.chmod(0o700)
                return b"r"
            terminal([app, "-i"], tree, env, [
                (b"", "Partial"), (b"", "denied"), (b"", "Read error"),
                (allow, "12.0 KB total"), (b"q", "\x1b[?1049l")])
        finally:
            denied.chmod(0o700)
    for directory, keys in [(root, []), (root, [(b"t", "video.MOV")]),
                            (root / "空目录", [(b"t", "No files found.")])]:
        screen = terminal([app, "-i"], directory, env, [
            (b"", "A: All"), *keys, (b"q", "\x1b[?1049l")])
        plain = re.sub(rb"\x1b\[[\d;]*m", b"", screen)
        rows = dict(re.findall(rb"\x1b\[(\d+);1H\x1b\[K([^\x1b]*)", plain))
        assert b"Q: Quit" in rows[b"23"] and "└".encode() in rows[b"24"]
    # File-heavy views compare bytes at this level, not file counts or Top N.
    mixed = tmp / "mixed"
    child = mixed / "A.app"
    child.mkdir(parents=True)
    (child / "inner.db").write_bytes(b"x" * 100)
    (mixed / "B.iso").write_bytes(b"x" * 60)
    long_name = "很长的文件名" * 8 + ".tar.gz"
    (mixed / long_name).write_bytes(b"x" * 40)
    (mixed / "link").symlink_to(child)
    equal = terminal([app, "-i", "--apparent-size"], mixed, env, [(b"", "A: All"), (b"q", "\x1b[?1049l")])
    assert b"B.iso" not in equal and b"200 B total" in equal
    (mixed / "LICENSE").write_bytes(b"x")
    terminal([app, "-i", "--apparent-size", "-t", "1"], mixed, env, [
        (b"", "3 files"), (b"", "201 B total"), (b"", "A.app/"),
        (b"", "B.iso"), (b"", ".tar.gz"), (b"", "LICENSE"),
        (b"\r", "inner.db"), (b"\x7f", "A.app/"),
        (b"\x1b[B\rs", "B.iso"), (b"q", "\x1b[?1049l")])
    terminal([app, "-i", "--apparent-size"], child, env, [
        (b"", "inner.db"), (b"\r\x7f", "A.app/"), (b"q", "\x1b[?1049l")])
    # Jump beyond the viewport, clamp at either end, and resume single steps.
    jumps = tmp / "jumps"
    for i in range(23):
        directory = jumps / f"item{i:02}"
        directory.mkdir(parents=True)
        (directory / f"file{i:02}").write_bytes(b"x" * ((100 - i) * 4096))
    terminal([app, "-i"], jumps, env, [
        (b"", "R: Refresh"), (SHIFT_DOWN * 5 + b"\r", "file22"),
        (b"\x7f", "R: Refresh"), (SHIFT_DOWN + b"\x1bOB\r", "file06"),
        (b"\x7f", "R: Refresh"), (SHIFT_DOWN + b"\x1b[A" + SHIFT_UP + b"\r", "file00"),
        (b"q", "\x1b[?1049l")])
    files = tmp / "mixed-jump"
    (files / "folder").mkdir(parents=True)
    (files / "folder/content").write_bytes(b"x" * (10 * 4096))
    for i in range(7):
        (files / f"f{i}").write_bytes(b"x" * ((15 - i) * 4096))
    mixed_steps = terminal([app, "-i", "--no-color"], files, env, [
        (b"", "R: Refresh"), (SHIFT_DOWN + SHIFT_DOWN + SHIFT_UP + SHIFT_UP + b"q", "\x1b[?1049l")])
    assert selected_names(mixed_steps)[-4:] == ["f5", "f6", "f2", "f0"]
    packages = tmp / "applications"
    contents = packages / "小测试.App" / "Contents"
    for item, amount in [("Resources/bg.png", 45), ("Resources/zh.lproj/a", 125),
                         ("Frameworks/Lib.framework/en.lproj/b", 76),
                         ("Frameworks/Lib.framework/data", 73), ("PlugIns/a", 150),
                         ("Info.plist", 177)]:
        dest = contents / item
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(b"x" * amount)
    (contents / "Resources/alias").symlink_to(tree)
    binaries = contents / "MacOS"
    binaries.mkdir()
    # A 32- or 64-bit fat table can describe the same two Mach-O slices.
    def universal(wide):
        header = struct.pack(">II", 0xcafebabf if wide else 0xcafebabe, 2)
        payload = bytearray(832)
        for cpu, start, length in [(0x100000c, 256, 133), (0x1000007, 512, 320)]:
            header += (struct.pack(">IIQQII", cpu, 0, start, length, 8, 0) if wide else
                       struct.pack(">IIIII", cpu, 0, start, length, 8))
            struct.pack_into("<IIIIIIII", payload, start, 0xfeedfacf, cpu, 0, 2, 0, 0, 0, 0)
        payload[:len(header)] = header
        return payload
    (binaries / "main").write_bytes(universal(False))
    (binaries / "second").write_bytes(universal(True))
    (binaries / "truncated").write_bytes(universal(True)[:-1])
    screen = terminal([app, "-i", "--apparent-size"], packages, env, [
        (b"", "B: App details"), (b"b", "App breakdown"), (b"", "Universal (2)"),
        (b"", "arm64"), (b"", "266 B"), (b"", "x86_64"), (b"", "640 B"),
        (b"\x7f", "B: App details"), (b"B", "App breakdown"), (b"b", "B: App details"),
        (b"\r", "Contents"), (b"b", "Select an .app folder"), (b"q", "\x1b[?1049l")])
    plain = re.sub(rb"\x1b\[[\d;]*m", b"", screen).decode()
    for label, amount in [("Localizations", "201 B"), ("Resources", "45.0 B"),
                          ("Frameworks", "73.0 B"), ("Plug-ins", "150 B"),
                          ("Executables", "2.44 KB"), ("Other", "177 B")]:
        assert re.search(label + r"\s*│\s*" + amount, plain)
    assert "3.07 KB total" in plain
    # Skip the Universal heading in both directions.
    details = terminal([app, "-i", "--no-color", "--apparent-size"], packages, env, [
        (b"", "B: App details"), (b"b", "x86_64"),
        (b"\x1b[B" + SHIFT_DOWN + SHIFT_UP + b"q", "\x1b[?1049l")])
    assert selected_names(details)[-3:] == ["Localizations", "arm64", "Localizations"]
    # The bundle panel uses the same exclusions and long-path traversal as
    # the normal directory list, including when the path exceeds PATH_MAX.
    sample = tmp / "bundle"
    base = sample / "Tiny.app/Contents"
    resources = base / "Resources"
    (resources / "Recovery").mkdir(parents=True)
    (resources / "ok").write_bytes(b"x" * 100)
    (resources / "Recovery/ignored").write_bytes(b"x" * 500)

    def check_bundle_total(total):
        output = terminal([app, "-i"], sample, env, [
            (b"", total), (b"b", "App breakdown"), (b"", total),
            (b"", "Resources"), (b"q", "\x1b[?1049l")])
        assert b"Partial" not in output

    check_bundle_total("4.00 KB total")
    fd = os.open(resources, os.O_RDONLY | os.O_DIRECTORY)
    try:
        for _ in range(9):
            name = "a" * 128
            os.mkdir(name, dir_fd=fd)
            child = os.open(name, os.O_RDONLY | os.O_DIRECTORY, dir_fd=fd)
            os.close(fd)
            fd = child
        with os.fdopen(os.open("deep", os.O_WRONLY | os.O_CREAT, 0o600, dir_fd=fd), "wb") as f:
            f.write(b"x" * 800)
    finally:
        os.close(fd)
    check_bundle_total("8.00 KB total")

    framework = base / "Frameworks/Widgets.framework/Versions/A/Widgets"
    framework.parent.mkdir(parents=True)
    framework.write_bytes(universal(False))
    for mode in (0o644, 0o755):
        framework.chmod(mode)
        terminal([app, "-i"], sample, env, [
            (b"", "B: App details"), (b"b", "Universal (1)"), (b"", "arm64"), (b"", "133 B"),
            (b"", "x86_64"), (b"", "320 B"), (b"q", "\x1b[?1049l")])
    iterm = dict(env, TERM_PROGRAM="iTerm.app", COLORFGBG="15;0")
    iterm.pop("TMUX", None)
    # A terminal reply outranks a stale environment hint, even in the file view.
    themed = terminal([app, "-i"], root, iterm, [
        (b"", "\x1b]4;-2;?\x1b\\"), (b"", "\x1b[38;2;220;220;220m"),
        (b"t", "video.MOV"), (b"\x1b]4;-2;rgb:FAFA/FaFa/ffff\x1b\\", "\x1b[38;2;0;99;111m"),
        (b"", "video.MOV"), (b"t", "\x1b[38;2;30;38;47m"),
        (b"", "R: Refresh"), (b"q", "\x1b[?1049l")])
    light = dict(env, TERM_PROGRAM="xterm", COLORFGBG="0;15")
    terminal([app, "-i"], root, light, [
        (b"", "\x1b]11;?\x1b\\"), (b"", "\x1b[38;2;30;38;47m"),
        (b"\x1b]11;rgb:18/21/2a\a\x1b[B\r", "\x1b[38;2;0;200;200m"),
        (b"", "子目录"), (b"q", "\x1b[?1049l")])
    neutral = dict(env, COLORFGBG="")
    terminal([app, "-i"], root, neutral, [
        (b"", "\x1b[39m大目录"), (b"q", "\x1b[?1049l")])
    mono = terminal([app, "-i", "--no-color"], root, iterm, [
        (b"", "A: All"), (b"q", "\x1b[?1049l")])
    assert b"\x1b]" not in mono and b"38;2;" not in mono
    report = terminal([app], root, light, [(b"", "Done in")])
    for output in (themed, mono, report, screen):
        assert "░".encode() not in output
    # At 100 columns the 7 MiB row fills 32 of 55 cells beside the 12 MiB row.
    for output in (themed, mono):
        text = re.sub(rb"\x1b\[[\d;]*m", b"", output).decode()
        assert "│ " + "█" * 32 + " " * 24 + "│" in text
    assert b"\x1b]" not in report and b"\x1b[38;2;0;200;0m" in report
    assert "\x1b[38;2;0;80;0m大目录".encode() in report
    launcher = tmp / 'map.command'
    launcher.symlink_to(app)
    terminal([launcher], root, env, [
        (b"", "Press [i]"), (b"i", "Distribution"), (b"\x1b", "\x1b[?1049l")])


def check_browser(app, tmp):
    env = dict(os.environ, TMPDIR=str(tmp), TERM="xterm-256color")
    root = tmp / "ordering"
    for name in ("B", "C"):
        (root / name).mkdir(parents=True)
        (root / name / (name + ".txt")).write_bytes(b"x")
    (root / "Audio.mov").write_bytes(b"x" * 16384)
    gate = tmp / "hold-scan"
    gate.touch()
    terminal([app, "-i"], root, env, [
        (b"", "Scanning ["), (CLOSE_TERMINAL, None)], 130)

    def finish_scan():
        gate.unlink()
        return b""

    # Selection is on C while the scan is paused. Inserting Audio.mov at the
    # front must move the selection to row three before Enter is handled.
    terminal([app, "-i", "-s", "name"], root, env, [
        (b"", "Scanning ["), (b"\x1b[B", "C "), (finish_scan, "Audio.mov"),
        (b"", "C/"), (b"\r", "C.txt"), (b"q", "\x1b[?1049l")])
    # A deliberately selected small folder also survives the final fold.
    (root / "D").mkdir()
    for name in ("B", "D"):
        with (root / name / "big").open("wb") as f:
            f.write(b"x" * (6 * 1024 * 1024))
    gate.touch()
    terminal([app, "-i", "-s", "name"], root, env, [
        (b"", "Scanning ["), (b"\x1b[B", "C "), (finish_scan, "R: Refresh"),
        (b"\r", "C.txt"), (b"q", "\x1b[?1049l")])
    targets = tmp / "preview"
    targets.mkdir()
    a, b = targets / "first.txt", targets / "换 一个.txt"
    a.write_bytes(b"123")
    b.write_bytes(b"12")
    terminal([app, "-i"], targets, env, [
        (b"", "Space: Preview"), (b" ", f"REQUEST -p {a}"), (CLOSE_TERMINAL, None)], 130)
    for key, flag in [(b" ", "-p"), (b"o", "-R")]:
        screen = terminal([app, "-i"], targets, env, [
            (b"", "Space: Preview"), (key, f"REQUEST {flag} {a}"),
            (key + b"\x1b[B" + key, f"REQUEST {flag} {b}"), (b"q", "\x1b[?1049l")])
        assert screen.count(b"REQUEST") == 2

    # The selected top-file path, not just the highlight, must move by five.
    jumps = tmp / "top-jumps"
    jumps.mkdir()
    for i in range(22):
        (jumps / f"file{i:02}").write_bytes(b"x" * ((100 - i) * 4096))
    terminal([app, "-i"], jumps, env, [
        (b"", "R: Refresh"), (b"t", "Path"), (b"", "file00"),
        (SHIFT_DOWN * 4 + b"o", f"REQUEST -R {jumps}/file19"),
        (SHIFT_UP + b"o", f"REQUEST -R {jumps}/file14"),
        (b"q", "\x1b[?1049l")])

    child = targets / "folder"
    child.mkdir()
    def rescan_file():
        (child / "new").write_bytes(b"x" * 16384)
        gate.touch()
        return b"r"
    terminal([app, "-i"], targets, env, [
        (b"", "Space: Preview"), (b"\x1b[B", b.name), (rescan_file, "Scanning ["),
        (b"o", f"REQUEST -R {b}"), (finish_scan, "R: Refresh"),
        (b" ", f"REQUEST -p {b}"), (b"q", "\x1b[?1049l")])

    # Switch back while the older job is in flight. Only leaving history
    # and entering it again should pick up the live file's new size.
    for folder, size in [("now", 300), ("recent", 100), ("older", 80)]:
        (tmp / folder).mkdir()
        (tmp / folder / "clip").write_bytes(b"x" * (size * 4096))
    left, right = b"\x1b[D", b"\x1b[C"
    def change_live():
        (tmp / "now/clip").write_bytes(b"x" * (500 * 4096))
        (tmp / "hold-history").touch()
        return left
    terminal([app, "-i"], tmp / "now", env, [
        (b"", "← History"), (left, "+800 KB"), (left, "+880 KB"), (right, "+800 KB"),
        (change_live, "Loading..."), (right, "+800 KB"),
        (b"\x7f", "← History"), (left, "+1.56 MB"), (b"q", "\x1b[?1049l")])
    for i in range(7):
        directory = tmp / "now" / f"delta{i}"
        directory.mkdir()
        (directory / "new").write_bytes(b"x" * ((20 - i) * 4096))
    history = terminal([app, "-i", "--no-color"], tmp / "now", env, [
        (b"", "← History"), (left, "recent → now"), (SHIFT_DOWN + SHIFT_UP + b"q", "\x1b[?1049l")])
    assert selected_names(history)[-2:] == ["delta4/", "[Files here]"]


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=".") as directory:
        check_allocated(Path(sys.argv[1]).resolve(), Path(directory).resolve())
        check(Path(sys.argv[1]).resolve(), Path(directory).resolve())
        if len(sys.argv) > 2:
            check_browser(Path(sys.argv[2]).resolve(), Path(directory).resolve())
    print("macOS CLI, cache, TUI and launch checks passed")
