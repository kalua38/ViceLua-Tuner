/* Host check: fg_guard.h switches everything on because this very code was proven on the console, and knows it by four numbers. After any change of a runtime,
 * of the copy or of a shader this fails: then it is other code, and it has to be proven again before the new numbers may go into fg_guard.h. From src/, after make:
 * cc -DHOST_TEST -Icore -Ifg -Ivt -I. tests/test_ids.c -o /tmp/ids && /tmp/ids */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fg_guard.h"
#include "fg_runtime_blob.h"
#include "fg_shader_blob.h"
#include "fg_shaderx_blob.h"
static uint32_t hash(uint32_t h, const void *p, size_t n) {     /* xom_hash in fg_host.c */
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x01000193u;
    return h;
}
int main(void) {
    const uint32_t none = 0x811c9dc5u, inter = hash(none, FG_INTER_CODE, FG_INTER_LEN), pre = hash(none, FG_INTER_PRE_CODE, FG_INTER_PRE_LEN), fill = hash(none, FG_FILL_CODE, FG_FILL_LEN);
    uint32_t h = hash(none, FG_COPY_CODE, sizeof(FG_COPY_CODE));                                   /* the order of xom_fg_build_id */
    h = hash(h, FG_COPY_PM4, sizeof(FG_COPY_PM4));
    h = hash(h, FG_SHADER_BLOB, sizeof(FG_SHADER_BLOB));
    h = hash(h, FG_RUNTIME_FULL_BLOB, sizeof(FG_RUNTIME_FULL_BLOB));
    h = hash(h, FG_RUNTIME_BLOB, sizeof(FG_RUNTIME_BLOB));
    h = hash(h, FG_RUNTIME_ONLY60_BLOB, sizeof(FG_RUNTIME_ONLY60_BLOB)) ^ FG_ONLY60_ID;
    printf("built %08x %08x %08x %08x, proven %08x %08x %08x %08x\n", h, inter, pre, fill, FG_BEST_CODE, FG_BEST_INTER, FG_BEST_PRE, FG_BEST_FILL);
    if (fg_best_code(h, (const uint32_t[4]){ 0u, inter, pre, fill })) return puts("ids fine") < 0;
    puts("ids WRONG: not the code that was proven");
    return 1;
}
