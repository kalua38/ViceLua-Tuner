/* vt_web.c -- Lightweight single-thread select() HTTP server for PS5 & host. */
#include "vt_web.h"
#include "vt_icon_data.h"
#include "vt_ui_blob.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

int vt_web_get_local_ip(char *buf, size_t cap) {
    if (!buf || cap < 16) return -1;
    snprintf(buf, cap, "<PS5-IP>");

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port   = htons(53);
    dst.sin_addr.s_addr = htonl(0x01010101u); /* 1.1.1.1 (no packet sent) */

    if (connect(fd, (struct sockaddr *)&dst, sizeof(dst)) == 0) {
        struct sockaddr_in local;
        socklen_t len = sizeof(local);
        if (getsockname(fd, (struct sockaddr *)&local, &len) == 0) {
            const char *ip = inet_ntoa(local.sin_addr);
            if (ip && strcmp(ip, "0.0.0.0") != 0 && strcmp(ip, "127.0.0.1") != 0) {
                snprintf(buf, cap, "%s", ip);
                close(fd);
                return 0;
            }
        }
    }
    close(fd);
    return -1;
}

int vt_web_start(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family      = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port        = htons(port);

    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 8) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

void vt_web_stop(int srv_fd) {
    if (srv_fd >= 0) close(srv_fd);
}

/* One thread does all of it, so nobody on the other side of a connection may keep the looks at the game waiting: the masks of the
 * interface are on loan for 300 ms, and the brake looks every half second. A look every 12 ms, whatever the phone does. */
#define CLIENT_SEND_MS  3000u       /* for one answer, */
#define CLIENT_STALL_MS 1000u       /*   and without a single byte */
#define CLIENT_READ_MS  1500u       /* for the whole request, */
#define CLIENT_FIRST_MS 1000u       /*   and until it begins; */
#define CLIENT_MUTE_MS   250u       /*   while somebody else waits, only so long: browsers open connections that they may never use */
/* Until fd can be written (or read), or there is no more time: 0 = now. other: a second one to look at, -1 = none; *also = it has something. */
static int wait_fd(int fd, int to_write, unsigned long ms, int other, int *also) {
    extern unsigned long vt_bridge_trace_look(void);
    const unsigned long from = vt_bridge_trace_look();
    for (;;) {
        struct timeval tv = { 0, 12000 };
        fd_set rd, wr;
        int rc;
        FD_ZERO(&rd);
        FD_ZERO(&wr);
        FD_SET(fd, to_write ? &wr : &rd);
        if (other >= 0)
            FD_SET(other, &rd);
        rc = select((fd > other ? fd : other) + 1, &rd, &wr, NULL, &tv);
        if (rc > 0 && FD_ISSET(fd, to_write ? &wr : &rd))
            return 0;
        if (rc < 0 && errno != EINTR)
            return -1;
        if (rc > 0 && also) {
            *also = 1;
            other = -1;                         /* known: from here on only the clock counts */
        }
        if (vt_bridge_trace_look() - from >= (also && *also ? CLIENT_MUTE_MS : ms))
            return -1;
    }
}

static int send_all(int fd, const char *data, size_t len) {     /* 0 = all of it */
    extern unsigned long vt_bridge_trace_look(void);
    const unsigned long from = vt_bridge_trace_look();
    size_t sent = 0;
#ifdef MSG_NOSIGNAL
    const int flags = MSG_NOSIGNAL | MSG_DONTWAIT;
#else
    const int flags = MSG_DONTWAIT;
#endif
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent < 16384u ? len - sent : 16384u, flags);
        if (n > 0)
            sent += (size_t)n;
        else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
            return -1;
        else if (vt_bridge_trace_look() - from >= CLIENT_SEND_MS || wait_fd(fd, 1, CLIENT_STALL_MS, -1, NULL) != 0)
            return -1;
    }
    return 0;
}

/* The trace of fg_measure=, up to 2 MiB. The looks at the game go on meanwhile, every 12 ms as always; everything else
 * waits, the shortcuts too, so a connection that is too slow for it is cut. */
