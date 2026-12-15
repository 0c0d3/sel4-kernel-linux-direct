import gdb, re

class CW(gdb.Breakpoint):
    def __init__(self):
        super().__init__('pthread_cond_wait', internal=False)
        self.n = 0
        self.pid = None
        self.segs = []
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
        if self.pid is None:
            self.pid = inf.pid
        if not self.segs or self.n % 10 == 0:
            self.load_maps(self.pid)
        th = gdb.selected_thread()
        if th is None or th.ptid[1] != self.pid:
            return False
        self.n += 1
        try: cond = int(gdb.parse_and_eval('$rdi'))
        except Exception: cond = 0
        frames = []
        f = gdb.newest_frame()
        for _ in range(12):
            if f is None: break
            try: pc = f.pc()
            except Exception: break
            o = self.xuloff(pc)
            if o is not None: frames.append(f"xul+0x{o:x}")
            else:
                try: frames.append(f.name() or f'??@{pc:#x}')
                except Exception: frames.append('??')
            f = f.older()
        print(f"CW#{self.n} cond={cond:#x} nseg={len(self.segs)} :: " + " < ".join(frames), flush=True)
        return False

CW()
print("breakpoint installed", flush=True)
