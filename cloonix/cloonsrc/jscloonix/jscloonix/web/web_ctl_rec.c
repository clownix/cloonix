/* ws /rec start/stop: per iface the snf capture <n>_<num>_pcap_sock copied to
   <dir>/<n>_eth<num>_<k>.pcap; replies started/count/error/stopped. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/types.h>
#include <sys/stat.h>

#include "web_common.h"

#define REC_MAX_IFACE   256

typedef struct { uint32_t magic; uint16_t vmaj; uint16_t vmin;
                 int32_t  thiszone; uint32_t sigfigs;
                 uint32_t snaplen; uint32_t network; } rec_pcap_ghdr;
#define REC_RHDR_LEN  16
#define REC_BLOCK     (256 * 1024)
#define REC_COUNT_MS  200

#define REC_PCAP_MAGIC 0xa1b2c3d4u

typedef struct {
    char     name[MAX_NAME_LEN];
    int      num;
    char     key[MAX_NAME_LEN + 16];   /* "<name>_<num>" reservation key */
    char     snf_path[MAX_PATH_LEN];
    char     pcap_path[MAX_PATH_LEN];
    int      read_fd;                  /* the _pcap_sock subscription */
    int      out_fd;                   /* open .pcap file */
    pthread_t thr;                     /* per-iface copy/count thread */
    long     pkts;                     /* packets written so far */
    off_t    whole;                    /* of the file, up to the last one */
    _Atomic int running;
} t_rec_iface;

static pthread_mutex_t g_rec_mtx = PTHREAD_MUTEX_INITIALIZER;
static int          g_rec_active = 0;   /* 1 on, 2 its files being ended */
static int          g_rec_browser_fd = -1;
static t_rec_iface  g_rec[REC_MAX_IFACE];
static int          g_rec_n = 0;

int rec_iface_is_reserved(const char *key)
{
    int i, reserved = 0;
    pthread_mutex_lock(&g_rec_mtx);
    if (g_rec_active) {
        for (i = 0; i < g_rec_n; i++) {
            if (!strcmp(g_rec[i].key, key)) { reserved = 1; break; }
        }
    }
    pthread_mutex_unlock(&g_rec_mtx);
    return reserved;
}

static void rec_send(int fd, const char *json)
{
    if (fd >= 0)
        ws_send_text(fd, json, (int)strlen(json));
}

/* a request of the browser refused: to it and to the syslog */
static void rec_error(int fd, const char *why)
{
    char msg[MAX_PATH_LEN + 128];
    KERR("WARNING rec refused: %s", why);
    snprintf(msg, sizeof(msg), "{\"type\":\"error\",\"msg\":\"%s\"}", why);
    rec_send(fd, msg);
}

static int rec_read_exact(int fd, void *buf, int len)
{
    int off = 0;
    while (off < len) {
        ssize_t r = read(fd, (char *)buf + off, len - off);
        if (r <= 0)
            return 0;
        off += (int)r;
    }
    return 1;
}

#define REC_CONNECT_TRIES 150
#define REC_CONNECT_STEP_US 100000

static int rec_connect_fanout(t_rec_iface *ri)
{
    struct sockaddr_un addr;
    int fd, k;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s_pcap_sock",
             ri->snf_path);
    for (k = 0; k < REC_CONNECT_TRIES && ri->running; k++) {
        fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0)
          {
          KERR("ERROR rec: socket failed: %s", strerror(errno));
          return -1;
          }
        if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0)
            return fd;
        close(fd);
        usleep(REC_CONNECT_STEP_US);
    }
    if (ri->running)
        KERR("ERROR rec: nothing serves %s after %d s, %s eth%d is "
             "not recorded", addr.sun_path,
             (REC_CONNECT_TRIES * REC_CONNECT_STEP_US) / 1000000,
             ri->name, ri->num);
    return -1;
}

/* The packets that end in the block, counted on their way: -1 when a record
   header makes no sense. */
static int rec_count(t_rec_iface *ri, uint8_t *blk, int len, uint32_t snaplen)
{
    static __thread uint8_t rhdr[REC_RHDR_LEN];
    static __thread uint32_t rhdr_len, left;
    static __thread off_t pos;
    uint32_t k, off = 0;
    if (!blk) {
        rhdr_len = left = 0;
        pos = sizeof(rec_pcap_ghdr);
        return 0;
    }
    while (off < (uint32_t) len) {
        k = left ? left : REC_RHDR_LEN - rhdr_len;
        if (k > len - off)
            k = len - off;
        if (left)
            left -= k;
        else {
            memcpy(rhdr + rhdr_len, blk + off, k);
            rhdr_len += k;
            if (rhdr_len == REC_RHDR_LEN) {
                memcpy(&left, rhdr + 8, sizeof(left));
                if (left > snaplen)
                    return -1;
            }
        }
        off += k;
        if ((rhdr_len == REC_RHDR_LEN) && (left == 0)) {
            rhdr_len = 0;
            ri->pkts++;
            ri->whole = pos + off;
        }
    }
    pos += len;
    return 0;
}

