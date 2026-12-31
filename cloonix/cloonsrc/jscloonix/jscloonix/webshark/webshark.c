/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */

/* webshark.c - Wireshark engine behind a WebSocket, GET /save.pcap its pcap;
 * the gui server serves the page. Text frames of JSON. Client: filter{expr}, select{frame},
 * bytes{frame}, stop, save. Server: packet_list, proto_tree, bytes, status,
 * error, stopped, saved. SPDX-License-Identifier: GPL-2.0-or-later */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <limits.h>
#include <pthread.h>
#include <sys/un.h>

#include <glib.h>

#include <wsutil/str_util.h>

#include <wiretap/wtap.h>
#include <wiretap/libpcap.h>
#include <wsutil/buffer.h>
#include <epan/epan.h>
#include <epan/epan_dissect.h>
#include <epan/exceptions.h>
#include <epan/column.h>
#include <epan/column-info.h>
#include <epan/column-utils.h>
#include <epan/proto.h>
#include <epan/frame_data.h>
#include <epan/frame_data_sequence.h>
#include <epan/tvbuff.h>

#include <epan/dfilter/dfilter.h>

/* Configuration */

#define MAX_CLIENTS    8
#define RX_BUFSIZE     65536
#define MAX_PACKETS    500000   /* the capture stops itself here */
/* Ring of raw bytes kept for re-dissection (select, filter, save). */
#define KEEP_RAW       200000

/* Rows batched in one websocket message, and the longest a row waits. */
#define BATCH_MAX_ROWS  256
#define BATCH_MAX_MS    100

/* Per client tx queue: above HIGH xoff and packet rows dropped, below LOW
 * xon, HARD not even a control message passes. */
#define TX_HIGH_WATER   (4 * 1024 * 1024)
#define TX_LOW_WATER    (1 * 1024 * 1024)
#define TX_HARD_CAP     (8 * 1024 * 1024)
#define TX_CHUNK        65536
#define TX_COMPACT      (1024 * 1024)   /* sent bytes given back past this */
#define TX_STALL_SEC    30      /* a client accepting nothing this long is cut */
#define RX_HEADER_SEC   10      /* the request header comes whole within this */

/* Rows replayed to a client that (re)connects. */
#define REPLAY_MAX_ROWS 5000

/* At most one warning per source per period. */
#define WARN_PERIOD_SEC 5

/* Room for the packet pipe, so a burst waits rather than being dropped. */
#define PKT_PIPE_BYTES  (4 * 1024 * 1024)

typedef struct {
    uint32_t caplen;
    uint32_t origlen;
    uint32_t ts_sec;
    uint32_t ts_usec;
    /* followed by caplen bytes of packet data */
} pkt_header_t;

/* what the dissection of a capture keeps from a frame to the next */
struct packet_provider_data {
    const frame_data    *ref;
    frame_data          *prev_dis;
    frame_data_sequence *frames;
};

typedef struct {
    epan_t                     *epan;
    int                         cd_t;           /* WTAP_ENCAP_ of the link */
    uint32_t                    count;
    uint32_t                    cum_bytes;
    nstime_t                    elapsed_time;
    struct packet_provider_data provider;
    column_info                 cinfo;
} capture_file;

/* Global state */

static capture_file  g_cf;
static bool          g_epan_ready = false;
static int           g_server_fd  = -1;
static const char   *g_sock_path  = NULL;
static const char   *g_start_file  = NULL;  /* snf socket path */

/* Packet queue: capture_thread writes raw packets here,
   main thread reads and dissects them (epan is not thread-safe for TRY/CATCH). */
static int g_pkt_pipe[2] = {-1, -1};  /* [0]=read end (main), [1]=write end (capture) */

/* Mutex protecting g_cf — dissection happens on the main thread,
   but WebSocket clients can request data from their threads.         */
static pthread_mutex_t g_cf_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Live capture packet store: frame_num (uint32) -> GByteArray* of raw bytes.
   Populated during capture, used by cmd_select/cmd_bytes for re-dissection. */
static GHashTable *g_live_pkts = NULL;  /* guint -> GByteArray* */

/* Live capture state */
static pthread_t       g_capture_thread;
static bool            g_capture_running = false;
static uint32_t        g_frame_count     = 0;  /* total frames so far */
static int             g_capture_fd      = -1; /* shut down to stop its read */
static uint32_t        g_pcap_network    = 1;  /* pcap linktype of the capture (EN10MB default) */
static bool            g_link_known      = false; /* g_pcap_network read from the capture */

/* Live filter, under g_cf_mutex: a non matching packet is stored and counted, never sent. */
static dfilter_t      *g_live_dfcode     = NULL;
static char           *g_live_filter_expr = NULL;

/* Packets given up at the input because dissection is behind. Distinct from
   the per client drops, which are a browser that is behind. */
static uint64_t        g_src_dropped     = 0;
static uint64_t        g_src_seen        = 0;

/* Minimal WebSocket implementation (RFC 6455) */

#define WS_MAGIC "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

/* One websocket client. Only its own tx thread writes the socket; the
 * dissection thread appends to tx, so a slow browser fills its own queue,
 * gets xoff and loses its own rows, never stalling the capture. */
typedef struct {
    int              fd;
    bool             handshake_done;
    GByteArray      *tx;          /* complete websocket frames, byte stream */
    size_t           tx_off;      /* already sent, compacted when it grows */
    pthread_mutex_t  tx_lock;
    pthread_cond_t   tx_cond;
    pthread_t        tx_tid;
    bool             tx_stop;
    bool             xoff;        /* queue went over the high water mark */
    uint32_t         dropped;     /* rows dropped since the last xon */
    uint64_t         dropped_total;
    time_t           warn_time;   /* last warning printed for this client */
} ws_client_t;

static ws_client_t *g_clients[MAX_CLIENTS];
static int          g_client_count = 0;
static pthread_mutex_t g_clients_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Lock order: g_clients_mutex -> tx_lock; g_cf_mutex released before either. */

static uint32_t rol(uint32_t v, int nb) { return (v << nb) | (v >> (32 - nb)); }

/* A sha1 of its own: that of libcrypto makes 2 MB of it present. */
static void sha1(const char *txt, uint8_t out[20])
{
    uint32_t h[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };
    uint32_t w[80], a, b, c, d, e, f;
    size_t len = strlen(txt), end = (len + 8) / 64 * 64 + 64;
    uint8_t m[256] = "";
    memcpy(m, txt, len);
    m[len] = 0x80;
    for (int i = 0; i < 4; i++)
        m[end - 4 + i] = (len * 8) >> (24 - 8 * i);
    for (size_t at = 0; at < end; at += 64) {
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)m[at + 4 * i] << 24 | m[at + 4 * i + 1] << 16 |
                   m[at + 4 * i + 2] << 8 | m[at + 4 * i + 3];
        for (int i = 16; i < 80; i++)
            w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4];
        for (int i = 0; i < 80; i++) {
            f = (i < 20) ? ((b & c) | (~b & d)) + 0x5a827999 :
                (i < 40) ? (b ^ c ^ d) + 0x6ed9eba1 :
                (i < 60) ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc :
                           (b ^ c ^ d) + 0xca62c1d6;
            f += rol(a, 5) + e + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = f;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for (int i = 0; i < 20; i++)
        out[i] = h[i / 4] >> (24 - 8 * (i % 4));
}

/* the answer to the key of a websocket */
static void ws_accept_key(const char *client_key, char *out60)
{
    char concat[128], *b64;
    uint8_t digest[20];
    g_snprintf(concat, sizeof(concat), "%s%s", client_key, WS_MAGIC);
    sha1(concat, digest);
    b64 = g_base64_encode(digest, sizeof(digest));
    g_strlcpy(out60, b64, 60);
    g_free(b64);
}

/* Write all of it through the send timeout: a short send over a network cut
 * the download below its Content-Length. Nothing taken for TX_STALL_SEC or
 * an error: false, with a KERR naming what. */
static bool send_all(int fd, const void *buf, size_t len, const char *what)
{
    size_t done = 0;
    gint64 stall = 0;
    while (done < len) {
        ssize_t w = send(fd, (const char *)buf + done, len - done, MSG_NOSIGNAL);
        if (w > 0) {
            done += w;
            stall = 0;
            continue;
        }
        if ((w < 0) && (errno == EINTR))
            continue;
        if ((w < 0) && ((errno == EAGAIN) || (errno == EWOULDBLOCK))) {
            if (!stall)
                stall = g_get_monotonic_time();
            else if (g_get_monotonic_time() - stall >=
                     (gint64) TX_STALL_SEC * G_USEC_PER_SEC) {
                KERR("WARNING client %d: %s cut at %zu of %zu bytes, nothing "
                     "taken for %d s", fd, what, done, len, TX_STALL_SEC);
                return false;
            }
            continue;
        }
        KERR("WARNING client %d: %s cut at %zu of %zu bytes: %s", fd, what,
             done, len, strerror(errno));
        return false;
    }
    return true;
}

/* Append one complete text frame (header then payload) to a byte queue. */
static void ws_frame_append_op(GByteArray *out, uint8_t op,
                               const char *payload, size_t plen)
{
    uint8_t header[10];
    size_t  hlen;

    header[0] = 0x80 | op; /* FIN + opcode */
    if (plen <= 125) {
        header[1] = (uint8_t)plen;
        hlen = 2;
    } else if (plen <= 65535) {
        header[1] = 126;
        header[2] = (plen >> 8) & 0xFF;
        header[3] =  plen       & 0xFF;
        hlen = 4;
    } else {
        header[1] = 127;
        for (int i = 0; i < 8; i++)
            header[2+i] = (plen >> (56 - 8*i)) & 0xFF;
        hlen = 10;
    }
    g_byte_array_append(out, header, hlen);
    g_byte_array_append(out, (const uint8_t *)payload, plen);
}

