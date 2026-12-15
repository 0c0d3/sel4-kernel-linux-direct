import gdb, re

MAGIC = {0x5a00d32, 0x62add44, 0x62adac1, 0x62097c8, 0x41e209a}

class Watcher(gdb.Breakpoint):
    def __init__(self, addr, cond, owner, xuloff):
        super().__init__(f'*(int*){addr}', type=gdb.BP_WATCHPOINT, wp_class=gdb.WP_WRITE)
        self.addr = addr; self.cond = cond; self.owner = owner; self.xuloff = xuloff
    def stop(self):
        th = gdb.selected_thread()
        tid = th.ptid[1] if th else -1
        if tid == self.owner:
            return False
        frames = []
        f = gdb.newest_frame()
        for _ in range(14):
            if f is None: break
            try:
                pc = f.pc(); o = self.xuloff(pc)
                frames.append(f"xul+0x{o:x}" if o is not None else f"{f.name() or '??'}@{pc:#x}")
            except Exception:
                frames.append('??')
            f = f.older()
        print(f"WATCH cond={self.cond:#x} addr={self.addr:#x} writer_tid={tid} :: " + " < ".join(frames), flush=True)
        return False

class CW(gdb.Breakpoint):
    def __init__(self):
        super().__init__('pthread_cond_wait', internal=False)
        self.n = 0; self.pid = None; self.segs = []; self.armed = set()
    def load_maps(self, pid):
        self.segs = []
        try:
            for ln in open(f'/proc/{pid}/maps'):
                m = re.match(r'([0-9a-f]+)-([0-9a-f]+)\s+\S+\s+([0-9a-f]+)\s+\S+\s+\d+\s+(\S+)$', ln.strip())
                if m and m.group(4).endswith('libxul.so'):
                    self.segs.append((int(m.group(1),16), int(m.group(2),16), int(m.group(3),16)))
        except Exception:
            pass
    def xuloff(self, pc):
        for s,e,fo in self.segs:
            if s <= pc < e: return fo + (pc - s)
        return None
    def stop(self):
        inf = gdb.selected_inferior()
        if self.pid is None: self.pid = inf.pid
        if not self.segs or self.n % 5 == 0: self.load_maps(self.pid)
        th = gdb.selected_thread()
        if th is None or th.ptid[1] != self.pid: return False
        self.n += 1
        offs = set()
        f = gdb.newest_frame()
        while f is not None:
            try: pc = f.pc()
            except Exception: break
            o = self.xuloff(pc)
            if o is not None: offs.add(o)
            f = f.older()
        if MAGIC <= offs:
            try: cond = int(gdb.parse_and_eval('$rdi'))
            except Exception: cond = 0
            if cond and cond not in self.armed:
                self.armed.add(cond)
                # __g_signals[0] at cond+0x28, [1] at cond+0x2c
                Watcher(cond + 0x28, cond, self.pid, self.xuloff)
                Watcher(cond + 0x2c, cond, self.pid, self.xuloff)
                print(f"ARMED cond={cond:#x} at CW#{self.n} (magic chain matched)", flush=True)
        return False

CW()
print("breakpoint installed", flush=True)
