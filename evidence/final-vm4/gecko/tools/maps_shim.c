/* ff-gecko: log /proc/self/maps at process exit so host reference traces
 * (strace -k addresses) can be converted to library-relative offsets. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

__attribute__((destructor)) static void dump_maps(void)
{
    const char *p = getenv("MAPLOG");
    if (!p) p = "/tmp/opencode/gecko-host/maps.log";
    FILE *o = fopen(p, "a");
    if (!o) return;
    FILE *m = fopen("/proc/self/maps", "r");
    if (m) {
        char line[1024];
        while (fgets(line, sizeof(line), m)) fputs(line, o);
        fclose(m);
    }
    fprintf(o, "----\n");
    fclose(o);
}