static void ws_frame_append(GByteArray *out, const char *payload, size_t plen)
{
    ws_frame_append_op(out, 0x01, payload, plen);
}

/* Bytes owed to a client, drained from an offset (no memmove per chunk). */
static size_t tx_queued(const ws_client_t *c)
{
    return c->tx->len - c->tx_off;
}

/* Called with tx_lock held: give the sent bytes back. */
static void tx_compact_locked(ws_client_t *c)
{
    if (c->tx_off == c->tx->len) {
        g_byte_array_set_size(c->tx, 0);
        c->tx_off = 0;
    }
    else if (c->tx_off >= TX_COMPACT) {
        g_byte_array_remove_range(c->tx, 0, c->tx_off);
        c->tx_off = 0;
    }
}

/* One warning per source per period, so a client that flaps cannot fill the
   log with the fact that it is flapping. */
static bool warn_due(time_t *last)
{
    time_t now = time(NULL);
    if (now - *last < WARN_PERIOD_SEC)
        return false;
    *last = now;
    return true;
}

/* Called with tx_lock held: announce that this client is served again. */
static void ws_xon_locked(ws_client_t *c)
{
    char note[192];
    int len = g_snprintf(note, sizeof(note),
        "{\"type\":\"flow\",\"state\":\"xon\",\"dropped\":%u,\"total\":%llu}",
        c->dropped, (unsigned long long)c->dropped_total);
    ws_frame_append(c->tx, note, len);
    KERR("WARNING flow: client %d served again, %u rows lost while behind "
                    "(%llu total)",
            c->fd, c->dropped, (unsigned long long)c->dropped_total);
    c->xoff   = false;
    c->dropped = 0;
}

/* The only place a row is dropped, g_clients_mutex held. rows > 0: a packet
   batch, droppable; 0: control, goes until the hard cap. */
static void ws_enqueue(ws_client_t *c, const char *json, size_t len,
                       uint32_t rows, bool droppable)
{
    char note[192];
    int  nlen;

    pthread_mutex_lock(&c->tx_lock);

    if (droppable && (c->xoff || (tx_queued(c) >= TX_HIGH_WATER))) {
        if (!c->xoff) {
            c->xoff = true;
            nlen = g_snprintf(note, sizeof(note),
                "{\"type\":\"flow\",\"state\":\"xoff\",\"queued\":%u}",
                (unsigned)tx_queued(c));
            ws_frame_append(c->tx, note, nlen);
            pthread_cond_signal(&c->tx_cond);
            if (warn_due(&c->warn_time))
                KERR("WARNING flow: client %d is behind, %u bytes queued, "
                                "dropping rows",
                        c->fd, (unsigned)tx_queued(c));
        }
        c->dropped       += rows;
        c->dropped_total += rows;
        pthread_mutex_unlock(&c->tx_lock);
        return;
    }

    if (tx_queued(c) + len + 10 > TX_HARD_CAP) {
        c->dropped       += rows;
        c->dropped_total += rows;
        if (warn_due(&c->warn_time))
            KERR("ERROR flow: client %d queue full at %u bytes, "
                            "a message was dropped",
                    c->fd, (unsigned)tx_queued(c));
        pthread_mutex_unlock(&c->tx_lock);
        return;
    }

    ws_frame_append(c->tx, json, len);
    pthread_cond_signal(&c->tx_cond);
    pthread_mutex_unlock(&c->tx_lock);
}

/* The answer to a ping, its payload echoed, 125 bytes at most. */
static void ws_pong(ws_client_t *c, const char *payload, size_t plen)
{
    pthread_mutex_lock(&c->tx_lock);
    ws_frame_append_op(c->tx, 0x0A, payload, (plen > 125) ? 125 : plen);
    pthread_cond_signal(&c->tx_cond);
    pthread_mutex_unlock(&c->tx_lock);
}

static ws_client_t *client_by_fd_locked(int fd)
{
    for (int i = 0; i < g_client_count; i++)
        if (g_clients[i]->fd == fd)
            return g_clients[i];
    return NULL;
}

/* Queue a control message for one client. Every existing call site keeps its
   fd, and none of them holds g_cf_mutex when it gets here. */
static void ws_send_text(int fd, const char *payload, size_t plen)
{
    ws_client_t *c;
    pthread_mutex_lock(&g_clients_mutex);
    c = client_by_fd_locked(fd);
    if (c)
        ws_enqueue(c, payload, plen, 0, false);
    pthread_mutex_unlock(&g_clients_mutex);
}

/* Queue a message for every client. rows > 0 marks it droppable. */
static void ws_broadcast_rows(const char *json, uint32_t rows)
{
    size_t len = strlen(json);
    pthread_mutex_lock(&g_clients_mutex);
    for (int i = 0; i < g_client_count; i++)
        if (g_clients[i]->handshake_done)
            ws_enqueue(g_clients[i], json, len, rows, rows != 0);
    pthread_mutex_unlock(&g_clients_mutex);
}

static void ws_broadcast(const char *json)
{
    ws_broadcast_rows(json, 0);
}

/* Drains one client's queue onto its socket. The send may block, and that is
   the point: only this thread waits for the browser. */
static void *tx_thread(void *arg)
{
    ws_client_t *c = (ws_client_t *)arg;
    uint8_t chunk[TX_CHUNK];
    gint64  stall = 0;   /* monotonic us of the first send refused */
    size_t  n, done;
    ssize_t w;

    while (1) {
        pthread_mutex_lock(&c->tx_lock);
        while (!c->tx_stop && (tx_queued(c) == 0))
            pthread_cond_wait(&c->tx_cond, &c->tx_lock);
        if (c->tx_stop) {
            pthread_mutex_unlock(&c->tx_lock);
            break;
        }
        n = (tx_queued(c) < TX_CHUNK) ? tx_queued(c) : TX_CHUNK;
        memcpy(chunk, c->tx->data + c->tx_off, n);
        c->tx_off += n;
        tx_compact_locked(c);
        if (c->xoff && (tx_queued(c) < TX_LOW_WATER))
            ws_xon_locked(c);
        pthread_mutex_unlock(&c->tx_lock);

        done = 0;
        while (done < n) {
            w = send(c->fd, chunk + done, n - done, MSG_NOSIGNAL);
            if (w > 0) {
                done += w;
                stall = 0;
                continue;
            }
            if ((w < 0) && (errno == EINTR))
                continue;
            /* SO_SNDTIMEO: keep and retry (a half frame is unreadable); cut only after TX_STALL_SEC of nothing. */
            if ((w < 0) && ((errno == EAGAIN) || (errno == EWOULDBLOCK))) {
                if (!stall)
                    stall = g_get_monotonic_time();
                else if (g_get_monotonic_time() - stall >=
                         (gint64) TX_STALL_SEC * G_USEC_PER_SEC) {
                    KERR("ERROR flow: client %d took nothing for "
                                    "%d seconds, closing it",
                            c->fd, TX_STALL_SEC);
                    goto dead;
                }
                continue;
            }
            goto dead;
        }
    }
    return NULL;

dead:
    /* Wake the reader so the client is torn down from one place only. */
    shutdown(c->fd, SHUT_RDWR);
    return NULL;
}

/* One received frame, unmasked into out (RX_BUFSIZE bytes). >0: bytes used,
   its payload length in *plen; -1: not all there yet; -2: a frame rx cannot
   hold, its declared payload length in *plen. */
static int ws_decode_frame(const uint8_t *buf, int buflen, char *out,
                           uint64_t *plen_out)
{
    if (buflen < 2) return -1;
    bool masked   = (buf[1] & 0x80) != 0;
    uint64_t plen = buf[1] & 0x7F;
    int  off = 2;

    if (plen == 126) {
        if (buflen < 4) return -1;
        plen = ((uint64_t)buf[2] << 8) | buf[3];
        off = 4;
    } else if (plen == 127) {
        if (buflen < 10) return -1;
        plen = 0;
        for (int i = 0; i < 8; i++) plen = (plen << 8) | buf[2+i];
        off = 10;
    }
    *plen_out = plen;
    if ((plen >= RX_BUFSIZE) ||
        ((uint64_t)off + (masked ? 4 : 0) + plen > RX_BUFSIZE - 1))
        return -2;

    uint8_t mask[4] = {0,0,0,0};
    if (masked) {
        if (buflen < off + 4) return -1;
        memcpy(mask, buf + off, 4);
        off += 4;
    }
    if (off + (int)plen > buflen) return -1;

    for (int i = 0; i < (int)plen; i++)
        out[i] = (char)(buf[off + i] ^ mask[i % 4]);
    out[plen] = '\0';
    return off + (int)plen;
}

/* JSON helpers */