#define TRACE_SEND_MS  10000u       /* in all */
#define TRACE_STALL_MS 3000u        /* without a single byte */
static void send_part(int fd, const char *path, const char *name, off_t at, off_t most) {     /* most 0: to the end */
    extern unsigned long vt_bridge_trace_look(void);
    extern void vt_bridge_trace_cut(unsigned long sent, unsigned long size, unsigned long ms, int slow);
    const size_t piece = 32768u;
    char *buf = (char *)malloc(piece);
    struct stat st;
    const off_t begin = at;
    off_t end = 0;
#ifdef MSG_NOSIGNAL
    const int flags = MSG_NOSIGNAL;
#else
    const int flags = 0;
#endif
    int f = open(path, O_RDONLY);
    if (!buf || f < 0 || fstat(f, &st) != 0 || st.st_size <= at) {
        static const char none[] = "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: 13\r\nConnection: close\r\n\r\n(nothing yet)";
        send_all(fd, none, sizeof(none) - 1u);
    } else {
        end = most && st.st_size - at > most ? at + most : st.st_size;
        int n = snprintf(buf, piece, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                         "Content-Disposition: attachment; filename=\"%s\"\r\n"
                         "Content-Length: %lld\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", name, (long long)(end - begin));
        unsigned long from = vt_bridge_trace_look(), now = from, moved = from;
        int room = 65536;                       /* a big one hides for seconds whether the other side still takes anything */
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
        int bad = send_all(fd, buf, (size_t)n) != 0 || fcntl(fd, F_SETFL, O_NONBLOCK) != 0;     /* nothing else uses it any more */
        while (!bad && at < end && now - from < TRACE_SEND_MS && now - moved < TRACE_STALL_MS) {
            struct timeval tv = { 0, 12000 };
            fd_set w;
            int rc;
            FD_ZERO(&w);
            FD_SET(fd, &w);
            rc = select(fd + 1, NULL, &w, NULL, &tv);
            if (rc > 0) {
                size_t want = end - at < (off_t)piece ? (size_t)(end - at) : piece;
                ssize_t r = pread(f, buf, want, at);
                if (r <= 0)
                    break;
                r = send(fd, buf, (size_t)r, flags);
                if (r > 0) {
                    at += r;
                    moved = now;
                } else {
                    bad = r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR);    /* it hung up */
                }
            } else if (rc < 0 && errno != EINTR) {
                bad = 1;
            }
            now = vt_bridge_trace_look();
        }
        if (at < end)                           /* the other side sees it too: less came than was announced */
            vt_bridge_trace_cut((unsigned long)(at - begin), (unsigned long)(end - begin), now - from, now - from >= TRACE_SEND_MS);
    }
    if (f >= 0)
        close(f);
    free(buf);
}

static void send_file(int fd, const char *path, const char *name) { send_part(fd, path, name, 0, 0); }

static void send_response(int fd, const char *status, const char *ctype,
                          const char *body, size_t body_len) {
    char hdr[256];
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        status, ctype, body_len);
    if (hlen > 0) send_all(fd, hdr, (size_t)hlen);
    if (body && body_len > 0) send_all(fd, body, body_len);
}

/* /api/status, with what became of every change in front of the rest: "say" (vt_say.h). */
static void send_status(int fd, const char *j, size_t len) {
    extern int vt_bridge_say_json(char *buf, size_t cap);
    static char all[24576];                 /* one thread; and not on its stack */
    int n = vt_bridge_say_json(all + 7, 8192u);
    if (n <= 0 || len < 2u || 8u + (size_t)n + len - 1u > sizeof(all)) {
        send_response(fd, "200 OK", "application/json", j, len);
        return;
    }
    memcpy(all, "{\"say\":", 7u);
    all[7 + n] = ',';
    memcpy(all + 8 + n, j + 1, len - 1u);
    send_response(fd, "200 OK", "application/json", all, 8u + (size_t)n + len - 1u);
}

/* The log: the longest answer there is. */
static void send_log(int fd, const char *body, size_t len) {
    send_response(fd, "200 OK", "text/plain; charset=utf-8", body, len);
}

static void send_ui_html(int fd) {
    send_response(fd, "200 OK", "text/html; charset=utf-8",
                  (const char *)VT_UI_HTML, sizeof(VT_UI_HTML));
}

static void parse_form_kv(char *body, void (*cb)(const char *k, const char *v, void *ctx),
                          void *ctx) {
    char *p = body;
    while (p && *p) {
        char *amp = strchr(p, '&');
        if (amp) *amp = '\0';
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = '\0';
            cb(p, eq + 1, ctx);
        }
        p = amp ? (amp + 1) : NULL;
    }
}

