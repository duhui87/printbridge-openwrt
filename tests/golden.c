/* Golden PWG raster -> ZjStream test, adapted from upstream tests/golden.c. */
#include "../core/raster.c"
#include <stdio.h>

int main(void)
{
    Page p = {.width = 1024, .height = 700, .stride = 128, .buf = malloc(CAP)};
    if (!p.buf)
        return 1;
    p.s.file = &p;
    p.s.byte_out = output;
    for (int i = 0; i < 700; i++) {
        if (fread(p.lines[i & 1], 128, 1, stdin) != 1)
            return 1;
        line(&p);
    }
    int n = finish(&p);
    if (n <= 0)
        return 1;
    fwrite(p.buf, 1, (size_t)n, stdout);
    return 0;
}