/* Escape a C string for JSON — returns newly allocated string */
/* a string of json, null when there is none */
static void json_text(GString *gs, const char *s)
{
    size_t len;
    if (!s) {
        g_string_append(gs, "null");
        return;
    }
    g_string_append_c(gs, '"');
    for (; *s; s++) {
        for (len = 0; ((unsigned char)s[len] >= 0x20) && (s[len] != '"') &&
                      (s[len] != '\\'); len++)
            ;
        g_string_append_len(gs, s, len);
        s += len;
        if (!*s)
            break;
        g_string_append_c(gs, '\\');
        if      (*s == '\n') g_string_append_c(gs, 'n');
        else if (*s == '\r') g_string_append_c(gs, 'r');
        else if (*s == '\t') g_string_append_c(gs, 't');
        else if (*s & 0xe0)  g_string_append_c(gs, *s);
        else                 g_string_append_printf(gs, "u%04x", *s);
    }
    g_string_append_c(gs, '"');
}

/* the titles of the columns, then their text for a frame */
static void json_titles(GString *gs)
{
    for (int i = 0; i < g_cf.cinfo.num_cols; i++) {
        g_string_append_c(gs, i ? ',' : '[');
        json_text(gs, g_cf.cinfo.columns[i].col_title);
    }
    g_string_append_c(gs, ']');
}

static void json_row(GString *gs, uint32_t num)
{
    g_string_append_printf(gs, "{\"num\":%u,\"cols\":", num);
    for (int i = 0; i < g_cf.cinfo.num_cols; i++) {
        const char *text = get_column_text(&g_cf.cinfo, i);
        g_string_append_c(gs, i ? ',' : '[');
        json_text(gs, text ? text : "");
    }
    g_string_append(gs, "]}");
}

/* Proto-tree → JSON */

/* outside the dissection nothing else catches what epan throws */
static void field_label(field_info *fi, char *filled)
{
    filled[0] = '\0';
    TRY {
        proto_item_fill_label(fi, filled);
    }
    CATCH_ALL {
        KERR("WARNING no text for the field %s: %s", fi->hfinfo->abbrev,
             GET_MESSAGE ? GET_MESSAGE : "no reason given");
        g_strlcpy(filled, fi->hfinfo->name, ITEM_LABEL_LENGTH);
    }
    ENDTRY;
}

static void proto_node_to_json(proto_node *node, GString *gs, int depth)
{
    if (!node) return;

    field_info *fi = node->finfo;
    if (!fi) return;

    /* a field with no text of its own gets it from its value, as wireshark
       shows it; called from inside the dissect, where it is valid */
    char filled[ITEM_LABEL_LENGTH];
    const char *label_str = "";
    if (fi->rep)
        label_str = fi->rep->representation;
    else if (fi->hfinfo) {
        field_label(fi, filled);
        label_str = filled;
    }
    const char *abbrev_str = (fi->hfinfo) ? fi->hfinfo->abbrev : NULL;

    g_string_append(gs, "{\"label\":");
    json_text(gs, label_str);
    g_string_append(gs, ",\"abbrev\":");
    json_text(gs, abbrev_str);
    g_string_append_printf(gs, ",\"start\":%d,\"length\":%d", fi->start,
                           fi->length);

    /* Children */
    if (node->first_child) {
        g_string_append(gs, ",\"children\":[");
        bool first = true;
        for (proto_node *child = node->first_child; child; child = child->next) {
            if (!first) g_string_append_c(gs, ',');
            first = false;
            proto_node_to_json(child, gs, depth + 1);
        }
        g_string_append_c(gs, ']');
    }

    g_string_append_c(gs, '}');
}

/* Packet-list summary → JSON */


static tvbuff_t *frame_tvb(const frame_data *fd, Buffer *buf)
{
    return tvb_new_real_data(ws_buffer_start_ptr(buf), fd->cap_len,
                             fd->pkt_len > INT_MAX ? INT_MAX : fd->pkt_len);
}

/* the row of a frame dissected again, its bytes in ba */
static void row_again(GString *gs, frame_data *fdata, GByteArray *ba)
{
    wtap_rec rec;
    Buffer   buf;
    epan_dissect_t edt;

    memset(&rec, 0, sizeof(rec));
    ws_buffer_init(&buf, 1514);
    rec.rec_type                           = REC_TYPE_PACKET;
    rec.presence_flags                     = WTAP_HAS_TS | WTAP_HAS_CAP_LEN;
    rec.rec_header.packet_header.caplen    = ba->len;
    rec.rec_header.packet_header.len       = ba->len;
    rec.rec_header.packet_header.pkt_encap = g_cf.cd_t;
    ws_buffer_append(&buf, ba->data, ba->len);
    epan_dissect_init(&edt, g_cf.epan, false, false);
    epan_dissect_run(&edt, &rec, frame_tvb(fdata, &buf), fdata, &g_cf.cinfo);
    epan_dissect_fill_in_columns(&edt, true);
    json_row(gs, fdata->num);
    epan_dissect_cleanup(&edt);
    ws_buffer_free(&buf);
}

/* Command handlers */

static void send_error(int fd, const char *msg)
{
    KERR("WARNING client %d: sent the error: %s", fd, msg);
    GString *gs = g_string_new("{\"type\":\"error\",\"msg\":");
    json_text(gs, msg);
    g_string_append_c(gs, '}');
    ws_send_text(fd, gs->str, gs->len);
    g_string_free(gs, TRUE);
}

/* Live capture from Unix-socket pcap stream */

/* {"type":"stopped"}, reason NULL when asked: capacity, or ended when the
   capture ended by itself, its snf gone or never there. */
static char *stopped_json(const char *reason)
{
    return g_strdup_printf("{\"type\":\"stopped\",\"frames\":%u%s%s%s}",
                           g_frame_count, reason ? ",\"reason\":\"" : "",
                           reason ? reason : "", reason ? "\"" : "");
}

/* the dissection thread takes what waits, then tells the end */
static void capture_ended(void)
{
    close(g_pkt_pipe[1]);
}

/* Read exactly n bytes from fd, retrying on short reads. Returns false on EOF/error. */
static bool read_exact(int fd, void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t r = read(fd, (char *)buf + done, n - done);
        if (r <= 0) return false;
        done += r;
    }
    return true;
}

/* Write all of n bytes to a pipe left non-blocking, waiting for room. */
static int write_blocking(int fd, const void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t w = write(fd, (const char *)buf + done, n - done);
        if (w > 0) { done += w; continue; }
        if ((w < 0) && ((errno == EAGAIN) || (errno == EWOULDBLOCK) ||
                        (errno == EINTR))) {
            struct pollfd p = { .fd = fd, .events = POLLOUT };
            poll(&p, 1, 100);
            continue;
        }
        return -1;
    }
    return 0;
}

/* Row batch of the dissection thread: filled with g_cf_mutex held, flushed
   without it, so g_cf_mutex and g_clients_mutex are never held together. */
static GString *g_batch      = NULL;
static uint32_t g_batch_rows = 0;
static uint32_t g_batch_first = 0;   /* the frame of its first row */
static uint32_t g_list_last  = 0;     /* the last frame a list went up to */
static gint64   g_flush_us   = 0;    /* when the last batch left */
static bool     g_cols_sent  = false;
/* A filter change makes the rows gathered before it stale: the replay of the
   filter holds them. g_order keeps a flush and a replay from crossing: each
   row goes to a client by one of them, once. */
static uint32_t g_filter_gen = 0;
static uint32_t g_batch_gen  = 0;
static pthread_mutex_t g_order = PTHREAD_MUTEX_INITIALIZER;

/* Called with g_cf_mutex held, so g_cf.cinfo can be read. */
static void batch_open(void)
{
    if (g_batch->len && (g_batch_gen != g_filter_gen)) {
        g_string_truncate(g_batch, 0);
        g_batch_rows = 0;
    }
    if (g_batch->len)
        return;
    g_batch_gen = g_filter_gen;
    g_string_append(g_batch, "{\"type\":\"packet_list\",\"cols\":");
    if (!g_cols_sent) {
        json_titles(g_batch);
        g_cols_sent = true;
    }
    else
        g_string_append(g_batch, "null");
    g_string_append(g_batch, ",\"packets\":[");
}

/* Send whatever has been gathered. Must run without g_cf_mutex held. */
static void batch_flush(void)
{
    char *json;
    if (!g_batch_rows) {
        g_string_truncate(g_batch, 0);
        return;
    }
    g_flush_us = g_get_monotonic_time();
    g_string_append_printf(g_batch, "],\"total\":%u}", g_frame_count);
    json = g_strdup(g_batch->str);
    g_string_truncate(g_batch, 0);
    pthread_mutex_lock(&g_order);
    if (g_batch_gen == g_filter_gen) {
        if (g_batch_first <= g_list_last)
            KERR("ERROR rows of the frames %u to %u told twice, in a list and "
                 "in a batch", g_batch_first, g_list_last);
        ws_broadcast_rows(json, g_batch_rows);
    }
    g_batch_rows = 0;
    pthread_mutex_unlock(&g_order);
    g_free(json);
}

/* Dissect one raw packet and add its row to the batch.
   Called with g_cf_mutex held. */