extern void vt_bridge_say_key(const char *key);         /* the user has touched this one (vt_say.h) */
static void slider_kv_cb(const char *k, const char *v, void *ctx) {
    struct vt_sliders *sl = (struct vt_sliders *)ctx;
    float fv = (float)atof(v);
    uint32_t uv = (uint32_t)strtoul(v, NULL, 10);
    vt_bridge_say_key(k);

    if      (strcmp(k, "saturation") == 0)    sl->saturation = fv;
    else if (strcmp(k, "contrast") == 0)      sl->contrast = fv;
    else if (strcmp(k, "exposure") == 0)      sl->exposure = fv;
    else if (strcmp(k, "bloom") == 0)         sl->bloom = fv;
    else if (strcmp(k, "neon_boost") == 0)    sl->neon_boost = fv;
    else if (strcmp(k, "black_level") == 0)   sl->black_level = fv;
    else if (strcmp(k, "hdr_white") == 0)     sl->hdr_white = fv;
    else if (strcmp(k, "color_temp") == 0)    sl->color_temp = fv;
    else if (strcmp(k, "shadow_dist") == 0)   sl->shadow_dist = fv;
    else if (strcmp(k, "lod_mult") == 0)      sl->lod_mult = fv;
    else if (strcmp(k, "far_clip_mult") == 0) sl->far_clip_mult = fv;
    else if (strcmp(k, "no_vignette") == 0)   sl->no_vignette = uv;
    else if (strcmp(k, "no_grain") == 0)      sl->no_grain = uv;
    else if (strcmp(k, "no_ca") == 0)         sl->no_ca = uv;
    else if (strcmp(k, "no_lens_dist") == 0)  sl->no_lens_dist = uv;
}

static void camera_kv_cb(const char *k, const char *v, void *ctx) {
    struct vt_camera_cfg *cam = (struct vt_camera_cfg *)ctx;
    if      (strcmp(k, "fov_scale") == 0)   cam->fov_scale = (float)atof(v);
    else if (strcmp(k, "aspect_mode") == 0) cam->aspect_mode = (uint32_t)strtoul(v, NULL, 10);
}

static void config_kv_cb(const char *k, const char *v, void *ctx) {
    struct vt_config *cfg = (struct vt_config *)ctx;
    vt_config_set_kv(cfg, k, v);
    vt_bridge_say_key(k);
}

/* The whole request, headers and body, however many pieces it comes in. Returns where the body begins, or NULL: nothing came, or not all of it. *n: what came.
 * Half a list of settings is no request: "lod_scale=80" cut behind the 8 was saved as 25. */
static char *read_request(int cfd, int srv_fd, char *req, size_t cap, size_t *n) {
    extern unsigned long vt_bridge_trace_look(void);
    const unsigned long from = vt_bridge_trace_look();
    int also = 0;
    *n = 0;
    req[0] = '\0';
    while (*n < cap - 1u) {
        const unsigned long gone = vt_bridge_trace_look() - from;
        char *end, *cl;
        ssize_t r;
        if (gone >= CLIENT_READ_MS || wait_fd(cfd, 0, *n ? CLIENT_READ_MS - gone : CLIENT_FIRST_MS, *n ? -1 : srv_fd, *n ? NULL : &also) != 0)
            return NULL;
        r = recv(cfd, req + *n, cap - 1u - *n, MSG_DONTWAIT);
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            continue;
        if (r <= 0)
            return NULL;
        *n += (size_t)r;
        req[*n] = '\0';
        end = strstr(req, "\r\n\r\n");
        if (!end)
            continue;
        end += 4;
        cl = strstr(req, "Content-Length:");
        if (!cl)
            cl = strstr(req, "content-length:");
        if (!cl || cl >= end || *n - (size_t)(end - req) >= (size_t)strtoul(cl + 15, NULL, 10))
            return end;
    }
    return NULL;
}

