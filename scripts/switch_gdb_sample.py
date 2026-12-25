#!/usr/bin/env python3
"""Sampling profiler for a Godot NRO on the Switch, via Atmosphere's GDB stub.

Runs on the PC with the normal python3 and drives GDB through its machine
interface (GDB/MI), so it works with any GDB build - including devkitPro's,
which has no (working) Python of its own.

It attaches to the game, loads symbols at the NRO's load address (found from
the memory map), then repeatedly: resumes the game, waits PERIOD seconds,
pauses it, records every thread's backtrace. At the end it prints the hottest
functions per thread and writes everything to switch_profile.txt.

Setup (once): sdmc:/atmosphere/config/system_settings.ini
    [atmosphere]
    enable_htc = u8!0x0
    enable_standalone_gdbstub = u8!0x1
and reboot.

Usage (start it once the game shows its boot splash):
    python3 scripts/switch_gdb_sample.py --ip 192.168.0.29 \\
        --elf bin/godot.switch.opt.64 --count 180 --period 0.5

Options:
    --gdb PATH      GDB to use (default: aarch64-none-elf-gdb; gdb-multiarch works too)
    --pid N         process to attach (default: the one named hbloader, else --name)
    --name NAME     process name to look for in "info os processes"
    --base 0x...    NRO load address (default: the r-x AliasCode region)
    --depth N       frames per backtrace (default 30)
"""

import argparse
import collections
import os
import queue
import re
import subprocess
import sys
import threading
import time