static void live_dissect_and_queue(const uint8_t *data, uint32_t caplen,
                                   uint32_t origlen, uint32_t ts_sec,
                                   uint32_t ts_usec)
{
    g_frame_count++;
    uint32_t fn = g_frame_count;

    /* Build wtap_rec */
    wtap_rec rec;
    memset(&rec, 0, sizeof(rec));
    rec.rec_type           = REC_TYPE_PACKET;
    rec.presence_flags     = WTAP_HAS_TS | WTAP_HAS_CAP_LEN;
    rec.ts.secs            = ts_sec;
    rec.ts.nsecs           = ts_usec * 1000;
    rec.tsprec             = WS_TSPREC_USEC;
    rec.rec_header.packet_header.caplen    = caplen;
    rec.rec_header.packet_header.len       = origlen;
    rec.rec_header.packet_header.pkt_encap = g_cf.cd_t;

    /* Build a local frame_data, then add to sequence (which copies it) */
    frame_data fdlocal;
    frame_data_init(&fdlocal, fn, &rec, 0, g_cf.cum_bytes);
    fdlocal.passed_dfilter = 1;

    frame_data *fdata = frame_data_sequence_add(g_cf.provider.frames, &fdlocal);
    g_cf.count = fn;
    fdata->passed_dfilter = 0;

    /* Set timing fields on the sequence-owned copy so provider.ref stays valid */
    frame_data_set_before_dissect(fdata, &g_cf.elapsed_time,
                                  &g_cf.provider.ref, g_cf.provider.prev_dis);

    /* Keep a copy of raw bytes for later re-dissection (select / bytes cmds) */
    if (g_live_pkts) {
        GByteArray *ba = g_byte_array_new();
        g_byte_array_append(ba, data, caplen);
        g_hash_table_insert(g_live_pkts, GUINT_TO_POINTER(fn), ba);
        if (fn > KEEP_RAW)
            g_hash_table_remove(g_live_pkts, GUINT_TO_POINTER(fn - KEEP_RAW));
    }

    /* Dissect using the sequence-owned frame_data */
    Buffer buf_holder;
    ws_buffer_init(&buf_holder, caplen);
    /* ws_buffer_append takes a non-const source although it only copies from */
    /* it; data is our read-only packet buffer, so the cast is safe. */
    ws_buffer_append(&buf_holder, (uint8_t *)data, caplen);

    /* A tree is built only when there is a filter to apply to it, and then
       only for the fields that filter names. */
    bool want_tree = (g_live_dfcode != NULL);
    epan_dissect_t *edt = epan_dissect_new(g_cf.epan, want_tree, false);
    if (g_live_dfcode)
        epan_dissect_prime_with_dfilter(edt, g_live_dfcode);
    epan_dissect_run(edt, &rec,
                     frame_tvb(fdata, &buf_holder),
                     fdata, &g_cf.cinfo);

    if (g_live_dfcode && !dfilter_apply_edt(g_live_dfcode, edt)) {
        /* Kept and counted, never sent: this is where the volume goes. */
        frame_data_set_after_dissect(fdata, &g_cf.cum_bytes);
        epan_dissect_free(edt);
        ws_buffer_free(&buf_holder);
        return;
    }

    fdata->passed_dfilter = 1;
    epan_dissect_fill_in_columns(edt, true);
    frame_data_set_after_dissect(fdata, &g_cf.cum_bytes);
    g_cf.provider.prev_dis = fdata;

    batch_open();
    if (g_batch_rows)
        g_string_append_c(g_batch, ',');
    else
        g_batch_first = fn;
    json_row(g_batch, fn);
    g_batch_rows++;

    epan_dissect_free(edt);
    ws_buffer_free(&buf_holder);
    /* fdata is owned by the sequence; fdlocal is on the stack — no cleanup needed */
}

/* A subscriber of <snf_path>_pcap_sock, the socket of the capture: a stream of
 * its own, its own pcap file header first. Returns a read fd, or -1 with
 * errno. */
#define SNF_SOCK_WAIT_S 15
static int open_fanout_sock(const char *snf_path)
{
    struct sockaddr_un sa = {0};
    int err, fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        KERR("ERROR socket: %s", strerror(errno));
        return -1;
    }
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s_pcap_sock", snf_path);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        err = errno;
        /* ENOENT, ECONNREFUSED: the snf not up yet, the caller waits */
        if ((err != ENOENT) && (err != ECONNREFUSED))
            KERR("ERROR connect %s: %s", sa.sun_path, strerror(err));
        close(fd);
        errno = err;
        return -1;
    }
    return fd;
}

static pthread_mutex_t g_capture_fd_mutex = PTHREAD_MUTEX_INITIALIZER;

static void capture_close(int fd)
{
    pthread_mutex_lock(&g_capture_fd_mutex);
    g_capture_fd = -1;
    close(fd);
    pthread_mutex_unlock(&g_capture_fd_mutex);
}

/* its blocking read returns at once */
static void capture_wake(void)
{
    pthread_mutex_lock(&g_capture_fd_mutex);
    if (g_capture_fd >= 0)
        shutdown(g_capture_fd, SHUT_RDWR);
    pthread_mutex_unlock(&g_capture_fd_mutex);
}

/* Background thread: the pcap of the capture, as a subscriber of its socket */
static void *capture_thread(void *arg)
{
    const char *snf_path = (const char *)arg;
    int fd = -1;

    /* it may still be coming up, right after the interface is made */
    for (int i = 0; (i < SNF_SOCK_WAIT_S * 10) && (fd < 0); i++) {
        fd = open_fanout_sock(snf_path);
        if (fd < 0)
            usleep(100000);
    }
    if (fd < 0) {
        KERR("ERROR nothing serves %s_pcap_sock after %d s: %s", snf_path,
             SNF_SOCK_WAIT_S, strerror(errno));
        capture_ended();
        return NULL;
    }
    fprintf(stderr, "capture_thread: subscriber of %s_pcap_sock\n",
            snf_path);
    g_capture_fd = fd;

    /* Read pcap magic */
    uint32_t magic = 0;
    if (!read_exact(fd, &magic, 4)) {
        KERR("ERROR cannot read the magic of the capture");
        capture_close(fd); capture_ended(); return NULL;
    }

    bool byte_swapped = false;
    bool nsec         = false;
    if      (magic == PCAP_MAGIC)         { /* native, us timestamps */ }
    else if (magic == PCAP_SWAPPED_MAGIC) { byte_swapped = true; }
    else if (magic == PCAP_NSEC_MAGIC)    { nsec = true; }
    else if (magic == PCAP_SWAPPED_NSEC_MAGIC) { byte_swapped = true; nsec = true; }
    else {
        KERR("ERROR unexpected magic 0x%08x of the capture", magic);
        capture_close(fd); capture_ended(); return NULL;
    }

    /* Read global header */
    struct pcap_hdr ghdr;
    if (!read_exact(fd, &ghdr, sizeof(ghdr))) {
        KERR("ERROR cannot read global header");
        capture_close(fd); capture_ended(); return NULL;
    }
    if (byte_swapped) {
        ghdr.snaplen = __builtin_bswap32(ghdr.snaplen);
        ghdr.network = __builtin_bswap32(ghdr.network);
    }

    pthread_mutex_lock(&g_cf_mutex);
    g_cf.cd_t = wtap_pcap_encap_to_wtap_encap(ghdr.network);
    g_pcap_network = ghdr.network;   /* remember for cmd_save's pcap header */
    g_frame_count = 0;
    nstime_set_zero(&g_cf.elapsed_time);
    g_cf.cum_bytes       = 0;
    g_cf.provider.ref    = NULL;
    g_cf.provider.prev_dis = NULL;
    if (g_live_pkts)
        g_hash_table_destroy(g_live_pkts);
    g_live_pkts = g_hash_table_new_full(g_direct_hash, g_direct_equal,
                                        NULL,
                                        (GDestroyNotify)g_byte_array_unref);
    pthread_mutex_unlock(&g_cf_mutex);

    fprintf(stderr, "capture_thread: live capture started linktype=%u encap=%d\n",
            ghdr.network, g_cf.cd_t);
    /* the page offers what fits the link: the ip toggle on 802.11 */
    {
        char link[64];
        g_snprintf(link, sizeof(link), "{\"type\":\"link\",\"linktype\":%u}",
                   ghdr.network);
        g_link_known = true;
        ws_broadcast(link);
    }

    uint32_t snaplen = ghdr.snaplen ? ghdr.snaplen : 262144;
    uint8_t *pkt_buf = g_malloc(snaplen + 16);
    uint8_t  wbuf[PIPE_BUF];
    time_t   src_warn = 0;

    while (g_capture_running) {
        struct pcaprec_hdr rhdr;
        if (!read_exact(fd, &rhdr, sizeof(rhdr))) break;

        if (byte_swapped) {
            rhdr.ts_sec   = __builtin_bswap32(rhdr.ts_sec);
            rhdr.ts_usec  = __builtin_bswap32(rhdr.ts_usec);
            rhdr.incl_len = __builtin_bswap32(rhdr.incl_len);
            rhdr.orig_len = __builtin_bswap32(rhdr.orig_len);
        }
        if (nsec) rhdr.ts_usec /= 1000;

        if (rhdr.incl_len > snaplen + 16) {
            KERR("ERROR insane incl_len %u", rhdr.incl_len);
            break;
        }

        if (!read_exact(fd, pkt_buf, rhdr.incl_len)) break;

        /* To the dissection thread (epan TRY/CATCH is thread-local). Header
           and payload in ONE write: below PIPE_BUF it is atomic, a full pipe
           gives EAGAIN and the packet is dropped and counted here. */
        pkt_header_t ph = {
            .caplen  = rhdr.incl_len,
            .origlen = rhdr.orig_len,
            .ts_sec  = rhdr.ts_sec,
            .ts_usec = rhdr.ts_usec,
        };
        size_t need = sizeof(ph) + rhdr.incl_len;
        g_src_seen++;
        if (need <= sizeof(wbuf)) {
            memcpy(wbuf, &ph, sizeof(ph));
            memcpy(wbuf + sizeof(ph), pkt_buf, rhdr.incl_len);
            ssize_t w = write(g_pkt_pipe[1], wbuf, need);
            if ((w < 0) && ((errno == EAGAIN) || (errno == EWOULDBLOCK))) {
                g_src_dropped++;
                if (warn_due(&src_warn))
                    KERR("WARNING flow: dissection is behind, %llu of %llu "
                                    "packets dropped at the input",
                            (unsigned long long)g_src_dropped,
                            (unsigned long long)g_src_seen);
                continue;
            }
            if (w != (ssize_t)need) break;
        }
        else {
            /* Bigger than the atomic size: this one waits rather than risk
               a torn record. Only jumbo snaplens get here. */
            if (write_blocking(g_pkt_pipe[1], &ph, sizeof(ph)) < 0) break;
            if (write_blocking(g_pkt_pipe[1], pkt_buf, rhdr.incl_len) < 0) break;
        }
    }

    g_free(pkt_buf);
    capture_close(fd);
    capture_ended();
    fprintf(stderr, "capture_thread: stopped after %u packets\n", g_frame_count);
    return NULL;
}

