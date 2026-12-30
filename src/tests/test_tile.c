/* The tile on the console is made again when its name or its picture is another one, also when the new picture has the same size.
 * From src/: cc -DHOST_TEST -Ivt -I. tests/test_tile.c vt/vt_mediatile.c -o /tmp/t && /tmp/t */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vt_config.h"
#include "vt_icon_data.h"
int vt_mediatile_test_same(const char *path, const void *want, size_t len);
int vt_mediatile_test_again(const char *path);
static void put(const char *p, const void *d, size_t n) { FILE *f = fopen(p, "wb"); assert(f && fwrite(d, 1, n, f) == n && fclose(f) == 0); }
int main(void) {
    static unsigned char b[sizeof(VT_ICON_PNG) + 1u];
    char p[256];
    const size_t n = sizeof(VT_ICON_PNG);
    snprintf(p, sizeof(p), "%s/tile.png", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    remove(p); assert(!vt_mediatile_test_same(p, VT_ICON_PNG, n));
    memcpy(b, VT_ICON_PNG, n); put(p, b, n); assert(vt_mediatile_test_same(p, VT_ICON_PNG, n));
    b[n - 1u] ^= 1u; put(p, b, n); assert(!vt_mediatile_test_same(p, VT_ICON_PNG, n));
    b[n - 1u] ^= 1u; put(p, b, n + 1u); assert(!vt_mediatile_test_same(p, VT_ICON_PNG, n));
    put(p, b, n - 1u); assert(!vt_mediatile_test_same(p, VT_ICON_PNG, n));
    remove(p);
    /* the system refuses it at every start: three tries, then it is left alone; another picture later has its three again */
    for (int k = 0; k < 2; k++) { assert(vt_mediatile_test_again(p) && vt_mediatile_test_again(p) && !vt_mediatile_test_again(p)); }
    assert(!vt_mediatile_test_again("/no/such/place/t.txt"));
    assert(!strcmp(VT_NAME, "ViceLua Tuner") && !strcmp(VT_VERSION, "1.2.2"));
    puts("the tile: ok");
    return 0;
}