/* at the stop too: rec_stop_all waits for this thread, the browser there */
static void rec_say_count(t_rec_iface *ri)
{
    char msg[256];
    snprintf(msg, sizeof(msg),
             "{\"type\":\"count\",\"name\":\"%s\",\"num\":%d,\"pkts\":%ld}",
             ri->name, ri->num, ri->pkts);
    pthread_mutex_lock(&g_rec_mtx);
    if ((g_rec_active == 1) || (!ri->running))
        rec_send(g_rec_browser_fd, msg);
    pthread_mutex_unlock(&g_rec_mtx);
}

/* Per-interface thread: the pcap stream of the capture copied to the .pcap
   file by blocks, the browser told the count each REC_COUNT_MS at most. */
static void *rec_iface_thread(void *arg)
{
    t_rec_iface *ri = (t_rec_iface *)arg;
    rec_pcap_ghdr ghdr;
    int n;
    uint8_t *blk = NULL;
    uint32_t snaplen;
    long said = 0;
    unsigned long now, said_ms = 0;
    struct pollfd pfd;

    ri->read_fd = rec_connect_fanout(ri);
    if (ri->read_fd < 0)
        goto done;

    if (!rec_read_exact(ri->read_fd, &ghdr, sizeof(ghdr)))
      {
        if (ri->running)
            KERR("ERROR rec: cannot read the pcap global header of the "
                 "capture");
        goto done;
      }
    if (write(ri->out_fd, &ghdr, sizeof(ghdr)) != (ssize_t)sizeof(ghdr))
      {
        KERR("ERROR rec: cannot write the pcap header to %s: %s",
             ri->pcap_path, strerror(errno));
        goto done;
      }
    if (ghdr.magic != REC_PCAP_MAGIC)
      {
        KERR("ERROR rec: magic 0x%08x, that is not a pcap stream",
             ghdr.magic);
        goto done;
      }
    ri->whole = sizeof(ghdr);
    rec_count(ri, NULL, 0, 0);
    snaplen = ghdr.snaplen;
    if (snaplen == 0 || snaplen > (1u << 20))
        snaplen = 262144;
    blk = malloc(REC_BLOCK);
    if (!blk)
      {
        KERR("ERROR rec: no memory for a %d byte block", REC_BLOCK);
        goto done;
      }

    pfd.fd = ri->read_fd;
    pfd.events = POLLIN;
    while (ri->running) {
        n = poll(&pfd, 1, REC_COUNT_MS);
        now = cloonix_get_msec();
        if ((ri->pkts != said) && (now - said_ms >= REC_COUNT_MS)) {
            said = ri->pkts;
            said_ms = now;
            rec_say_count(ri);
        }
        if (n <= 0)
            continue;
        n = read(ri->read_fd, blk, REC_BLOCK);
        if (n <= 0)
            break;
        if (write(ri->out_fd, blk, n) != (ssize_t)n) {
            KERR("ERROR rec %s: write failed after %ld packets, the record "
                 "stops: %s", ri->pcap_path, ri->pkts, strerror(errno));
            break;
        }
        if (rec_count(ri, blk, n, snaplen)) {
            KERR("ERROR rec %s: a packet over the snaplen %u, the record "
                 "stops", ri->pcap_path, snaplen);
            break;
        }
    }
    /* no packet cut at the end of the file */
    if (ftruncate(ri->out_fd, ri->whole))
        KERR("WARNING rec %s: its last packet may be cut: %s", ri->pcap_path,
             strerror(errno));
    if (ri->pkts != said)
        rec_say_count(ri);

done:
    if (blk)
        free(blk);
    /* rec_stop_all shuts it down: never a number given to another by then */
    pthread_mutex_lock(&g_rec_mtx);
    if (ri->read_fd >= 0) { close(ri->read_fd); ri->read_fd = -1; }
    pthread_mutex_unlock(&g_rec_mtx);
    ri->running = 0;
    return NULL;
}