/* What was lost at the input, reported to the panel when it changes. */
static void report_source_drops(void)
{
    static uint64_t last = 0;
    static time_t   when = 0;
    char msg[192];

    if ((g_src_dropped == last) || !warn_due(&when))
        return;
    last = g_src_dropped;
    g_snprintf(msg, sizeof(msg),
        "{\"type\":\"flow\",\"state\":\"source\",\"dropped\":%llu,\"seen\":%llu}",
        (unsigned long long)g_src_dropped, (unsigned long long)g_src_seen);
    ws_broadcast(msg);
}

/* the milliseconds to the next batch, 0 when it may leave: a row after a
   silence leaves at once, those of a stream gather */
static int batch_wait_ms(void)
{
    gint64 gone = (g_get_monotonic_time() - g_flush_us) / 1000;
    return (g_batch_rows && (gone < BATCH_MAX_MS)) ? BATCH_MAX_MS - gone :
           g_batch_rows ? 0 : BATCH_MAX_MS;
}

/* Dissection thread, big stack for deep dissector chains. */
static void *dissect_thread(void *arg)
{
    (void)arg;
    uint8_t buf[65536];
    struct pollfd pfd = { .fd = g_pkt_pipe[0], .events = POLLIN };
    bool full = false;
    char *msg;

    while (g_capture_running) {
        pkt_header_t ph;
        ssize_t r;

        int pr = poll(&pfd, 1, batch_wait_ms());
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) {
            batch_flush();
            report_source_drops();
            continue;
        }

        r = read(g_pkt_pipe[0], &ph, sizeof(ph));
        if (r != (ssize_t)sizeof(ph)) break;
        if (ph.caplen > sizeof(buf)) break;  /* sanity */

        ssize_t got = 0;
        while (got < (ssize_t)ph.caplen) {
            r = read(g_pkt_pipe[0], buf + got, ph.caplen - got);
            if (r <= 0) goto done;
            got += r;
        }

        pthread_mutex_lock(&g_cf_mutex);
        if (g_frame_count >= MAX_PACKETS)
            full = true;
        else
            live_dissect_and_queue(buf, ph.caplen, ph.origlen,
                                   ph.ts_sec, ph.ts_usec);
        pthread_mutex_unlock(&g_cf_mutex);

        if (full) {
            g_capture_running = false;
            capture_wake();
            KERR("ERROR capacity: %d packets held, the capture is stopped",
                    MAX_PACKETS);
            break;
        }
        /* Both of these take g_clients_mutex, so neither may run above. */
        /* a steady stream never lets the poll time out */
        if ((g_batch_rows >= BATCH_MAX_ROWS) || !batch_wait_ms()) {
            batch_flush();
            report_source_drops();
        }
    }
done:
    batch_flush();
    /* its last row gone: the end told to every panel, once */
    msg = stopped_json(full ? "capacity" : g_capture_running ? "ended" : NULL);
    g_capture_running = false;
    ws_broadcast(msg);
    g_free(msg);
    return NULL;
}

static void start_live_capture(const char *path)
{
    if (g_capture_running) return;
    if (pipe(g_pkt_pipe) < 0) {
        KERR("ERROR pipe: %s", strerror(errno));
        return;
    }
    /* Room for a burst, and a write side that reports a full pipe instead of
       waiting on it. */
    /* F_SETPIPE_SZ above pipe-max-size is EPERM and leaves 64k (600 packets): ask what the kernel allows. */
    {
        long want = PKT_PIPE_BYTES, maxsz = 0;
        FILE *f = fopen("/proc/sys/fs/pipe-max-size", "r");
        if (f) {
            if (fscanf(f, "%ld", &maxsz) != 1)
                maxsz = 0;
            fclose(f);
        }
        if (maxsz > 0 && maxsz < want)
            want = maxsz;
        if (fcntl(g_pkt_pipe[1], F_SETPIPE_SZ, want) < 0)
            KERR("ERROR packet pipe stays at %ld bytes, %ld refused: %s",
                    (long)fcntl(g_pkt_pipe[1], F_GETPIPE_SZ), want, strerror(errno));
    }
    fcntl(g_pkt_pipe[1], F_SETFL,
          fcntl(g_pkt_pipe[1], F_GETFL, 0) | O_NONBLOCK);

    if (!g_batch)
        g_batch = g_string_new(NULL);
    g_capture_running = true;

    /* Capture thread: reads the pcap, writes raw packets to pipe */
    pthread_create(&g_capture_thread, NULL, capture_thread, (void *)path);
    pthread_detach(g_capture_thread);

    /* Dissection thread: reads from pipe, dissects, broadcasts.
       64 MB stack — Wireshark dissectors can be deeply recursive. */
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64 * 1024 * 1024);
    pthread_t dtid;
    pthread_create(&dtid, &attr, dissect_thread, NULL);
    pthread_attr_destroy(&attr);
    pthread_detach(dtid);
}

/* cmd: open — kept for filter replay; not used for live socket */
/* cmd: select — send proto tree for a frame */
static void cmd_select(int fd, uint32_t frame_num)
{
    pthread_mutex_lock(&g_cf_mutex);

    frame_data *fdata = frame_data_sequence_find(g_cf.provider.frames, frame_num);
    if (!fdata) {
        pthread_mutex_unlock(&g_cf_mutex);
        send_error(fd, "Frame not found");
        return;
    }

    wtap_rec rec;
    Buffer   buf;
    memset(&rec, 0, sizeof(rec));
    ws_buffer_init(&buf, 1514);

    /* For live captures use the in-memory store; for file captures seek via wtap. */
    GByteArray *live_ba = g_live_pkts
        ? g_hash_table_lookup(g_live_pkts, GUINT_TO_POINTER(frame_num))
        : NULL;

    if (live_ba) {
        rec.rec_type                           = REC_TYPE_PACKET;
        rec.presence_flags                     = WTAP_HAS_TS | WTAP_HAS_CAP_LEN;
        rec.rec_header.packet_header.caplen    = live_ba->len;
        rec.rec_header.packet_header.len       = live_ba->len;
        rec.rec_header.packet_header.pkt_encap = g_cf.cd_t;
        ws_buffer_append(&buf, live_ba->data, live_ba->len);
    } else {
        /* No wtap file behind a live capture: bytes past KEEP_RAW are gone. */
        pthread_mutex_unlock(&g_cf_mutex);
        ws_buffer_free(&buf);
        send_error(fd, "Frame bytes no longer kept");
        return;
    }

    epan_dissect_t edt;
    epan_dissect_init(&edt, g_cf.epan, true, true);
    epan_dissect_run(&edt, &rec,
                     frame_tvb(fdata, &buf),
                     fdata, &g_cf.cinfo);

    /* Build JSON tree */
    GString *gs = g_string_new(NULL);
    g_string_append_printf(gs, "{\"type\":\"proto_tree\",\"frame\":%u,\"tree\":[",
                           frame_num);

    bool first = true;
    for (proto_node *top = edt.tree->first_child; top; top = top->next) {
        if (!first) g_string_append_c(gs, ',');
        first = false;
        proto_node_to_json(top, gs, 0);
    }
    g_string_append(gs, "]}");

    epan_dissect_cleanup(&edt);
    ws_buffer_free(&buf);
    pthread_mutex_unlock(&g_cf_mutex);

    char *json = g_string_free(gs, FALSE);
    ws_send_text(fd, json, strlen(json));
    g_free(json);
}

/* cmd: bytes — send hex + ascii dump */
static void cmd_bytes(int fd, uint32_t frame_num)
{
    pthread_mutex_lock(&g_cf_mutex);

    frame_data *fdata = frame_data_sequence_find(g_cf.provider.frames, frame_num);
    if (!fdata) {
        pthread_mutex_unlock(&g_cf_mutex);
        send_error(fd, "Frame not found");
        return;
    }

    wtap_rec rec;
    Buffer   buf;
    memset(&rec, 0, sizeof(rec));
    ws_buffer_init(&buf, 65536);

    GByteArray *live_ba = g_live_pkts
        ? g_hash_table_lookup(g_live_pkts, GUINT_TO_POINTER(frame_num))
        : NULL;

    if (live_ba) {
        ws_buffer_append(&buf, live_ba->data, live_ba->len);
    } else {
        pthread_mutex_unlock(&g_cf_mutex);
        ws_buffer_free(&buf);
        send_error(fd, "Frame bytes no longer kept");
        return;
    }

    const uint8_t *data   = ws_buffer_start_ptr(&buf);
    uint32_t       datalen = (uint32_t)ws_buffer_length(&buf);

    GString *hex   = g_string_new(NULL);
    GString *ascii = g_string_new(NULL);

    for (uint32_t i = 0; i < datalen; i++) {
        g_string_append_printf(hex, "%02x", data[i]);
        char c = (data[i] >= 0x20 && data[i] < 0x7f) ? (char)data[i] : '.';
        if (c == '"' || c == '\\') g_string_append_c(ascii, '\\');
        g_string_append_c(ascii, c);
    }

    pthread_mutex_unlock(&g_cf_mutex);
    ws_buffer_free(&buf);

    char *json = g_strdup_printf(
        "{\"type\":\"bytes\",\"frame\":%u,\"len\":%u,\"hex\":\"%s\",\"ascii\":\"%s\"}",
        frame_num, datalen, hex->str, ascii->str);

    ws_send_text(fd, json, strlen(json));
    g_free(json);
    g_string_free(hex,   TRUE);
    g_string_free(ascii, TRUE);
}