static void handle_client(int cfd, int srv_fd, struct vt_state *st) {
    char req[4096];
    size_t total = 0;
    char *body = read_request(cfd, srv_fd, req, sizeof(req), &total);
    if (!body) {
        if (total)                              /* the page says that it was not saved */
            send_response(cfd, "400 Bad Request", "text/plain", "Incomplete", 10);
        return;
    }

    /* Extract method and path */
    char method[16] = {0}, path[128] = {0};
    if (sscanf(req, "%15s %127s", method, path) != 2) {
        send_response(cfd, "400 Bad Request", "text/plain", "Bad Request", 11);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/") == 0) {
        send_ui_html(cfd);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/icon.png") == 0) {
        send_response(cfd, "200 OK", "image/png",
                      (const char *)VT_ICON_PNG, sizeof(VT_ICON_PNG));
        return;
    }

    if (strcmp(method, "GET") == 0 && (strcmp(path, "/api/log") == 0 || strcmp(path, "/api/log?corto") == 0)) {
        FILE *f = fopen(VT_LOG_PATH, "rb");
        if (!f) {
            send_response(cfd, "200 OK", "text/plain; charset=utf-8", "(no log yet)\n", 13);
            return;
        }
        size_t log_cap = path[8] ? 49152u : 262144u;     /* the end of the log: a whole evening. Less without the memory for it, or for a slow connection */
        char *raw = (char *)malloc(log_cap * 2u + 32u), *clean;
        size_t n = 0, out_i = 0, i;
        if (!raw)
            raw = (char *)malloc((log_cap = 49152u) * 2u + 32u);
        clean = raw ? raw + log_cap : NULL;
        if (!raw) {
            fclose(f);
            send_response(cfd, "200 OK", "text/plain; charset=utf-8", "(no memory)\n", 12);
            return;
        }
        if (fseek(f, 0, SEEK_END) == 0) {
            long sz = ftell(f);
            if (sz > (long)(log_cap - 1u))
                fseek(f, sz - (long)(log_cap - 1u), SEEK_SET);
            else
                fseek(f, 0, SEEK_SET);
        }
        n = fread(raw, 1, log_cap - 1u, f);
        fclose(f);
        raw[n] = '\0';
        /* Redact http://<LAN-IP>: -> http://<PS5-IP>: before returning to browser */
        for (i = 0; i < n && out_i + 16u < log_cap + 32u; ) {
            if (i + 7u < n && memcmp(raw + i, "http://", 7) == 0) {
                size_t j = i + 7u;
                int dots = 0;
                while (j < n && ((raw[j] >= '0' && raw[j] <= '9') || raw[j] == '.')) {
                    if (raw[j] == '.') dots++;
                    j++;
                }
                if (dots == 3 && j < n && raw[j] == ':') {
                    memcpy(clean + out_i, "http://<PS5-IP>", 15);
                    out_i += 15u;
                    i = j;
                    continue;
                }
            }
            clean[out_i++] = raw[i++];
        }
        send_log(cfd, clean, out_i);
        free(raw);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/trace") == 0) {
        extern const char *vt_bridge_trace_file(void);
        send_file(cfd, vt_bridge_trace_file(), "vicelua-traza.bin");
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/vineta") == 0) {
        extern const char *vt_bridge_edges_file(void);
        send_file(cfd, vt_bridge_edges_file(), "vicelua-vineta.bin");
        return;
    }

    /* The capture on demand (fg_grab.h): what there is, and piece N of the file. Every part of it has its checksum inside. */
    if (strcmp(method, "GET") == 0 && strncmp(path, "/api/grab", 9) == 0 && (!path[9] || path[9] == '/')) {
        extern int vt_bridge_grab_json(char *buf, size_t cap);
        extern const char *vt_bridge_grab_file(void);
        char out[384];
        if (path[9] && path[10] >= '0' && path[10] <= '9') {
            send_part(cfd, vt_bridge_grab_file(), "vicelua-captura.bin", (off_t)strtoul(path + 10, NULL, 10) * (off_t)VT_GRAB_PIECE, (off_t)VT_GRAB_PIECE);
            return;
        }
        int len = vt_bridge_grab_json(out, sizeof(out));
        send_response(cfd, "200 OK", "application/json", out, len > 0 && len < (int)sizeof(out) ? (size_t)len : 0u);
        return;
    }

    /* The recordings of fg_record= (fg_rec.h): which there are, and piece N of file K. Every block in them has its checksum. */
    if (strcmp(method, "GET") == 0 && strncmp(path, "/api/registro", 13) == 0 && (!path[13] || path[13] == '/')) {
        extern int vt_bridge_rec_files(char *buf, size_t cap);
        extern const char *vt_bridge_rec_file(uint32_t n);
        char out[384];
        if ((path[14] == '1' || path[14] == '2') && path[13] && path[15] == '/' && path[16] >= '0' && path[16] <= '9') {
            send_part(cfd, vt_bridge_rec_file((uint32_t)(path[14] - '0')), "vicelua-registro.bin", (off_t)strtoul(path + 16, NULL, 10) * (off_t)VT_GRAB_PIECE, (off_t)VT_GRAB_PIECE);
            return;
        }
        int len = vt_bridge_rec_files(out, sizeof(out));
        send_response(cfd, "200 OK", "application/json", out, len > 0 && len < (int)sizeof(out) ? (size_t)len : 0u);
        return;
    }
    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/marca") == 0) {
        extern int vt_bridge_mark(int pad);
        const char *r = vt_bridge_mark(0) ? "{\"ok\":true}" : "{\"ok\":false}";
        send_response(cfd, "200 OK", "application/json", r, strlen(r));
        return;
    }

    if (strcmp(method, "GET") == 0 && strncmp(path, "/api/diagnostics", 16) == 0) {
        extern int vt_bridge_diagnostics_json(char *buf, size_t cap, int dry_run);
        char out[3072];
        int dry = (strstr(path, "dry_run=1") != NULL) ? 1 : 0;
        int len = vt_bridge_diagnostics_json(out, sizeof(out), dry);
        if (len < 0) len = 0;
        if ((size_t)len >= sizeof(out)) len = (int)sizeof(out) - 1;
        send_response(cfd, "200 OK", "application/json", out, (size_t)len);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/status") == 0) {
        extern int vt_bridge_copy_json(char *buf, size_t cap);
        extern int vt_bridge_session_json(char *buf, size_t cap);
        extern int vt_bridge_trace_json(char *buf, size_t cap);
        extern int vt_bridge_edges_json(char *buf, size_t cap);
        extern int vt_bridge_look_json(char *buf, size_t cap);
        extern int vt_bridge_lag_json(char *buf, size_t cap);
        extern int vt_bridge_tune_json(char *buf, size_t cap);
        /* out holds every block at its longest together */
        char lag_json[3584], tune_json[640], keep_json[448], sl_json[512], cfg_json[1152], cam_json[128], cwarn[256], edges_json[896], copy_json[1536], ses_json[768], tr_json[1280], look_json[128], tint_json[128], rate_json[320], grab_json[384], rec_json[512], out[19264];
        int clen = vt_bridge_copy_json(copy_json, sizeof(copy_json));
        if (clen <= 0 || clen >= (int)sizeof(copy_json))
            snprintf(copy_json, sizeof(copy_json), "null");
        clen = vt_bridge_session_json(ses_json, sizeof(ses_json));
        if (clen <= 0 || clen >= (int)sizeof(ses_json))
            snprintf(ses_json, sizeof(ses_json), "null");
        clen = vt_bridge_trace_json(tr_json, sizeof(tr_json));
        if (clen <= 0 || clen >= (int)sizeof(tr_json))
            snprintf(tr_json, sizeof(tr_json), "null");
        clen = vt_bridge_lag_json(lag_json, sizeof(lag_json));
        if (clen <= 0 || clen >= (int)sizeof(lag_json))
            snprintf(lag_json, sizeof(lag_json), "null");
        clen = vt_bridge_tune_json(tune_json, sizeof(tune_json));
        if (clen <= 0 || clen >= (int)sizeof(tune_json))
            snprintf(tune_json, sizeof(tune_json), "null");
        extern int vt_bridge_keep_json(char *buf, size_t cap);
        clen = vt_bridge_keep_json(keep_json, sizeof(keep_json));
        if (clen <= 0 || clen >= (int)sizeof(keep_json))
            snprintf(keep_json, sizeof(keep_json), "null");
        clen = vt_bridge_edges_json(edges_json, sizeof(edges_json));
        if (clen <= 0 || clen >= (int)sizeof(edges_json))
            snprintf(edges_json, sizeof(edges_json), "null");
        extern int vt_bridge_rate_json(char *buf, size_t cap);
        clen = vt_bridge_rate_json(rate_json, sizeof(rate_json));
        if (clen <= 0 || clen >= (int)sizeof(rate_json))
            snprintf(rate_json, sizeof(rate_json), "null");
        extern int vt_bridge_tint_json(char *buf, size_t cap);
        clen = vt_bridge_tint_json(tint_json, sizeof(tint_json));
        if (clen <= 0 || clen >= (int)sizeof(tint_json))
            snprintf(tint_json, sizeof(tint_json), "null");
        clen = vt_bridge_look_json(look_json, sizeof(look_json));
        if (clen <= 0 || clen >= (int)sizeof(look_json))
            snprintf(look_json, sizeof(look_json), "null");
        vt_sliders_to_json(&st->sliders, sl_json, sizeof(sl_json));
        vt_config_to_json(&st->cfg, cfg_json, sizeof(cfg_json));
        vt_camera_to_json(&st->cam, cam_json, sizeof(cam_json));
        vt_check_compat(&st->cfg, st->is_pro, cwarn, sizeof(cwarn));
        extern int vt_bridge_gfx_json(char *buf, size_t cap);
        char gfx_json[256], gain_json[768];
        extern int vt_bridge_gain_json(char *buf, size_t cap);
        clen = vt_bridge_gain_json(gain_json, sizeof(gain_json));
        if (clen <= 0 || clen >= (int)sizeof(gain_json))
            snprintf(gain_json, sizeof(gain_json), "null");
        clen = vt_bridge_gfx_json(gfx_json, sizeof(gfx_json));
        if (clen <= 0 || clen >= (int)sizeof(gfx_json))
            snprintf(gfx_json, sizeof(gfx_json), "null");
        extern int vt_bridge_layer_json(char *buf, size_t cap);
        extern int vt_bridge_render_json(char *buf, size_t cap);
        char render_json[96];
        clen = vt_bridge_render_json(render_json, sizeof(render_json));
        if (clen <= 0 || clen >= (int)sizeof(render_json))
            snprintf(render_json, sizeof(render_json), "null");
        extern int vt_bridge_start_json(char *buf, size_t cap);
        char start_json[64];
        clen = vt_bridge_start_json(start_json, sizeof(start_json));
        if (clen <= 0 || clen >= (int)sizeof(start_json))
            snprintf(start_json, sizeof(start_json), "null");
        extern int vt_bridge_view_json(char *buf, size_t cap);
        char view_json[128];
        clen = vt_bridge_view_json(view_json, sizeof(view_json));
        if (clen <= 0 || clen >= (int)sizeof(view_json))
            snprintf(view_json, sizeof(view_json), "null");
        extern int vt_bridge_image_json(char *buf, size_t cap);
        extern int vt_bridge_ui_json(char *buf, size_t cap);
        extern int vt_bridge_trials_json(char *buf, size_t cap);
        char layer_json[1024], image_json[448], ui_json[704], trials_json[512];
        extern int vt_bridge_grab_json(char *buf, size_t cap);
        clen = vt_bridge_grab_json(grab_json, sizeof(grab_json));
        if (clen <= 0 || clen >= (int)sizeof(grab_json))
            snprintf(grab_json, sizeof(grab_json), "null");
        extern int vt_bridge_rec_json(char *buf, size_t cap);
        clen = vt_bridge_rec_json(rec_json, sizeof(rec_json));
        if (clen <= 0 || clen >= (int)sizeof(rec_json))
            snprintf(rec_json, sizeof(rec_json), "null");
        clen = vt_bridge_trials_json(trials_json, sizeof(trials_json));
        if (clen <= 0 || clen >= (int)sizeof(trials_json))
            snprintf(trials_json, sizeof(trials_json), "null");
        clen = vt_bridge_ui_json(ui_json, sizeof(ui_json));
        if (clen <= 0 || clen >= (int)sizeof(ui_json))
            snprintf(ui_json, sizeof(ui_json), "null");
        clen = vt_bridge_image_json(image_json, sizeof(image_json));
        if (clen <= 0 || clen >= (int)sizeof(image_json))
            snprintf(image_json, sizeof(image_json), "null");
        clen = vt_bridge_layer_json(layer_json, sizeof(layer_json));
        if (clen <= 0 || clen >= (int)sizeof(layer_json))
            snprintf(layer_json, sizeof(layer_json), "null");
        extern int vt_bridge_best_json(char *buf, size_t cap);
        char best_json[384];
        clen = vt_bridge_best_json(best_json, sizeof(best_json));
        if (clen <= 0 || clen >= (int)sizeof(best_json))
            snprintf(best_json, sizeof(best_json), "null");
        int len = snprintf(out, sizeof(out),
            "{\"version\":\"%s\",\"game_attached\":%d,\"pid\":%d,"
            "\"live_fps\":%.1f,\"frame_count\":%llu,\"auto_lod\":%.2f,\"drs_pct\":%u,"
            "\"preset\":%u,\"preset_name\":\"%s\",\"active_overrides\":%u,"
            "\"lod_lock\":%u,\"sky_fix\":%u,\"quality_lock\":%u,"
            "\"fg_flips\":%u,\"fg_skips\":%u,\"fg_avg_dt_us\":%u,"
            "\"fg_rate\":%u,\"fg_reg_state\":%u,\"fg_lag_us\":%u,\"fg_jit\":%u,\"fg_copy_state\":%u,\"copy\":%s,\"image\":%s,\"session\":%s,\"measure\":%s,\"lag\":%s,\"tune\":%s,\"keep\":%s,\"edges\":%s,"
            "\"lfc_rate\":%d,\"lfc_changes\":%u,"
            "\"cpu_temp_c\":%d,\"soc_temp_c\":%d,\"is_pro\":%d,"
            "\"fw_str\":\"%x.%02x\",\"hz120\":%d,\"vrr_on\":%d,\"vrr_min_hz\":%u,\"vrr_max_hz\":%u,\"fg_conflict\":%d,\"xom_mode\":%d,\"xom_seen\":%u,\"one_mode\":%d,\"gfx_wait\":%d,\"gfx\":%s,\"gain\":%s,\"xom_fg\":%d,\"xom_lock\":%u,"
            "\"title_id\":\"%s\",\"compat_warn\":\"%s\","
            "\"camera\":%s,\"sliders\":%s,\"config\":%s,\"look\":%s,\"tint\":%s,\"rate\":%s,\"render\":%s,\"layer\":%s,\"ui\":%s,\"trials\":%s,\"grab\":%s,\"rec\":%s,\"best\":%s,\"start\":%s,\"view\":%s}",
            VT_VERSION_NAME, st->game_attached ? 1 : 0, st->game_pid,
            (double)st->live_fps, (unsigned long long)st->shm.frame_count,
            (double)st->auto_lod, st->drs_pct, st->cfg.preset, vt_preset_name(st->cfg.preset),
            st->shm.count, st->lod_lock, st->sky_fix, st->quality_lock,
            st->fg_flips, st->fg_skips, st->fg_avg_dt_us,
            st->fg_rate, st->fg_reg_state, st->fg_lag_us, st->fg_jit, st->fg_copy_state, copy_json, image_json, ses_json, tr_json, lag_json, tune_json, keep_json, edges_json,
            st->lfc_rate, st->lfc_changes,
            st->cpu_temp_c, st->soc_temp_c, st->is_pro,
            st->fw_ver >> 24, (st->fw_ver >> 16) & 0xffu,
            st->hz120_active, st->vrr_on, (unsigned)st->vrr_min_hz, (unsigned)st->vrr_max_hz, st->fg_cave_conflict,
            st->xom_mode ? 1 : 0, (unsigned)st->cfg.xom_seen, vt_config_one_mode(&st->cfg), st->gfx_wait, gfx_json, gain_json, st->xom_fg_active ? 1 : 0, (unsigned)st->xom_applied_lock,
            st->title_id[0] ? st->title_id : "", cwarn,
            cam_json, sl_json, cfg_json, look_json, tint_json, rate_json, render_json, layer_json, ui_json, trials_json, grab_json, rec_json, best_json, start_json, view_json);
        if (len > 0) {
            if (len >= (int)sizeof(out)) len = (int)sizeof(out) - 1;
            send_status(cfd, out, (size_t)len);
        }
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/apply_gfx") == 0) {
        if (st->on_gfx_apply) st->on_gfx_apply(st);
        const char *r = (st->game_attached && !st->gfx_wait) ? "{\"ok\":true}" : "{\"ok\":false}";
        send_response(cfd, "200 OK", "application/json", r, strlen(r));
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/camera") == 0) {
        parse_form_kv(body, camera_kv_cb, &st->cam);
        vt_camera_clamp(&st->cam);
        vt_camera_build_shm(&st->cam_shm, &st->cam);
        if (st->on_camera_update) st->on_camera_update(st);
        send_response(cfd, "200 OK", "application/json", "{\"ok\":true}", 11);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/antidowngrade") == 0) {
        char *p;
        if ((p = strstr(body, "lod_lock=")) != NULL)
            st->lod_lock = (strtoul(p + 9, NULL, 10) != 0) ? 1u : 0u;
        if ((p = strstr(body, "sky_fix=")) != NULL)
            st->sky_fix = (strtoul(p + 8, NULL, 10) != 0) ? 1u : 0u;
        if ((p = strstr(body, "quality_lock=")) != NULL)
            st->quality_lock = (strtoul(p + 13, NULL, 10) != 0) ? 1u : 0u;
        if (st->on_lod_lock_update) st->on_lod_lock_update(st);
        send_response(cfd, "200 OK", "application/json", "{\"ok\":true}", 11);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/preset") == 0) {
        char *p = strstr(body, "preset=");
        if (p) {
            uint32_t pid = (uint32_t)strtoul(p + 7, NULL, 10);
            if (pid < VT_PRESET_COUNT) {
                st->cfg.preset = pid;
                vt_bridge_say_key("preset");
                vt_sliders_from_preset(&st->sliders, pid);
                st->cfg.sliders_custom = 0u;
                st->cfg.no_vignette    = st->sliders.no_vignette ? 1u : 0u;
                st->cfg.no_grain       = st->sliders.no_grain ? 1u : 0u;
                st->cfg.no_ca          = st->sliders.no_ca ? 1u : 0u;
                st->cfg.no_lens_dist   = st->sliders.no_lens_dist ? 1u : 0u;
                vt_build_shm(&st->shm, st->cfg.preset, &st->sliders, st->auto_lod);
                if (st->on_live_update) st->on_live_update(st);
            }
        }
        send_response(cfd, "200 OK", "application/json", "{\"ok\":true}", 11);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/sliders") == 0) {
        parse_form_kv(body, slider_kv_cb, &st->sliders);
        vt_sliders_clamp(&st->sliders);
        st->cfg.sliders_custom = 1u;
        st->cfg.sl_saturation  = st->sliders.saturation;
        st->cfg.sl_contrast    = st->sliders.contrast;
        st->cfg.sl_exposure    = st->sliders.exposure;
        st->cfg.sl_bloom       = st->sliders.bloom;
        st->cfg.sl_neon_boost  = st->sliders.neon_boost;
        st->cfg.sl_black_level = st->sliders.black_level;
        st->cfg.sl_hdr_white   = st->sliders.hdr_white;
        st->cfg.sl_color_temp  = st->sliders.color_temp;
        st->cfg.sl_shadow_dist = st->sliders.shadow_dist;
        st->cfg.sl_lod_mult    = st->sliders.lod_mult;
        st->cfg.no_vignette    = st->sliders.no_vignette ? 1u : 0u;
        st->cfg.no_grain       = st->sliders.no_grain ? 1u : 0u;
        st->cfg.no_ca          = st->sliders.no_ca ? 1u : 0u;
        st->cfg.no_lens_dist   = st->sliders.no_lens_dist ? 1u : 0u;
        vt_build_shm(&st->shm, st->cfg.preset, &st->sliders, st->auto_lod);
        if (st->on_live_update) st->on_live_update(st);
        send_response(cfd, "200 OK", "application/json", "{\"ok\":true}", 11);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/config") == 0) {
        parse_form_kv(body, config_kv_cb, &st->cfg);
        if (st->on_config_save) st->on_config_save(st);
        send_response(cfd, "200 OK", "application/json", "{\"ok\":true}", 11);
        return;
    }

    send_response(cfd, "404 Not Found", "text/plain", "Not Found", 9);
}

int vt_web_poll(int srv_fd, struct vt_state *st, int timeout_ms) {
    if (srv_fd < 0) return -1;

    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(srv_fd, &rfds);

    struct timeval tv;
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int rc = select(srv_fd + 1, &rfds, NULL, NULL, &tv);
    if (rc < 0)
        return (errno == EINTR) ? 0 : -1;

    if (rc > 0 && FD_ISSET(srv_fd, &rfds)) {
        int cfd = accept(srv_fd, NULL, NULL);
        if (cfd >= 0) {
            struct timeval ctv = { 1, 0 };
            setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &ctv, sizeof(ctv));
            setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &ctv, sizeof(ctv));
            (void)fcntl(cfd, F_SETFL, O_NONBLOCK);      /* a send may wait in spite of MSG_DONTWAIT, as on macOS. Every wait here is a select with looks in between */
            handle_client(cfd, srv_fd, st);
            close(cfd);
        } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK && errno != ECONNABORTED) {
            return -1;
        }
    }
    return 0;
}
