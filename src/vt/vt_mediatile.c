/* vt_mediatile.c -- Native PS5 Media tab WebApp tile registration. */
#include "vt_mediatile.h"
#include "vt_config.h"
#include "vt_icon_data.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#ifndef HOST_TEST
#include <ps5/kernel.h>
int sceAppInstUtilInitialize(void);
int sceAppInstUtilAppInstallAll(void *);
#endif

/* Is this file, byte for byte, what it should be? Two pictures can be of the same size. */
static int same_file(const char *path, const void *want, size_t len) {
    const uint8_t *w = want;
    uint8_t b[4096];
    size_t at = 0u, n;
    int same = 1;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    while (same && (n = fread(b, 1, sizeof(b), f)) > 0u) {
        same = n <= len - at && memcmp(b, w + at, n) == 0;
        at += n;
    }
    fclose(f);
    return same && at == len;
}
/* The system did not take the tile. Once more at each of the next two starts, and then no more: every try holds the start up for some six seconds, and it is not
 * known whether an answer other than 0 means that there is no tile. 1 = the next start tries again. */
#define TILE_TRIES 3u
static int tile_again(const char *path) {
    unsigned n = 0u;
    FILE *f = fopen(path, "r");
    if (f) {
        if (fscanf(f, "%1u", &n) != 1) n = 0u;
        fclose(f);
    }
    if (++n >= TILE_TRIES) {
        remove(path);
        return 0;
    }
    f = fopen(path, "w");
    if (!f) return 0;                   /* it cannot be counted: not every time */
    fprintf(f, "%u\n", n);
    return fclose(f) == 0;
}
#ifdef HOST_TEST
int vt_mediatile_test_again(const char *path) { return tile_again(path); }
int vt_mediatile_test_same(const char *path, const void *want, size_t len) { return same_file(path, want, len); }
#endif
static int write_file_bytes(const char *path, const void *buf, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(buf, 1, len, f);
    fclose(f);
    return (n == len) ? 0 : -1;
}

int vt_mediatile_setup(uint16_t web_port,
                       void (*log_fn)(const char *lvl, const char *fmt, ...)) {
#ifdef HOST_TEST
    (void)web_port; (void)log_fn; (void)write_file_bytes;
    return 0;
#else
    char base_dir[128], sys_dir[128], param_path[160], icon_path[160];
    snprintf(base_dir,   sizeof(base_dir),   "/user/app/%s", VT_TITLE_ID);
    snprintf(sys_dir,    sizeof(sys_dir),    "/user/app/%s/sce_sys", VT_TITLE_ID);
    snprintf(param_path, sizeof(param_path), "%s/param.json", sys_dir);
    snprintf(icon_path,  sizeof(icon_path),  "%s/icon0.png", sys_dir);

    char param[512];
    int plen = snprintf(param, sizeof(param),
        "{\n"
        "  \"applicationCategoryType\": 65536,\n"
        "  \"titleId\": \"%s\",\n"
        "  \"deeplinkUri\": \"http://127.0.0.1:%u/\",\n"
        "  \"localizedParameters\": {\n"
        "    \"defaultLanguage\": \"en-US\",\n"
        "    \"en-US\": {\n"
        "      \"titleName\": \"" VT_NAME "\"\n"
        "    }\n"
        "  }\n"
        "}\n",
        VT_TITLE_ID, (unsigned)web_port);

    /* Skip slow (~6s) AppInstUtil re-registration if tile assets already match on disk */
    if (plen > 0 && same_file(param_path, param, (size_t)plen) && same_file(icon_path, VT_ICON_PNG, sizeof(VT_ICON_PNG))) {
        if (log_fn)
            log_fn("INFO", "mediatile: %s already registered (skipping 6s reinstall)", VT_TITLE_ID);
        return 0;
    }

    int rc = sceAppInstUtilInitialize();
    if (rc != 0) {
        if (log_fn) log_fn("WARN", "mediatile: sceAppInstUtilInitialize -> 0x%08x", rc);
        return -1;
    }

    mkdir("/user/app", 0700);
    mkdir(base_dir, 0755);
    mkdir(sys_dir, 0755);

    if (plen <= 0 ||
        write_file_bytes(param_path, param, (size_t)plen) != 0 ||
        write_file_bytes(icon_path, VT_ICON_PNG, sizeof(VT_ICON_PNG)) != 0) {
        if (log_fn) log_fn("WARN", "mediatile: failed to write %s assets", VT_TITLE_ID);
        return -1;
    }

    typedef int (*install_dir_fn_t)(const char *, const char *, void *);
    install_dir_fn_t fn_inst = NULL;
    uint32_t handle = 0;
    if (kernel_dynlib_handle(-1, "libSceAppInstUtil.sprx", &handle) == 0) {
        fn_inst = (install_dir_fn_t)kernel_dynlib_resolve(-1, handle, "Wudg3Xe3heE");
    }

    if (fn_inst) {
        rc = fn_inst(VT_TITLE_ID, "/user/app/", NULL);
    } else {
        rc = sceAppInstUtilAppInstallAll(NULL);
    }

    if (log_fn)
        log_fn("INFO", "mediatile: registered %s in Media tab (rc=0x%08x)", VT_TITLE_ID, rc);
    if (rc == 0)
        remove(VT_DATA_DIR "/tile.txt");
    else if (tile_again(VT_DATA_DIR "/tile.txt"))
        remove(param_path);         /* the files alone would look like a tile that is registered */
    return (rc == 0) ? 0 : -1;
#endif
}
