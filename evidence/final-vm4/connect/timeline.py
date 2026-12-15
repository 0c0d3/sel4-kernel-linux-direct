#!/usr/bin/env python3
"""ff-connect: compact timeline of the syscalls that matter for the URL flow.

Usage: timeline.py LOG
Prints, in order: socket(), connect(), poll/ppoll/epoll socket probes,
[net] stack events, fork/exec, and the Firefox terminal lines.
"""
import re, sys

pat = re.compile(
    r"(\[disp\] socket pid=.*)"
    r"|(\[disp\] connect pid=.*)"
    r"|(\[poll\] (?:tid|probe).*)"
    r"|(\[epoll\] scan .*)"
    r"|(\[net\] (?:socket|connect|LINK|DNS|TCP|send|recv|poll).*)"
    r"|(\[disp\] fork.*)"
    r"|(\[disp\] vfork.*)"
    r"|(\[disp\] pid=\d+ execve.*)"
    r"|(Failure taking screenshot.*)"
    r"|(Screenshot saved.*)"
    r"|(ff_rc_is.*)"
    r"|(ZM_PNG.*)"
)

def clean(path):
    return open(path, "rb").read().replace(b"\x00", b"").decode("utf-8", "replace")

for path in sys.argv[1:]:
    print(f"== {path}")
    for line in clean(path).splitlines():
        m = pat.search(line)
        if m:
            print(line.strip()[:300])
