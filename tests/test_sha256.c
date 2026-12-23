#include "../src/sha256.h"
#include <stdio.h>
#include <string.h>

static int check(const char *msg, const char *expect)
{
    uint8_t h[32];
    char out[65];
    pb_sha256((const uint8_t *)msg, strlen(msg), h);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[i * 2] = hex[h[i] >> 4];
        out[i * 2 + 1] = hex[h[i] & 15];
    }
    out[64] = 0;
    if (strcmp(out, expect) != 0) {
        fprintf(stderr, "FAIL %s\n got %s\n exp %s\n", msg, out, expect);
        return 1;
    }
    return 0;
}

int main(void)
{
    int fail = 0;
    fail += check("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    fail += check("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    fail += check("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                  "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    if (!fail)
        printf("SHA-256 vectors OK\n");
    return fail ? 1 : 0;
}