/* Bounded packet list, built with g_cf_mutex already held. Defined with the
   rest of the replay path further down. */
static char *build_list_json_locked(void);
static void cmd_filter_ordered(int fd, const char *expr);

/* cmd: filter. The expression is kept for the live stream; the scan below
 * gives the packets already held the same verdict. The list is bounded and
 * built with the lock held (an unbounded "ip" answer was megabytes). */
static void cmd_filter(int fd, const char *expr)
{
    pthread_mutex_lock(&g_order);
    cmd_filter_ordered(fd, expr);
    pthread_mutex_unlock(&g_order);
}

static void cmd_filter_ordered(int fd, const char *expr)
{
    pthread_mutex_lock(&g_cf_mutex);
    if (!g_cf.provider.frames) {
        pthread_mutex_unlock(&g_cf_mutex);
        send_error(fd, "No file open");
        return;
    }

    dfilter_t  *dfcode = NULL;
    df_error_t *df_err = NULL;

    if (expr && *expr) {
        if (!dfilter_compile(expr, &dfcode, &df_err)) {
            pthread_mutex_unlock(&g_cf_mutex);
            send_error(fd, df_err ? df_err->msg : "Filter error");
            if (df_err) df_error_free(&df_err);
            return;
        }
    }

    /* Taken: the rows gathered before it are in its replay. A refused one
       changes nothing. */
    g_filter_gen += 1;
    if (g_live_dfcode)
        dfilter_free(g_live_dfcode);
    g_live_dfcode = dfcode;
    g_free(g_live_filter_expr);
    g_live_filter_expr = g_strdup(expr ? expr : "");

    for (uint32_t fn = 1; fn <= g_cf.count; fn++) {
        frame_data *fdata = frame_data_sequence_find(g_cf.provider.frames, fn);
        if (!fdata)
            continue;
        if (!dfcode) {
            fdata->passed_dfilter = 1;
            continue;
        }
        /* Bytes gone from the ring: the frame cannot be judged, it is out. */
        if ((g_cf.count > KEEP_RAW) && (fn <= g_cf.count - KEEP_RAW)) {
            fdata->passed_dfilter = 0;
            continue;
        }

        wtap_rec rec2;
        Buffer   buf2;
        memset(&rec2, 0, sizeof(rec2));
        ws_buffer_init(&buf2, 1514);

        GByteArray *live_ba = g_live_pkts
            ? g_hash_table_lookup(g_live_pkts, GUINT_TO_POINTER(fn))
            : NULL;

        if (live_ba) {
            rec2.rec_type                           = REC_TYPE_PACKET;
            rec2.presence_flags                     = WTAP_HAS_TS | WTAP_HAS_CAP_LEN;
            rec2.rec_header.packet_header.caplen    = live_ba->len;
            rec2.rec_header.packet_header.len       = live_ba->len;
            rec2.rec_header.packet_header.pkt_encap = g_cf.cd_t;
            ws_buffer_append(&buf2, live_ba->data, live_ba->len);
        } else {
            ws_buffer_free(&buf2);
            fdata->passed_dfilter = 0;
            continue;
        }

        epan_dissect_t fedt;
        epan_dissect_init(&fedt, g_cf.epan, true, false);
        epan_dissect_prime_with_dfilter(&fedt, dfcode);
        epan_dissect_run(&fedt, &rec2,
                         frame_tvb(fdata, &buf2),
                         fdata, NULL);
        fdata->passed_dfilter = dfilter_apply_edt(dfcode, &fedt) ? 1 : 0;
        epan_dissect_cleanup(&fedt);
        ws_buffer_free(&buf2);
    }

    /* Under the scan's lock: a live batch must not slip in front of the table replacement. */
    char *json = build_list_json_locked();
    pthread_mutex_unlock(&g_cf_mutex);

    /* Every panel of this interface: the filter decides what the live stream carries. */
    (void)fd;
    if (json) {
        ws_broadcast(json);
        g_free(json);
    }
}

/* Message dispatcher */

/* Minimal JSON key extraction — good enough for our protocol */
static char *json_get_str(const char *json, const char *key)
{
    char search[64];
    g_snprintf(search, sizeof(search), "\"%s\":", key);
    const char *p = strstr(json, search);
    if (!p) return NULL;
    p += strlen(search);
    while (*p == ' ') p++;
    if (*p != '"') return NULL;
    p++;
    GString *gs = g_string_new(NULL);
    while (*p && *p != '"') {
        if (*p == '\\' && *(p+1)) p++;
        g_string_append_c(gs, *p++);
    }
    return g_string_free(gs, FALSE);
}

static bool json_get_uint(const char *json, const char *key, uint32_t *out)
{
    char search[64];
    g_snprintf(search, sizeof(search), "\"%s\":", key);
    const char *p = strstr(json, search);
    if (!p) return false;
    p += strlen(search);
    while (*p == ' ') p++;
    char *end;
    long val = strtol(p, &end, 10);
    if (end == p) return false;
    *out = (uint32_t)val;
    return true;
}

/* cmd: stop  — halt the live capture, leaving captured packets intact */
/* so they can be browsed and saved. The dissection thread answers, to all. */
static void cmd_stop(int fd)
{
    if (g_capture_running) {
        g_capture_running = false;
        capture_wake();
        return;
    }
    char *msg = stopped_json(NULL);
    ws_send_text(fd, msg, strlen(msg));
    g_free(msg);
}

/* g_cf_mutex held: how many frames a save has, the bytes of their records */
static uint32_t save_size(uint64_t *size)
{
    GHashTableIter it;
    gpointer ba;
    *size = 0;
    if (!g_live_pkts)
        return 0;
    g_hash_table_iter_init(&it, g_live_pkts);
    while (g_hash_table_iter_next(&it, NULL, &ba))
        *size += 4 * sizeof(uint32_t) + ((GByteArray *) ba)->len;
    return g_hash_table_size(g_live_pkts);
}

/* cmd: save - what GET /save.pcap would send: saved{frames} or error. No
   file is written here, the gui server writes one the user named. */
static void cmd_save(int fd)
{
    char msg[64];
    uint64_t size;
    pthread_mutex_lock(&g_cf_mutex);
    uint32_t frames = save_size(&size);
    pthread_mutex_unlock(&g_cf_mutex);
    if (!frames) {
        send_error(fd, "No packets to save");
        return;
    }
    g_snprintf(msg, sizeof(msg), "{\"type\":\"saved\",\"frames\":%u}", frames);
    ws_send_text(fd, msg, strlen(msg));
}

static void dispatch_command(int fd, const char *json)
{
    char *cmd = json_get_str(json, "cmd");
    if (!cmd) {
        send_error(fd, "No cmd in the message");
        return;
    }

    if (strcmp(cmd, "select") == 0) {
        uint32_t frame = 0;
        if (json_get_uint(json, "frame", &frame))
            cmd_select(fd, frame);
        else
            send_error(fd, "Missing frame parameter");
    } else if (strcmp(cmd, "bytes") == 0) {
        uint32_t frame = 0;
        if (json_get_uint(json, "frame", &frame))
            cmd_bytes(fd, frame);
        else
            send_error(fd, "Missing frame parameter");
    } else if (strcmp(cmd, "filter") == 0) {
        char *expr = json_get_str(json, "expr");
        cmd_filter(fd, expr ? expr : "");
        g_free(expr);
    } else if (strcmp(cmd, "stop") == 0) {
        cmd_stop(fd);
    } else if (strcmp(cmd, "save") == 0) {
        cmd_save(fd);
    } else {
        send_error(fd, "Unknown command");
    }

    g_free(cmd);
}

/* HTTP request handler, of the saved pcap: the page is the gui server's */

static void http_404(int fd)
{
    const char *r404 = "HTTP/1.1 404 Not Found\r\n"
                       "Content-Length: 13\r\n\r\n"
                       "404 Not Found";
    send(fd, r404, strlen(r404), MSG_NOSIGNAL);
}

/* The frames held, a pcap of the original linktype, X-Frames of them. The
   lock is let go between two chunks, the capture may go on. */