class Gdb:
    def __init__(self, path):
        self.p = subprocess.Popen([path, "-q", "-nx", "--interpreter=mi2"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT, bufsize=0)
        self.stopped = False  # A *stopped record arrived (possibly before the command's ^done).
        self.verbose = False
        # A reader thread feeds GDB's output lines into a queue: works on Windows
        # (no select() on pipes there) as well as Linux/WSL.
        self.lines = queue.Queue()
        self.eof = False
        threading.Thread(target=self._reader, daemon=True).start()
        self.read_until(lambda rec: rec.strip() == "(gdb)", 30)

    def _reader(self):
        for raw in iter(self.p.stdout.readline, b""):
            self.lines.put(raw.decode("utf-8", "replace").rstrip("\r\n "))
        self.lines.put(None)  # EOF

    def _lines(self, timeout):
        end = time.time() + timeout
        while True:
            left = end - time.time()
            if left <= 0:
                return
            try:
                line = self.lines.get(timeout=left)
            except queue.Empty:
                return
            if line is None:
                raise SystemExit("gdb exited")
            yield line

    def read_until(self, pred, timeout):
        """Collect records until pred(record) is true. Returns (console text, records)."""
        console = []
        records = []
        for rec in self._lines(timeout):
            records.append(rec)
            if self.verbose:
                print("    gdb> %s" % rec[:200])
            if rec.startswith("*stopped"):
                self.stopped = True
            if rec.startswith(('~"', '@"')):
                # ~ console output; @ target output (what "monitor ..." prints).
                console.append(_unescape(rec[1:]))
            elif rec.startswith('&"') and "error" in rec.lower():
                console.append(_unescape(rec[1:]))
            if pred(rec):
                return "".join(console), records
        raise TimeoutError("gdb: no reply (last: %s)" % (records[-1] if records else "-"))

    def wait_stopped(self, timeout):
        """Wait for the target to stop (a *stopped record may already have come)."""
        if not self.stopped:
            self.read_until(lambda r: r.startswith("*stopped"), timeout)
        self.stopped = False

    def send(self, mi):
        self.p.stdin.write((mi + "\n").encode())
        self.p.stdin.flush()

    def cmd(self, mi, timeout=60):
        """Run an MI command, wait for its ^done/^error/^running. Returns console text."""
        self.send(mi)
        text, recs = self.read_until(lambda r: r.startswith(("^done", "^error", "^running", "^connected", "^exit")), timeout)
        last = recs[-1]
        if last.startswith("^error"):
            raise RuntimeError("%s -> %s" % (mi, last))
        return text

    def console(self, command, timeout=60):
        return self.cmd('-interpreter-exec console "%s"' % command.replace("\\", "\\\\").replace('"', '\\"'), timeout)


def _unescape(s):
    # GDB/MI C-string: "..." with \n, \t, \", \\ escapes.
    s = s.strip()
    if s.startswith('"') and s.endswith('"'):
        s = s[1:-1]
    return bytes(s, "utf-8").decode("unicode_escape", "replace")


FRAME = re.compile(r"^#(\d+)\s+(?:0x[0-9a-fA-F]+ in )?(.+?)(?: \(|$)")


def parse_backtraces(text):
    """'thread apply all bt' text -> {thread header: [function names, innermost first]}."""
    threads = {}
    current = None
    for line in text.splitlines():
        if line.startswith("Thread "):
            current = line.strip()
            threads[current] = []
        elif current and line.startswith("#"):
            m = FRAME.match(line)
            if m:
                threads[current].append(m.group(2).strip())
    return threads


def label_for(stack, header):
    joined = " ".join(stack)
    if "VisualServerWrapMT::thread_loop" in joined or "VisualServerWrapMT::thread_callback" in joined:
        return "render thread"
    if "AudioDriverSwitch::thread_func" in joined:
        return "audio thread"
    if "OS_Switch::run" in joined or (stack and stack[-1] in ("main", "__libnx_main")) or " main " in " %s " % joined:
        return "main thread"
    m = re.match(r"Thread (\S+)", header)
    entry = next((f for f in reversed(stack) if f not in ("??", "_EntryWrap", "__thread_entry", "_godot_switch_thread_trampoline",
            "execute_native_thread_routine", "Thread::callback")), "?")
    return "thread %s (%s)" % (m.group(1) if m else "?", entry)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--gdb", default="aarch64-none-elf-gdb")
    ap.add_argument("--ip", required=True)
    ap.add_argument("--port", type=int, default=22225)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--pid")
    ap.add_argument("--name", default="hbloader")
    ap.add_argument("--base")
    ap.add_argument("--count", type=int, default=180)
    ap.add_argument("--period", type=float, default=0.5)
    ap.add_argument("--depth", type=int, default=30)
    ap.add_argument("--out", default="switch_profile.txt")
    ap.add_argument("--verbose", action="store_true", help="print GDB's MI traffic")
    ap.add_argument("--mode", choices=("attach", "interrupt"), default="attach",
            help="attach: attach/detach per sample (default, robust); interrupt: stay attached, continue/interrupt (faster)")
    a = ap.parse_args()

    g = Gdb(a.gdb)
    g.console("set pagination off")
    g.console("set confirm off")
    g.console("set print thread-events off")
    g.cmd("-gdb-set mi-async on")
    try:
        g.console("set architecture aarch64")
    except RuntimeError:
        pass  # Single-target (aarch64-none-elf) builds may reject it; they're aarch64 already.
    print("connecting to %s:%d ..." % (a.ip, a.port))
    g.cmd("-target-select extended-remote %s:%d" % (a.ip, a.port), timeout=30)

    pid = a.pid
    if not pid:
        procs = g.console("info os processes")
        for line in procs.splitlines():
            cols = line.split()
            if len(cols) >= 2 and a.name.lower() in line.lower():
                pid = cols[0]
                break
        if not pid:
            print(procs)
            raise SystemExit("no process named %r; pass --pid (see the list above)" % a.name)
    state = {"detached": False}

    def attach():
        # Atmosphere's stub doesn't cope with a second attach on the same
        # connection (GDB then dies with "inferior_thread: Assertion"), so start
        # a fresh connection after every detach.
        if state["detached"]:
            try:
                g.cmd("-target-disconnect", timeout=10)
            except Exception:
                pass
            # The stub takes a moment to accept a new connection after the old
            # one closes ("could not connect"): retry for a while.
            for attempt in range(30):
                try:
                    g.cmd("-target-select extended-remote %s:%d" % (a.ip, a.port), timeout=30)
                    break
                except RuntimeError:
                    if attempt == 29:
                        raise
                    time.sleep(0.5)
            state["detached"] = False
        g.stopped = False
        g.cmd("-target-attach %s" % pid, timeout=60)
        g.wait_stopped(30)

    def detach():
        g.cmd("-target-detach", timeout=30)
        state["detached"] = True

    base = a.base
    if not base:
        # Attach just long enough to read the memory map: the game is frozen
        # while attached, and loading a big ELF's symbols takes a minute.
        print("attaching to pid %s to find the NRO base ..." % pid)
        attach()
        maps = g.console("monitor get mappings")
        best = None
        for line in maps.splitlines():
            m = re.search(r"(0x[0-9a-fA-F]+)\s*-\s*(0x[0-9a-fA-F]+)\s+r-x\s+(AliasCode|Code)", line)
            if m:
                lo, hi = int(m.group(1), 16), int(m.group(2), 16)
                if best is None or hi - lo > best[1] - best[0]:
                    best = (lo, hi)
        if not best:
            print(maps)
            raise SystemExit("couldn't find the NRO's code region; pass --base")
        base = hex(best[0])
        detach()  # Let the game run while the symbols load.
    print("loading symbols from %s at %s (takes a while for a big ELF; the game keeps running) ..." % (a.elf, base))
    # GDB's command line eats backslashes: give it an absolute path with "/".
    elf = os.path.abspath(a.elf).replace("\\", "/")
    g.console('add-symbol-file "%s" -o %s' % (elf, base), timeout=600)
    if a.mode == "attach":
        # Each sample: attach (pauses the game), read the stacks, detach (resumes
        # it). No interrupts - those drop the connection with some GDB builds.
        try:
            sample(g, a, attach, detach)
        finally:
            try:
                g.verbose = False
                g.cmd("-target-detach", timeout=10)
            except Exception:
                pass
        return

    print("attaching to pid %s ..." % pid)
    attach()
    try:
        sample(g, a, None, None)
    finally:
        # Never leave the game frozen: stop it if it's running, then detach
        # (which resumes it), whatever went wrong above.
        try:
            g.verbose = False
            if not g.stopped:
                g.cmd("-exec-interrupt", timeout=10)
                g.wait_stopped(10)
        except Exception:
            pass
        try:
            g.cmd("-target-detach", timeout=10)
            print("detached; the game is running again.")
        except Exception:
            print("couldn't detach cleanly. To resume the game: start gdb, "
                  "'target extended-remote %s:%d', 'attach %s', 'detach'." % (a.ip, a.port, pid))


def sample(g, a, attach, detach):
    self_hits = collections.defaultdict(collections.Counter)
    incl_hits = collections.defaultdict(collections.Counter)
    stacks = collections.defaultdict(collections.Counter)
    raw = []

    def write_report(final):
        out = []
        for label in sorted(self_hits, key=lambda l: (l != "main thread", l)):
            n = sum(self_hits[label].values())
            out.append("=== %s: %d samples" % (label, n))
            out.append("  -- self (where the CPU was):")
            for name, hits in self_hits[label].most_common(20):
                out.append("  %5.1f%%  %s" % (100.0 * hits / n, name))
            out.append("  -- inclusive (anywhere on the stack):")
            for name, hits in incl_hits[label].most_common(35):
                out.append("  %5.1f%%  %s" % (100.0 * hits / n, name))
            out.append("  -- top stacks:")
            for stack, hits in stacks[label].most_common(6):
                out.append("  %d x" % hits)
                for name in stack:
                    out.append("        %s" % name)
            out.append("")
        report = "\n".join(out)
        with open(a.out, "w") as f:
            f.write(report + "\n\n" + "\n".join(raw))
        if final:
            print(report)
            print("saved %s (%d samples: summary + every raw backtrace)" % (a.out, len(raw)))

    print("sampling %d x every %.2fs - the game runs in between ..." % (a.count, a.period))
    g.verbose = a.verbose
    try:
        for i in range(a.count):
            if attach:
                time.sleep(a.period)
                attach()
            else:
                g.stopped = False
                g.cmd("-exec-continue")
                time.sleep(a.period)
                g.cmd("-exec-interrupt")
                g.wait_stopped(30)
            # Refresh the thread list (some stubs only report the interrupted
            # thread until asked), then take every thread's stack.
            g.console("info threads", timeout=60)
            text = g.console("thread apply all bt %d" % a.depth, timeout=60)
            raw.append("===== sample %d\n%s" % (i, text))
            if attach:
                detach()
            for header, stack in parse_backtraces(text).items():
                if not stack:
                    continue
                label = label_for(stack, header)
                self_hits[label][stack[0]] += 1
                for name in set(stack):
                    incl_hits[label][name] += 1
                stacks[label][tuple(stack[:15])] += 1
            sys.stdout.write("\r  %d/%d" % (i + 1, a.count))
            sys.stdout.flush()
            if (i + 1) % 10 == 0:
                write_report(False)  # Keep what we have if the connection dies.
        print()
    finally:
        if raw:
            write_report(True)


if __name__ == "__main__":
    main()