static void rec_stop_all(void)
{
    int i;
    pthread_mutex_lock(&g_rec_mtx);
    if (g_rec_active != 1) { pthread_mutex_unlock(&g_rec_mtx); return; }
    g_rec_active = 2;
    for (i = 0; i < g_rec_n; i++) {
        g_rec[i].running = 0;
        if (g_rec[i].read_fd >= 0)
            shutdown(g_rec[i].read_fd, SHUT_RDWR);
    }
    pthread_mutex_unlock(&g_rec_mtx);

    for (i = 0; i < g_rec_n; i++) {
        if (g_rec[i].thr)
            pthread_join(g_rec[i].thr, NULL);
        g_rec[i].thr = 0;
        if (g_rec[i].out_fd >= 0) { fsync(g_rec[i].out_fd); close(g_rec[i].out_fd); g_rec[i].out_fd = -1; }
    }
    pthread_mutex_lock(&g_rec_mtx);
    g_rec_n = 0;
    g_rec_active = 0;
    pthread_mutex_unlock(&g_rec_mtx);
}

/* Called from the SIGTERM handler / kill_all_children so a dying gui-server
   frees the record too. */
void rec_stop_all_unlocked(void)
{
    int i;
    g_rec_active = 0;
    for (i = 0; i < g_rec_n; i++) {
        if (g_rec[i].read_fd >= 0) close(g_rec[i].read_fd);
        if (g_rec[i].out_fd >= 0) close(g_rec[i].out_fd);
    }
    g_rec_n = 0;
}

/* Lowest instance number >= 1 whose file does not exist yet. */
static void rec_build_pcap_path(const char *dir, const char *name, int num,
                                char *out, int outsz)
{
    int inst;
    for (inst = 1; inst < 1000000; inst++) {
        snprintf(out, outsz, "%s/%s_eth%d_%d.pcap", dir, name, num, inst);
        if (access(out, F_OK) != 0)
            return;   /* free slot — keep this name */
    }
    snprintf(out, outsz, "%s/%s_eth%d_1.pcap", dir, name, num);
}

static int rec_parse_ifaces(const char *body, const char *dir)
{
    const char *p = strstr(body, "\"ifaces\"");
    int n = 0;
    if (p) p = strchr(p, '[');
    while (p && n < REC_MAX_IFACE) {
        const char *obj = strchr(p, '{');
        const char *end = strchr(p, ']');
        char nm[MAX_NAME_LEN] = {0};
        int num = -1;
        const char *q;
        if (!obj || (end && obj > end))
            break;
        q = strstr(obj, "\"name\"");
        if (q) {
            q = strchr(q + 6, ':');
            if (q) {
                while (*q == ':' || *q == ' ' || *q == '"') q++;
                int i = 0;
                while (*q && *q != '"' && i < MAX_NAME_LEN - 1) nm[i++] = *q++;
            }
        }
        q = strstr(obj, "\"num\"");
        if (q) { q = strchr(q + 5, ':'); if (q) sscanf(q + 1, "%d", &num); }
        if (nm[0] && (!web_name_ok(nm))) {
            KERR("WARNING rec: refused the interface name [%s]: a name, not a path", nm);
            nm[0] = 0;
        }
        if (nm[0] && num >= 0) {
            t_rec_iface *ri = &g_rec[n];
            memset(ri, 0, sizeof(*ri));
            snprintf(ri->name, sizeof(ri->name), "%s", nm);
            ri->num = num;
            snprintf(ri->key, sizeof(ri->key), "%s_%d", nm, num);
            snprintf(ri->snf_path, sizeof(ri->snf_path),
                     "%s/%s_%d", g_snf_dir, nm, num);
            rec_build_pcap_path(dir, nm, num,
                                ri->pcap_path, sizeof(ri->pcap_path));
            ri->read_fd = -1; ri->out_fd = -1;
            n++;
        }
        p = strchr(obj, '}');
        if (!p) break;
    }
    if (p && (n == REC_MAX_IFACE) && strchr(p, '{'))
        KERR("WARNING rec: more than %d interfaces, the first ones recorded",
             REC_MAX_IFACE);
    return n;
}

static int rec_mkdir_p(const char *path)
{
    char tmp[MAX_PATH_LEN];
    char *q;
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (q = tmp + 1; *q; q++) {
        if (*q == '/') {
            *q = '\0';
            if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
                return -1;
            *q = '/';
        }
    }
    if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
        return -1;
    return 0;
}