#define SAVE_CHUNK (1 << 20)
static void http_save(int fd)
{
    struct { uint32_t magic; uint16_t vmaj, vmin;
             uint32_t zone, sigfigs, snaplen, network; }
        head = { PCAP_MAGIC, 2, 4, 0, 0, 262144, 0 };
    uint64_t size, sent = sizeof(head);
    uint32_t fn = 1, last, frames;
    char header[320];

    pthread_mutex_lock(&g_cf_mutex);
    frames = save_size(&size);
    last = g_frame_count;
    head.network = g_pcap_network;
    pthread_mutex_unlock(&g_cf_mutex);
    if (!frames) {
        KERR("WARNING client %d: http answer 404 to /save.pcap: no packet", fd);
        http_404(fd);
        return;
    }
    size += sizeof(head);
    g_snprintf(header, sizeof(header),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/vnd.tcpdump.pcap\r\n"
        "Content-Disposition: attachment; filename=\"capture.pcap\"\r\n"
        "Content-Length: %" PRIu64 "\r\n"
        "X-Frames: %u\r\n"
        "Connection: close\r\n\r\n", size, frames);
    if (!send_all(fd, header, strlen(header), "the download"))
        return;
    GByteArray *out = g_byte_array_new();
    g_byte_array_append(out, (const uint8_t *) &head, sizeof(head));
    while (out->len && send_all(fd, out->data, out->len, "the download")) {
        g_byte_array_set_size(out, 0);
        pthread_mutex_lock(&g_cf_mutex);
        for (; (fn <= last) && (out->len < SAVE_CHUNK); fn++) {
            GByteArray *ba = g_hash_table_lookup(g_live_pkts,
                                                 GUINT_TO_POINTER(fn));
            if (!ba)
                continue;
            frame_data *fd1 = frame_data_sequence_find(g_cf.provider.frames, fn);
            uint32_t rec[4] = { 0, 0, ba->len, ba->len };
            if (fd1) {
                rec[0] = (uint32_t) fd1->abs_ts.secs;
                rec[1] = (uint32_t) (fd1->abs_ts.nsecs / 1000);
                rec[3] = fd1->pkt_len ? fd1->pkt_len : ba->len;
            }
            g_byte_array_append(out, (const uint8_t *) rec, sizeof(rec));
            g_byte_array_append(out, ba->data, ba->len);
        }
        pthread_mutex_unlock(&g_cf_mutex);
        sent += out->len;
    }
    if ((fn > last) && (sent != size))
        KERR("WARNING client %d: the save has %" PRIu64 " of %"
             PRIu64 " bytes, the oldest packets left meanwhile", fd,
             sent, size);
    g_byte_array_free(out, TRUE);
}

static void handle_http(int fd, const char *request)
{
    if (strncmp(request, "GET ", 4) != 0) {
        int rl = (int) strcspn(request, "\r\n");
        KERR("WARNING client %d: http answer 405 to %.*s", fd,
             (rl < 60) ? rl : 60, request);
        const char *r405 =
            "HTTP/1.1 405 Method Not Allowed\r\n"
            "Content-Length: 0\r\n\r\n";
        send(fd, r405, strlen(r405), MSG_NOSIGNAL);
        return;
    }

    /* Extract path */
    const char *path_start = request + 4;
    const char *path_end   = strchr(path_start, ' ');
    if (!path_end) path_end = path_start + strlen(path_start);
    char path[256];
    int plen = (int)(path_end - path_start);
    if (plen >= (int)sizeof(path)) {
        KERR("WARNING client %d: http answer 404 to a path of %d chars, %d "
             "at most", fd, plen, (int)sizeof(path) - 1);
        http_404(fd);
        return;
    }
    memcpy(path, path_start, plen);
    path[plen] = '\0';

    /* Drop the query string: routes are exact strcmp and the download comes as save.pcap?t=<epoch>. */
    {
        char *q = strchr(path, '?');
        if (q) *q = '\0';
    }

    if (strcmp(path, "/save.pcap") == 0) {
        http_save(fd);
    } else {
        KERR("WARNING client %d: http answer 404 to %s", fd, path);
        http_404(fd);
    }
}

/* Per-client thread */

typedef struct { ws_client_t *cli; } client_thread_arg_t;

/* History for a (re)connecting client: the last REPLAY_MAX_ROWS rows passing
 * the filter, sent with replay:true (the client replaces its table), less
 * those of the batch about to leave. g_order and g_cf_mutex held.
 * Returns a string to free, or NULL. */
static char *build_list_json_locked(void)
{
    if (!g_cf.provider.frames || g_cf.count == 0)
        return NULL;

    /* Walk back to the first of the last REPLAY_MAX_ROWS rows that pass the filter. */
    uint32_t last = (g_batch_rows && (g_batch_gen == g_filter_gen)) ? g_batch_first - 1 : g_cf.count;
    uint32_t first = last, kept = 0;
    g_list_last = last;
    uint32_t oldest = (g_cf.count > KEEP_RAW) ? g_cf.count - KEEP_RAW + 1 : 1;
    for (uint32_t fn = last; fn >= oldest; fn--) {
        frame_data *fdata = frame_data_sequence_find(g_cf.provider.frames, fn);
        if (fdata && (!g_live_dfcode || fdata->passed_dfilter)) {
            first = fn;
            if (++kept >= REPLAY_MAX_ROWS)
                break;
        }
        if (fn == 1)
            break;
    }

    GString *gs = g_string_new("{\"type\":\"packet_list\",\"cols\":");
    json_titles(gs);
    g_string_append(gs, ",\"packets\":[");

    uint32_t count = 0;
    for (uint32_t fn = first; fn <= last; fn++) {
        frame_data *fdata = frame_data_sequence_find(g_cf.provider.frames, fn);
        if (!fdata) continue;
        if (g_live_dfcode && !fdata->passed_dfilter) continue;
        GByteArray *row_ba = g_live_pkts
            ? g_hash_table_lookup(g_live_pkts, GUINT_TO_POINTER(fn))
            : NULL;
        if (!row_ba)
            continue;
        if (count++)
            g_string_append_c(gs, ',');
        row_again(gs, fdata, row_ba);
    }

    /* total is what the server holds, never the rows of this message. */
    g_string_append_printf(gs,
        "],\"total\":%u,\"replay\":true,\"shown\":%u,\"from\":%u,\"filter\":",
        g_cf.count, count, first);
    json_text(gs, g_live_filter_expr ? g_live_filter_expr : "");
    g_string_append_c(gs, '}');

    return g_string_free(gs, FALSE);
}

static char *build_replay_json(void)
{
    char *json;
    pthread_mutex_lock(&g_cf_mutex);
    json = build_list_json_locked();
    pthread_mutex_unlock(&g_cf_mutex);
    return json;
}

/* Out of the broadcast first, so nothing can reach it while it is taken
   apart, then its tx thread stopped and joined, then freed. */
static void client_teardown(ws_client_t *c)
{
    pthread_mutex_lock(&g_clients_mutex);
    for (int i = 0; i < g_client_count; i++) {
        if (g_clients[i] == c) {
            g_clients[i] = g_clients[--g_client_count];
            break;
        }
    }
    pthread_mutex_unlock(&g_clients_mutex);

    pthread_mutex_lock(&c->tx_lock);
    c->tx_stop = true;
    pthread_cond_signal(&c->tx_cond);
    pthread_mutex_unlock(&c->tx_lock);
    pthread_join(c->tx_tid, NULL);

    close(c->fd);
    g_byte_array_free(c->tx, TRUE);
    pthread_mutex_destroy(&c->tx_lock);
    pthread_cond_destroy(&c->tx_cond);
    g_free(c);
}

/* The upgrade of a complete request header: 0, or -1 with a KERR. */
static int ws_upgrade(ws_client_t *c, const char *req)
{
    int fd = c->fd;
    const char *key_hdr = strstr(req, "Sec-WebSocket-Key: ");
    if (!key_hdr) {
        KERR("WARNING client %d: a websocket upgrade with no "
             "Sec-WebSocket-Key, closed", fd);
        return -1;
    }
    key_hdr += 19;
    char key[64] = {0};
    const char *eol = strpbrk(key_hdr, "\r\n");
    int klen = eol ? (int)(eol - key_hdr) : (int)strlen(key_hdr);
    if (klen >= (int)sizeof(key)) {
        KERR("WARNING client %d: a Sec-WebSocket-Key of %d chars, %d at "
             "most, closed", fd, klen, (int)sizeof(key) - 1);
        return -1;
    }
    memcpy(key, key_hdr, klen);
    while (klen > 0 && (key[klen-1] == ' ' || key[klen-1] == '\t'))
        key[--klen] = '\0';

    char accept[64];
    ws_accept_key(key, accept);

    char resp[512];
    g_snprintf(resp, sizeof(resp),
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: %s\r\n\r\n",
        accept);
    send(fd, resp, strlen(resp), MSG_NOSIGNAL);

    /* History built, queued and client made visible in one go: no live batch may overtake the replay. */
    pthread_mutex_lock(&g_order);
    char *hist = build_replay_json();
    pthread_mutex_lock(&g_clients_mutex);
    if (hist)
        ws_enqueue(c, hist, strlen(hist), 0, false);
    if (g_link_known) {
        char link[64];
        g_snprintf(link, sizeof(link),
                   "{\"type\":\"link\",\"linktype\":%u}",
                   g_pcap_network);
        ws_enqueue(c, link, strlen(link), 0, false);
    }
    /* a page loaded again, in a tab of its own: the capture is over */
    if (!g_capture_running) {
        char *msg = stopped_json(NULL);
        ws_enqueue(c, msg, strlen(msg), 0, false);
        g_free(msg);
    }
    c->handshake_done = true;
    pthread_mutex_unlock(&g_clients_mutex);
    pthread_mutex_unlock(&g_order);
    g_free(hist);
    return 0;
}

