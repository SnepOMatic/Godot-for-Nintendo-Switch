# switch_gdb_profile.py - sampling profiler for a Godot NRO via Atmosphere's GDB stub.
#
# Pauses the game every PERIOD seconds, records each thread's backtrace, lets it
# run again, and at the end prints the hottest functions and call stacks. Good
# for "where do these 90 seconds of loading go?".
#
# Setup (once): sdmc:/atmosphere/config/system_settings.ini
#     [atmosphere]
#     enable_htc = u8!0x0
#     enable_standalone_gdbstub = u8!0x1
# then reboot. The stub listens on port 22225.
#
# Use (devkitPro's gdb):
#   aarch64-none-elf-gdb -q
#   (gdb) target extended-remote 192.168.0.33:22225
#   (gdb) monitor get info              # lists processes; the NRO runs as "hbloader"
#                                       # (or the title you launched it from)
#   (gdb) attach 0x<pid>
#   (gdb) add-symbol-file bin/godot.switch.opt.64 -o 0x<base>
#         # <base> = "Switch: module base 0x..." near the top of godot.log
#   (gdb) source scripts/switch_gdb_profile.py
#   (gdb) gprof 120 0.5                 # 120 samples, one every 0.5 s
#
# Start sampling as soon as the boot splash shows. The game runs between samples
# (each pause costs a few ms over Wi-Fi). Results go to the console and to
# switch_profile.txt (raw stacks, for a closer look).
#
# Tip: the main thread is the one whose stack ends in main()/Main::iteration;
# with deko3d the render thread is VisualServerWrapMT::thread_loop.

import collections
import threading
import time

import gdb


class _Sampler:
    def __init__(self, count, period, depth):
        self.count = count
        self.period = period
        self.depth = depth
        self.taken = 0
        self.self_hits = {}  # thread name -> Counter(function)
        self.incl_hits = {}  # thread name -> Counter(function, counted once per stack)
        self.stacks = {}  # thread name -> Counter(stack tuple)
        self.done = threading.Event()

    def _thread_label(self, thread):
        frames = []
        f = gdb.newest_frame()
        while f is not None and len(frames) < 64:
            frames.append(f.name() or "??")
            f = f.older()
        bottom = " ".join(frames[-4:])
        if "thread_loop" in bottom and "VisualServerWrapMT" in bottom:
            return "render"
        if "main" in frames[-1:] or "Main::iteration" in " ".join(frames):
            return "main"
        return "thread %d (%s)" % (thread.num, frames[-1] if frames else "?")

    def _record(self):
        for thread in gdb.selected_inferior().threads():
            try:
                thread.switch()
                label = self._thread_label(thread)
                f = gdb.newest_frame()
                stack = []
                while f is not None and len(stack) < self.depth:
                    stack.append(f.name() or ("0x%x" % f.pc()))
                    f = f.older()
            except gdb.error:
                continue
            if not stack:
                continue
            self.self_hits.setdefault(label, collections.Counter())[stack[0]] += 1
            inc = self.incl_hits.setdefault(label, collections.Counter())
            for name in set(stack):
                inc[name] += 1
            self.stacks.setdefault(label, collections.Counter())[tuple(stack)] += 1

    def on_stop(self, event):
        if self.taken >= self.count:
            return
        self._record()
        self.taken += 1
        if self.taken >= self.count:
            gdb.events.stop.disconnect(self.on_stop)
            self.done.set()
            gdb.post_event(self.report)
            gdb.post_event(lambda: gdb.execute("continue &"))
            return
        gdb.post_event(lambda: gdb.execute("continue &"))

    def timer(self):
        while not self.done.is_set():
            time.sleep(self.period)
            if self.done.is_set():
                break
            gdb.post_event(lambda: gdb.execute("interrupt"))

    def report(self):
        out = []
        for label in sorted(self.self_hits):
            n = sum(self.self_hits[label].values())
            out.append("=== %s: %d samples" % (label, n))
            out.append("  -- self (where the CPU actually was):")
            for name, hits in self.self_hits[label].most_common(20):
                out.append("  %5.1f%%  %s" % (100.0 * hits / n, name))
            out.append("  -- inclusive (on the stack):")
            for name, hits in self.incl_hits[label].most_common(30):
                out.append("  %5.1f%%  %s" % (100.0 * hits / n, name))
            out.append("  -- top stacks:")
            for stack, hits in self.stacks[label].most_common(5):
                out.append("  %d x" % hits)
                for name in stack[:12]:
                    out.append("        %s" % name)
        text = "\n".join(out)
        print(text)
        with open("switch_profile.txt", "w") as fh:
            fh.write(text + "\n")
        print("(saved to switch_profile.txt)")


class GProfCommand(gdb.Command):
    """gprof COUNT PERIOD [DEPTH]: sample every thread's stack COUNT times, PERIOD seconds apart."""

    def __init__(self):
        super(GProfCommand, self).__init__("gprof", gdb.COMMAND_USER)

    def invoke(self, arg, from_tty):
        args = gdb.string_to_argv(arg)
        count = int(args[0]) if len(args) > 0 else 60
        period = float(args[1]) if len(args) > 1 else 0.5
        depth = int(args[2]) if len(args) > 2 else 40
        gdb.execute("set pagination off")
        gdb.execute("set print thread-events off")
        s = _Sampler(count, period, depth)
        gdb.events.stop.connect(s.on_stop)
        threading.Thread(target=s.timer, daemon=True).start()
        print("gprof: %d samples every %.2fs; the game keeps running in between." % (count, period))
        gdb.execute("continue &")


GProfCommand()
