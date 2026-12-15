# ff-page cycle notes (working notes; final table goes to evidence/final-vm4/page/RESULT.md)

Base: /tmp/opencode/sel4-direct7/ff-deadlock -> copied to /tmp/opencode/sel4-direct7/ff-page
(before edits: base-proj/ in the sandbox). Kernel pristine cfefdf28... throughout.

| # | log | what | terminal / observation | fix |
|---|-----|------|------------------------|-----|
| 0 | page-boot-0-repro | reproduce --version | Mozilla Firefox 162.0, status_ffbin=0 | baseline |
| 1 | page-boot-1-net-num | W2 socket bridge ported to ff-deadlock; wget http://10.0.2.2:18080 | HTML with FF-PAGE-MARKER, wget-num-rc=0 | bridge works |
| 2 | page-boot-2-dns | nslookup linuxfoundation.org | DNS resolved 3.131.150.69 but nslookup printed server address | A+AAAA parallel queries overwrote one reply slot |
| 3 | page-boot-3-dns2 | after DNS reply queue (4 slots) | nslookup-rc=0, Address: 3.131.150.69 | queue fix |
| 4 | page-boot-4-ff-local | first Firefox run | GTK "running setuid" -> VMFault 0x43642434 | investigate creds |
| 5 | page-boot-5-ff-local-lp | anon demand LargePages | exit 255 | 4K anon pages |
| 6 | page-boot-6-ff-local-dbg | filemap debug | libnspr4 vn_version=0 | non-fixed mmap overlapped existing pages |
| 7 | page-boot-7-ff-local-dbg2 | munmap/overlap debug | stale pages over new filemap | - |
| 8 | page-boot-8-ff-local-gap | mmap gap search | null deref in free() | demote lost pages (break on CNode full) |
| 9 | page-boot-9-ff-local-lazy | lazy demote (skip clean file pages) | still crash | CNode capacity |
| 10 | page-boot-10-ff-local-hole | demote anon -> holes | killed at 4f588028 | large map preempted by 4K anon allocations |
| 11 | page-boot-11-ff-local-pieces | LargePage over adjacent filemaps | XPCOM verneed again | still shadowed |
| 12 | page-boot-12-ff-local-probe | envprobe | uid=0 euid=0, AT_SECURE=0 | GTK path unclear |
| 13 | page-boot-13-ff-local-cred | cred syscall logs | getresuid writes 3 words at first ptr | fix to 3 pointers |
| 14 | page-boot-14-ff-local-resuid | (built before edit landed - driver race) | stale binary | rebuild |
| 15 | page-boot-15-ff-local-resuid2 | correct build | MOZ_CRASH isNone/isSome | pthread_getattr_np failed |
| 16 | page-boot-16-ff-local-path | filemap path names, open-fail | libxul loaded | - |
| 17 | page-boot-17-ff-local-maps | /proc/self/maps synthetic | same assert | - |
| 18 | page-boot-18-ff-local-pth | pthprobe: getattr_np=14 | sched_getaffinity returned EFAULT | a1/a2/a3 order wrong (pid,len,mask) |
| 19 | page-boot-19-ff-local-pth2 | pthprobe with getrlimit/affinity | getaffinity=-1 errno=14 | same |
| 20 | page-boot-20-ff-local-aff | affinity fixed | getattr_np=0 | need stack_end < stack top |
| 21 | page-boot-21-ff-local-maps2 | strict stack_end check | same MOZ_CRASH | align maps top up |
| 22 | page-boot-22-ff-local-pstat | page stats: 4.3k entries, CNode full | - | capacity |
| 23 | page-boot-23-ff-local-trim | trimmed rootfs | further | - |
| 24 | page-boot-24-ff-local-log | MOZ_LOG nsThread | threads up to HTML5 Parser, then MOZ_CRASH | - |
| 25 | page-boot-25-ff-local-bt | library-annotated stack | MOZ_CRASH(!res) from pthread_getattr_np | - |
| 26 | page-boot-26-ff-local-pstat2 | pstat at crash | 6213 entries, free_n=0 | - |
| 27 | page-boot-27-ff-local-gapfill | LargePage zero-fills non-filemap gaps | more LargePages | still capacity |
| 28 | page-boot-28-ff-local-min | minimal rootfs | same crash | not rootfs |
| 29 | page-boot-29-ff-local-jspref | JS prefs + MOZ_LOG | same | - |
| 30 | page-boot-30-ff-local-gdb | QEMU -s, hbreak | TCG ignored hbreak | - |
| 31 | page-boot-31-ff-local-gdb2 | gdb attach + sw break | breakpoint hit while shell ran (wrong PT); ring shows mmap 2GiB = -12 | MMAP_REGION_HIGH 1GiB |
| 32 | page-boot-32-ff-local-mmap16g | MMAP_REGION_HIGH 16GiB | further | - |
| 33 | page-boot-33-bootonly | delete image-frame caps experiment | kernel cap fault | reverted (kernel revokes mappings here) |
| 34 | page-boot-34-ff-local-swap | RAM swap arena (LargePage-backed) | swap used, 16k registry cap hit | MAX_PAGES 65536 + find_page cache |
| 35 | page-boot-35-ff-local-maxpg | MAX_PAGES 65536 | LRU ping-pong livelock (evict just-faulted page) | page_age desync on swap-remove |
| 36 | page-boot-36-ff-local-lru | age sync + recent-fault filter | much further (libepoxy/GTK), still slow/thrash | BSS -> arena |
| 37 | page-boot-37-ff-local-arena | per-proc page registry arena (BSS 18.1MB -> 2.8MB) | mmap cursor 4GB+, MOZ_RELEASE_ASSERT(mHandle.IsValid() && mMapping.IsValid()) | /dev/shm missing |
| 38 | page-boot-38-ff-local-reason | crash-reason reader added | reason empty (needs indirection) | - |
| 39 | page-boot-39-ff-local-reason2 | second indirection | reason still empty; open /dev/shm/org.mozilla.ipc.4.0 -> -2 | add /dev/shm + /proc/stat + CPU topology |
| 40 | page-boot-40-ff-local-shm | /dev/shm present | (running) | |
| 41 | page-boot-41-shmtest | /dev/shm shell test | create/cat/rm work | - |
| 42 | page-boot-42-shmtest2 | shm_open O_CREAT\|O_EXCL in guest | EEXIST on a fresh name | open() returned EEXIST after creating the file itself |
| 43 | page-boot-43-shmtest3 | after fix | shm_open/ftruncate/mmap/write/unlink all OK | track `created` flag in do_open_common |
| 44 | page-boot-44-ff-local-shm2 | Firefox with shm | long run, hang at 420s timeout | - |
| 45 | page-boot-45-ff-local-long | 30-min timeout | ff-rc=139, corrupted jump ip=0x341e6 | - |
| 46 | page-boot-46-ff-local-term | demand-before-dump restructure | ip=0x9d890 (PLT stub of libstdc++), ff-rc=139 | - |
| 47 | page-boot-47-ff-local-lddebug | LD_DEBUG=bindings | ld.so binding trace; [dynld] ERROR unresolved clock_gettime |
| 48 | page-boot-48-ff-local-jslot | bias unresolved JUMP_SLOT addend in F4 | same ip=0x9d890 | not sufficient |
| 49 | page-boot-49-ff-local-bindnow | LD_BIND_NOW=1 | same ip=0x9d890 | lazy binding not the cause |
| 50 | page-boot-50-chrono | C++ reproducer | libstdc++ not in rootfs (127) | - |
| 51 | page-boot-51-ff-local-got | GOT dump diagnostic | GOT at 30477430 == file initial values (never relocated) | - |
| 52 | page-boot-52-ff-local-noeager | eager file LargePages disabled | NEW terminal: MOZ_RELEASE_ASSERT(GetHeader().mMagic == kSharedStringMapMagic) | shared MAP_SHARED copies not shared |
| 53 | page-boot-53-ff-local-shared | shared page cache for MAP_SHARED dyn files | (running) | |