static void rec_handle_start(int browser_fd, char *body)
{
    char dir[MAX_PATH_LEN], sub[MAX_PATH_LEN];
    char rep[REC_MAX_IFACE * (2 * MAX_NAME_LEN + 80) + 64];
    int  i, k, rl;

    json_get_str(body, "dir", sub, sizeof(sub));
    if (!sub[0])
        snprintf(sub, sizeof(sub), "pcap");
    if (!safe_subdir(sub, dir, sizeof(dir))) {
        rec_error(browser_fd, "bad directory");
        return;
    }
    if (rec_mkdir_p(dir) < 0) {
        char why[MAX_PATH_LEN + 64];
        snprintf(why, sizeof(why), "cannot create %s: %s", dir,
                 strerror(errno));
        rec_error(browser_fd, why);
        return;
    }

    /* taken at once: two browsers may ask together */
    pthread_mutex_lock(&g_rec_mtx);
    if (g_rec_active) {
        pthread_mutex_unlock(&g_rec_mtx);
        rec_error(browser_fd, "record already running");
        return;
    }
    g_rec_active = 1;
    g_rec_browser_fd = browser_fd;
    g_rec_n = rec_parse_ifaces(body, dir);
    if (g_rec_n == 0)
        g_rec_active = 0;
    pthread_mutex_unlock(&g_rec_mtx);
    if (g_rec_n == 0) {
        rec_error(browser_fd, "no sniffable interfaces");
        return;
    }

    for (i = 0; i < g_rec_n; i++) {
        t_rec_iface *ri = &g_rec[i];
        /* Activate the cloonsnf capture process for this iface, the same rpc
           the webshark path sends; the thread below waits for its capture. */
        topo_web_wireshark_start(ri->name, ri->num);
        /* the other nets record there too: the next name when one took it */
        for (k = 0; k < 100; k++) {
            ri->out_fd = open(ri->pcap_path, O_WRONLY | O_CREAT | O_EXCL, 0644);
            if ((ri->out_fd >= 0) || (errno != EEXIST))
                break;
            rec_build_pcap_path(dir, ri->name, ri->num,
                                ri->pcap_path, sizeof(ri->pcap_path));
        }
        if (ri->out_fd < 0) {
            KERR("ERROR rec: cannot open %s: %s",
                 ri->pcap_path, strerror(errno));
            continue;
        }
        ri->running = 1;
        if (pthread_create(&ri->thr, NULL, rec_iface_thread, ri) != 0) {
            KERR("ERROR rec: pthread_create failed for %s", ri->key);
            ri->running = 0;
            ri->thr = 0;
            close(ri->out_fd); ri->out_fd = -1;
        }
    }

    rl = snprintf(rep, sizeof(rep), "{\"type\":\"started\",\"ifaces\":[");
    for (i = 0; i < g_rec_n; i++) {
        const char *base = strrchr(g_rec[i].pcap_path, '/');
        base = base ? base + 1 : g_rec[i].pcap_path;
        rl += snprintf(rep + rl, sizeof(rep) - rl,
                       "%s{\"name\":\"%s\",\"num\":%d,\"file\":\"%s\"}",
                       i ? "," : "", g_rec[i].name, g_rec[i].num, base);
    }
    rl += snprintf(rep + rl, sizeof(rep) - rl, "]}");
    rec_send(browser_fd, rep);
}

void handle_rec_ws(int browser_fd, const char *full_hdr)
{
    uint8_t *payload = NULL;
    uint64_t plen = 0;
    char *text;
    int op = 0, mine;

    if (ws_handshake(browser_fd, full_hdr))
      {
        KERR("ERROR rec: websocket handshake failed");
        return;
      }
    ws_bound(browser_fd);

    while ((op >= 0) && (op != 0x8)) {   /* 8: closed by the client */
        op = ws_read_frame(browser_fd, &payload, &plen);
        text = (char *) payload;
        if (op == 0x9)
            ws_pong(browser_fd, payload, plen);
        else if ((op != 0x1) || (!text))
            ;                            /* only texts are read */
        else if (strstr(text, "\"cmd\": \"start\"") ||
                 strstr(text, "\"cmd\":\"start\""))
            rec_handle_start(browser_fd, text);
        else if (strstr(text, "\"cmd\": \"stop\"") ||
                 strstr(text, "\"cmd\":\"stop\"")) {
            rec_stop_all();
            rec_send(browser_fd, "{\"type\":\"stopped\"}");
        }
        else
            rec_error(browser_fd, "neither start nor stop");
        free(payload);
    }

    /* a browser that was refused ends the record of no other */
    pthread_mutex_lock(&g_rec_mtx);
    mine = (g_rec_browser_fd == browser_fd);
    if (mine)
        g_rec_browser_fd = -1;
    pthread_mutex_unlock(&g_rec_mtx);
    if (mine)
        rec_stop_all();
}
