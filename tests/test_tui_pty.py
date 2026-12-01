#!/usr/bin/env python3
import fcntl
import os
import pty
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time


def run_git(cwd, *args):
    subprocess.run(["git", *args], cwd=cwd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)


def set_winsize(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


def read_available(fd, timeout=0.2):
    out = bytearray()
    deadline = time.monotonic() + timeout
    while True:
        rem = deadline - time.monotonic()
        if rem <= 0:
            break
        r, _, _ = select.select([fd], [], [], rem)
        if not r:
            break
        try:
            chunk = os.read(fd, 8192)
            if not chunk:
                break
            out.extend(chunk)
        except OSError:
            break
    return bytes(out)


def main():
    if len(sys.argv) < 2:
        print("Usage: test_tui_pty.py <path-to-gitcraft>", file=sys.stderr)
        return 2
    gitcraft_bin = sys.argv[1]

    tmp = tempfile.mkdtemp(prefix="gitcraft_pty_")
    repo_dir = os.path.join(tmp, "repo")
    wt_dir = os.path.join(tmp, "wt-side")
    os.makedirs(repo_dir)

    try:
        run_git(repo_dir, "init", "-b", "main")
        run_git(repo_dir, "config", "user.name", "PTY Test")
        run_git(repo_dir, "config", "user.email", "pty@gitcraft.dev")
        run_git(repo_dir, "config", "commit.gpgsign", "false")

        with open(os.path.join(repo_dir, "app.cpp"), "w") as f:
            f.write("int main() {\n  return 1;\n}\n")
        run_git(repo_dir, "add", "app.cpp")
        run_git(repo_dir, "commit", "-m", "initial commit")

        # Create stacked branch + worktree overlap + uncommitted change
        subprocess.run([gitcraft_bin, "stack", "create", "feat-pty"], cwd=repo_dir, check=True,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        with open(os.path.join(repo_dir, "app.cpp"), "w") as f:
            f.write("int main() {\n  return 42;\n}\n")

        subprocess.run([gitcraft_bin, "wt", "add", "side-branch", wt_dir], cwd=repo_dir, check=True,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        with open(os.path.join(wt_dir, "app.cpp"), "w") as f:
            f.write("int main() {\n  return 99;\n}\n")

        master_fd, slave_fd = pty.openpty()
        set_winsize(slave_fd, 36, 120)

        env = os.environ.copy()
        env["TERM"] = "xterm-256color"
        env["COLORTERM"] = "truecolor"

        proc = subprocess.Popen(
            [gitcraft_bin],
            cwd=repo_dir,
            stdin=slave_fd,
            stdout=slave_fd,
            stderr=slave_fd,
            env=env,
            start_new_session=True,
            close_fds=True,
        )
        os.close(slave_fd)

        captured = bytearray()
        captured.extend(read_available(master_fd, 0.5))

        def send_keys(seq, wait=0.18):
            os.write(master_fd, seq)
            captured.extend(read_available(master_fd, wait))

        # Cycle through views 1..5, side-by-side, Command Palette, Help, stage, undo, resize, quit
        send_keys(b"v")       # Toggle side-by-side diff
        send_keys(b"2")       # Graph view
        send_keys(b"3")       # Stack view
        send_keys(b"4")       # Worktrees + Overlap Radar view
        send_keys(b"5")       # Op-Log view
        send_keys(b"1")       # Back to Files view
        send_keys(b"\x0b")    # Ctrl+K Command Palette
        send_keys(b"stack")   # Filter palette
        send_keys(b"\x1b")    # Esc close palette
        send_keys(b"?")       # Help overlay
        send_keys(b"\x1b")    # Esc close help
        send_keys(b" ")       # Stage app.cpp
        send_keys(b"u", 0.3)  # Time-travel undo (unstages app.cpp)

        # Simulate terminal resize SIGWINCH
        set_winsize(master_fd, 42, 140)
        os.kill(proc.pid, signal.SIGWINCH)
        captured.extend(read_available(master_fd, 0.2))

        send_keys(b"q", 0.3)  # Quit cleanly

        rc = proc.wait(timeout=5)
        captured.extend(read_available(master_fd, 0.2))
        os.close(master_fd)

        raw_out = bytes(captured)
        assert rc == 0, f"Expected exit code 0, got {rc}"
        assert b"\x1b[?1049h" in raw_out, "Missing alternate screen enter sequence"
        assert b"\x1b[?1049l" in raw_out, "Missing alternate screen exit sequence"
        assert b"gitcraft" in raw_out, "Missing gitcraft header render"
        assert b"app.cpp" in raw_out, "Missing app.cpp in render"

        # Verify Time-Travel Undo restored unstaged state (nothing staged in index)
        staged = subprocess.run(["git", "diff", "--cached", "--name-only"], cwd=repo_dir,
                                check=True, stdout=subprocess.PIPE, text=True).stdout.strip()
        assert staged == "", f"Expected clean index after undo, got: {staged!r}"
        print("PTY TUI end-to-end test passed!")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