static void *client_thread(void *arg_v)
{
    client_thread_arg_t *arg = (client_thread_arg_t *)arg_v;
    ws_client_t *c = arg->cli;
    int fd  = c->fd;
    g_free(arg);

    uint8_t rx[RX_BUFSIZE];
    char    text[RX_BUFSIZE];
    int     rx_len = 0;
    bool    ws_mode = false;

    while (1) {
        if (rx_len >= (int)sizeof(rx) - 1) {
            KERR("WARNING client %d: %d bytes and no %s, closed", fd, rx_len,
                 ws_mode ? "whole frame" : "end of the request header");
            break;
        }
        int n = recv(fd, rx + rx_len, sizeof(rx) - rx_len - 1, 0);
        if (n <= 0) {
            if ((n < 0) && ((errno == EAGAIN) || (errno == EWOULDBLOCK)))
                KERR("WARNING client %d: %d bytes and no end of the request "
                     "header in %d s, closed", fd, rx_len, RX_HEADER_SEC);
            else if (rx_len)
                KERR("WARNING client %d: gone after %d bytes of a %s not "
                     "complete", fd, rx_len,
                     ws_mode ? "frame" : "request header");
            break;
        }
        rx_len += n;
        rx[rx_len] = '\0';

        if (!ws_mode) {
            if (!strstr((char *)rx, "\r\n\r\n") && !strstr((char *)rx, "\n\n"))
                continue;
            if (strcasestr((char *)rx, "Upgrade: websocket")) {
                if (ws_upgrade(c, (char *)rx))
                    break;
                /* a websocket may stay silent */
                struct timeval tv0 = { 0, 0 };
                setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv0, sizeof(tv0));
                ws_mode = true;
                rx_len = 0;
                continue;
            }
            handle_http(fd, (char *)rx);
            break;
        }

        /* WebSocket frame processing */
        int consumed = 0;
        while (consumed < rx_len) {
            uint8_t *frame = rx + consumed;
            uint8_t opcode = frame[0] & 0x0F;
            uint64_t plen = 0;
            int frame_len = ws_decode_frame(frame, rx_len - consumed, text,
                                            &plen);
            if (frame_len == -2) {
                KERR("WARNING client %d: a frame of %llu bytes, over the %d "
                     "bytes rx holds with its header, closed", fd,
                     (unsigned long long)plen, RX_BUFSIZE - 1);
                goto disconnect;
            }
            if (frame_len < 0)
                break;
            consumed += frame_len;

            if (opcode == 0x08)
                goto disconnect;
            if (opcode == 0x09)
                ws_pong(c, text, plen);
            else if (opcode == 0x01 || opcode == 0x02)
                dispatch_command(fd, text);
        }

        /* Shift remaining data */
        if (consumed > 0 && consumed < rx_len) {
            memmove(rx, rx + consumed, rx_len - consumed);
            rx_len -= consumed;
        } else if (consumed >= rx_len) {
            rx_len = 0;
        }
    }

disconnect:
    client_teardown(c);
    return NULL;
}

/* epan plumbing */

static const nstime_t *provider_get_frame_ts(struct packet_provider_data *prov,
                                             uint32_t frame_num)
{
    const frame_data *fd = NULL;

    if (prov->ref && prov->ref->num == frame_num)
        fd = prov->ref;
    else if (prov->prev_dis && prov->prev_dis->num == frame_num)
        fd = prov->prev_dis;
    else if (prov->frames)
        fd = frame_data_sequence_find(prov->frames, frame_num);
    return (fd && fd->has_ts) ? &fd->abs_ts : NULL;
}

/* main */

static void sighandler(int sig)
{
    (void)sig;
    if (g_server_fd >= 0) close(g_server_fd);
    if (g_sock_path) unlink(g_sock_path);
    exit(0);
}

#ifdef __GLIBC__
#include <execinfo.h>
#endif

static void sigsegv_handler(int sig)
{
    KERR("ERROR SIGSEGV (signal %d), backtrace in the log of this capture", sig);
    fprintf(stderr, "\n=== SIGSEGV (signal %d) ===\n", sig);
#ifdef __GLIBC__
    void *bt[32];
    backtrace_symbols_fd(bt, backtrace(bt, 32), STDERR_FILENO);
#endif
    fprintf(stderr, "===========================\n");
    fflush(stderr);
    _exit(1);
}

static void print_usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s -f SOCK_PATH SNF_PATH\n"
        "\n"
        "  -f SOCK_PATH  Unix socket to create (cloonix_gui_server connects here)\n"
        "  SNF_PATH      the capture, served on SNF_PATH_pcap_sock\n",
        prog);
}

int main(int argc, char *argv[])
{
    const char *sock_path = NULL;

    /* Parse args */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0 && i+1 < argc) {
            sock_path = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (argv[i][0] != '-') {
            g_start_file = argv[i];
        }
    }

    if (!sock_path) {
        KERR("ERROR -f SOCK_PATH is required");
        print_usage(argv[0]);
        return 1;
    }
    g_sock_path = sock_path;

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT,  sighandler);
    signal(SIGTERM, sighandler);
    signal(SIGSEGV, sigsegv_handler);

    /* Init wireshark core */
    openlog("webshark", LOG_PID | LOG_NDELAY, LOG_USER);


    if (!epan_init()) {
        KERR("ERROR epan_init failed");
        return 1;
    }

    column_register_fields();
    build_column_format_array(&g_cf.cinfo);
    g_epan_ready = true;

    static const struct packet_provider_funcs provider_funcs = {
        provider_get_frame_ts
    };

    g_cf.epan = epan_new(&g_cf.provider, &provider_funcs);

    /* Start live capture */
    if (g_start_file) {
        g_cf.provider.frames = new_frame_data_sequence();
        fprintf(stdout, "webshark: starting live capture from %s\n", g_start_file);
        fflush(stdout);
        start_live_capture(g_start_file);
    }

    /* Unix domain socket server */
    g_server_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (g_server_fd < 0) {
        KERR("ERROR socket: %s", strerror(errno));
        return 1;
    }

    unlink(sock_path);

    struct sockaddr_un addr_un = {0};
    addr_un.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr_un.sun_path)) {
        KERR("ERROR Socket path too long: %s", sock_path);
        return 1;
    }
    strncpy(addr_un.sun_path, sock_path, sizeof(addr_un.sun_path) - 1);

    if (bind(g_server_fd, (struct sockaddr *)&addr_un, sizeof(addr_un)) < 0) {
        KERR("ERROR bind %s: %s", sock_path, strerror(errno));
        return 1;
    }
    if (listen(g_server_fd, 8) < 0) {
        KERR("ERROR listen %s: %s", sock_path, strerror(errno));
        return 1;
    }

    fprintf(stdout, "webshark listening on unix:%s [build %s %s]\n",
            sock_path, __DATE__, __TIME__);
    fflush(stdout);

    /* Accept loop */
    while (1) {
        int cfd = accept(g_server_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            /* out of descriptors or memory: wait, the listener must live */
            if ((errno == EMFILE) || (errno == ENFILE) ||
                (errno == ENOBUFS) || (errno == ENOMEM)) {
                KERR("WARNING accept: %s, retrying", strerror(errno));
                usleep(100000);
                continue;
            }
            KERR("ERROR accept: %s, webshark stops", strerror(errno));
            break;
        }

        pthread_mutex_lock(&g_clients_mutex);
        if (g_client_count >= MAX_CLIENTS) {
            pthread_mutex_unlock(&g_clients_mutex);
            KERR("WARNING %d clients, the most: a new one refused, 503",
                 MAX_CLIENTS);
            const char *busy = "HTTP/1.1 503 Service Unavailable\r\n"
                               "Content-Length: 0\r\n\r\n";
            send(cfd, busy, strlen(busy), MSG_NOSIGNAL);
            close(cfd);
            continue;
        }

        /* A send blocking longer than this returns to the tx thread, which keeps the bytes. */
        struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        struct timeval th = { .tv_sec = RX_HEADER_SEC, .tv_usec = 0 };
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &th, sizeof(th));

        ws_client_t *c = g_new0(ws_client_t, 1);
        c->fd = cfd;
        c->tx = g_byte_array_new();
        pthread_mutex_init(&c->tx_lock, NULL);
        pthread_cond_init(&c->tx_cond, NULL);
        g_clients[g_client_count++] = c;
        pthread_mutex_unlock(&g_clients_mutex);

        if (pthread_create(&c->tx_tid, NULL, tx_thread, c)) {
            /* Without it nothing would ever leave, and the join at teardown
               would be given a thread id that was never a thread. */
            KERR("ERROR no tx thread for client %d, dropping it",
                    cfd);
            pthread_mutex_lock(&g_clients_mutex);
            for (int i = 0; i < g_client_count; i++)
                if (g_clients[i] == c) {
                    g_clients[i] = g_clients[--g_client_count];
                    break;
                }
            pthread_mutex_unlock(&g_clients_mutex);
            close(cfd);
            g_byte_array_free(c->tx, TRUE);
            pthread_mutex_destroy(&c->tx_lock);
            pthread_cond_destroy(&c->tx_cond);
            g_free(c);
            continue;
        }

        client_thread_arg_t *arg = g_new(client_thread_arg_t, 1);
        arg->cli = c;

        pthread_t tid;
        if (pthread_create(&tid, NULL, client_thread, arg)) {
            KERR("ERROR no thread for client %d, dropping it", cfd);
            g_free(arg);
            client_teardown(c);
            continue;
        }
        pthread_detach(tid);
    }

    return 0;
}
