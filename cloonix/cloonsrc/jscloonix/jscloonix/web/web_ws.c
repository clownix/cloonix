/* web_ws.c — WebSocket primitives, client registries and broadcast.
 * Part of the GUI server single translation unit; see web_common.h. */

#include "web_common.h"

int  g_srv_fd = -1;

static const char *http_reason(int code)
{
    switch(code)
      {
      case 200: return "OK";
      case 304: return "Not Modified";
      case 400: return "Bad Request";
      case 401: return "Unauthorized";
      case 403: return "Forbidden";
      case 404: return "Not Found";
      case 409: return "Conflict";
      case 431: return "Request Header Fields Too Large";
      case 500: return "Internal Server Error";
      case 502: return "Bad Gateway";
      case 503: return "Service Unavailable";
      default:  return "Error";
      }
}

/* Which of two fds is readable, closed or broken: bit 1 a, bit 2 b; -1
   when poll fails. No select: its 1024 descriptors are a bound. */
static int poll_two(int a, int b)
{
    struct pollfd p[2] = {{a, POLLIN, 0}, {b, POLLIN, 0}};
    int rc;
    do
        rc = poll(p, 2, -1);
    while ((rc < 0) && (errno == EINTR));
    if (rc <= 0)
        return -1;
    return ((p[0].revents & (POLLIN | POLLHUP | POLLERR)) ? 1 : 0) |
           ((p[1].revents & (POLLIN | POLLHUP | POLLERR)) ? 2 : 0);
}

/* The head of every answer: what it holds is of its type, not guessed, and
   no other site shows it in a frame or takes it as its script or image.
   more: lines of its own, HDR_LAST for an answer kept by nobody. */
#define HDR_LAST "Cache-Control: no-store\r\nConnection: close\r\n"
static int http_head(int fd, int code, const char *type, long long size,
                     const char *more)
{
    char hdr[1024];
    int len = snprintf(hdr, sizeof(hdr),
                       "HTTP/1.1 %d %s\r\n"
                       "Content-Type: %s\r\n"
                       "Content-Length: %lld\r\n"
                       "X-Content-Type-Options: nosniff\r\n"
                       "X-Frame-Options: SAMEORIGIN\r\n"
                       "Cross-Origin-Resource-Policy: same-origin\r\n"
                       "Referrer-Policy: same-origin\r\n"
                       "%s\r\n",
                       code, http_reason(code), type, size, more);
    return util_write_all(fd, hdr, len);
}

/* a client gone before its answer is no fault */
void http_send(int fd, int code, const char *type, const char *body)
{
    int len = (int) strlen(body);
    if (!http_head(fd, code, type, len, HDR_LAST))
        (void) util_write_all(fd, body, len);
}

void http_ok(int fd, const char *body)
{
    http_send(fd, 200, "text/plain", body);
}

void http_fail(int fd, int code, const char *ctx, const char *body)
{
    if (!body)
        body = "";
    http_send(fd, code, "text/plain", body);
    /* A NULL ctx means the caller has already said it, with more detail than
       is available here. */
    if (ctx)
        KERR("WARNING http answer %d to %s: %s", code, ctx,
             body[0] ? body : http_reason(code));
}
char g_www_dir[512];
char g_snf_dir[512];
char g_webshark_bin[512];

/* The canvas state of topo_web.c: topology, layout, vm states, pending
   lans, images. The main loop changes it and broadcasts under this lock, a
   new browser gets its snapshot under it: none is stale, none torn. Taken
   before the lock of a set, itself before the lock of a client. */
static pthread_mutex_t g_canvas_mtx = PTHREAD_MUTEX_INITIALIZER;

/* A frame waiting for its push browser. */
typedef struct t_ws_out {
    struct t_ws_out *next;
    int              len;
    uint8_t          data[];
} t_ws_out;

/* A browser on /topo or /images: any thread queues its frames, its own
   writer writes them, so no caller waits on its socket. */
typedef struct {
    int             fd;
    pthread_mutex_t mtx;
    pthread_cond_t  cond;
    t_ws_out       *head, *tail;
    long            queued;      /* bytes, WS_QUEUE_MAX at most */
    int             stop;
    pthread_t       thr;
} t_ws_client;

/* A set of websockets one broadcast reaches: /topo, /images. */
typedef struct {
    const char     *what;
    t_ws_client    *cli[MAX_PUSH_WS];
    int             n;
    pthread_mutex_t mtx;
} t_ws_set;

static t_ws_set g_topo_ws   = { "topo",   {0}, 0, PTHREAD_MUTEX_INITIALIZER };
static t_ws_set g_images_ws = { "images", {0}, 0, PTHREAD_MUTEX_INITIALIZER };

/* A frame whole, or -1 and the socket shut: its reader then ends it. EPIPE
   and ECONNRESET are a browser gone, which its reader sees too. */
static int ws_write_iov(int fd, struct iovec *v, int nb)
{
    ssize_t n;
    while (nb > 0) {
        n = writev(fd, v, nb);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if ((errno == EAGAIN) || (errno == EWOULDBLOCK))
                KERR("WARNING websocket fd %d: nothing taken in %d s, closed",
                     fd, WS_SEND_S);
            else if ((errno != EPIPE) && (errno != ECONNRESET))
                KERR("WARNING websocket fd %d: %s, closed", fd,
                     strerror(errno));
            shutdown(fd, SHUT_RDWR);
            return -1;
        }
        while ((nb > 0) && ((size_t) n >= v->iov_len)) {
            n -= v->iov_len;
            v++;
            nb--;
        }
        if (nb > 0) {
            v->iov_base = (char *) v->iov_base + n;
            v->iov_len -= n;
        }
    }
    return 0;
}

/* Under the lock of its set, the client cannot be freed. */
static void client_queue(t_ws_client *c, const uint8_t *hdr, int hlen,
                         const char *msg, int len)
{
    t_ws_out *o = NULL;
    int n = hlen + (((msg) && (len > 0)) ? len : 0);
    pthread_mutex_lock(&c->mtx);
    if (c->stop)
        ;
    else if (c->queued + n > WS_QUEUE_MAX)
        KERR("WARNING websocket fd %d: %ld bytes waiting for it, %d at most, "
             "closed", c->fd, c->queued, WS_QUEUE_MAX);
    else if (!(o = malloc(sizeof(t_ws_out) + n)))
        KERR("ERROR websocket fd %d: no memory for a frame of %d bytes, "
             "closed", c->fd, n);
    else {
        o->next = NULL;
        o->len = n;
        memcpy(o->data, hdr, hlen);
        if (n > hlen)
            memcpy(o->data + hlen, msg, len);
        if (c->tail)
            c->tail->next = o;
        else
            c->head = o;
        c->tail = o;
        c->queued += n;
    }
    if ((!o) && (!c->stop)) {
        c->stop = 1;
        shutdown(c->fd, SHUT_RDWR);
    }
    pthread_cond_signal(&c->cond);
    pthread_mutex_unlock(&c->mtx);
}

static void *client_writer(void *arg)
{
    t_ws_client *c = arg;
    t_ws_out *o;
    struct iovec v;
    int ko;
    pthread_mutex_lock(&c->mtx);
    while (!c->stop) {
        if (!c->head) {
            pthread_cond_wait(&c->cond, &c->mtx);
            continue;
        }
        o = c->head;
        c->head = o->next;
        if (!c->head)
            c->tail = NULL;
        c->queued -= o->len;
        pthread_mutex_unlock(&c->mtx);
        v.iov_base = o->data;
        v.iov_len = o->len;
        ko = ws_write_iov(c->fd, &v, 1);
        free(o);
        pthread_mutex_lock(&c->mtx);
        if (ko)
            c->stop = 1;
    }
    while ((o = c->head)) {
        c->head = o->next;
        c->queued -= o->len;
        free(o);
    }
    if (c->queued)
        KERR("ERROR websocket fd %d: %ld bytes counted in its empty queue",
             c->fd, c->queued);
    c->tail = NULL;
    c->queued = 0;
    pthread_mutex_unlock(&c->mtx);
    return NULL;
}

static void client_free(t_ws_client *c)
{
    pthread_cond_destroy(&c->cond);
    pthread_mutex_destroy(&c->mtx);
    free(c);
}

/* NULL past the bound or with no writer, the caller closes the socket */
static t_ws_client *ws_set_add(t_ws_set *set, int fd)
{
    t_ws_client *c = calloc(1, sizeof(t_ws_client));
    int full;
    if (!c) {
        KERR("ERROR %s websocket fd %d: no memory, closed", set->what, fd);
        return NULL;
    }
    c->fd = fd;
    pthread_mutex_init(&c->mtx, NULL);
    pthread_cond_init(&c->cond, NULL);
    pthread_mutex_lock(&set->mtx);
    for (int i = 0; i < set->n; i++)
        if (set->cli[i]->fd == fd)
            KERR("ERROR %s websocket fd %d: a client left in the set has it",
                 set->what, fd);
    full = (set->n >= MAX_PUSH_WS);
    if ((!full) && (pthread_create(&c->thr, NULL, client_writer, c))) {
        pthread_mutex_unlock(&set->mtx);
        KERR("ERROR %s websocket fd %d: no writer thread, closed",
             set->what, fd);
        client_free(c);
        return NULL;
    }
    if (!full)
        set->cli[set->n++] = c;
    pthread_mutex_unlock(&set->mtx);
    if (full) {
        KERR("WARNING %s websocket: %d clients, the most, a new one closed",
             set->what, MAX_PUSH_WS);
        client_free(c);
        return NULL;
    }
    return c;
}

/* Out of the set, then its writer ended: the socket, still open, is the
   caller's to close, so its number is reused by no frame. */
static void ws_set_del(t_ws_set *set, t_ws_client *c)
{
    int i;
    pthread_mutex_lock(&set->mtx);
    for (i = 0; (i < set->n) && (set->cli[i] != c); i++);
    if (i < set->n)
        set->cli[i] = set->cli[--set->n];
    else
        KERR("ERROR %s websocket fd %d: its client is not in the set",
             set->what, c->fd);
    pthread_mutex_unlock(&set->mtx);
    pthread_mutex_lock(&c->mtx);
    c->stop = 1;
    pthread_cond_signal(&c->cond);
    pthread_mutex_unlock(&c->mtx);
    shutdown(c->fd, SHUT_RDWR);
    pthread_join(c->thr, NULL);
    client_free(c);
}

/* op: 1 a text, 2 bytes */
static int ws_hdr(uint8_t hdr[10], int op, int len)
{
    hdr[0] = 0x80 | op;
    if (len < 126) {
        hdr[1] = (uint8_t)len;
        return 2;
    }
    if (len < 65536) {
        hdr[1] = 126;
        hdr[2] = (uint8_t)(len >> 8);
        hdr[3] = (uint8_t)(len & 0xFF);
        return 4;
    }
    hdr[1] = 127;
    for (int i = 0; i < 8; i++)
        hdr[2+i] = (uint8_t)(((uint64_t)len >> (56 - 8*i)) & 0xFF);
    return 10;
}

/* queued for each browser of the set: the caller never waits */
static int ws_set_send(t_ws_set *set, const char *msg, int len)
{
    uint8_t hdr[10];
    int n, hlen = ws_hdr(hdr, 1, len);
    pthread_mutex_lock(&set->mtx);
    n = set->n;
    for (int i = 0; i < n; i++)
        client_queue(set->cli[i], hdr, hlen, msg, len);
    pthread_mutex_unlock(&set->mtx);
    return n;
}

/* the test point bytes:<type of the message>, all its browsers together; in
   the loop */
static int broadcast(t_ws_set *set, const char *json, int len)
{
    char type[24];
    int n = ws_set_send(set, json, len);
    if (n) {
        json += strlen("{\"type\":\"");
        snprintf(type, sizeof(type), "%.*s", (int) strcspn(json, "\""), json);
        point_note("bytes", type, (uint64_t) len * n);
    }
    return n;
}

/* how many browsers heard it */
int ws_broadcast_topo_json(const char *json, int len)
{
    return broadcast(&g_topo_ws, json, len);
}

void ws_broadcast_images_json(const char *json, int len)
{
    (void) broadcast(&g_images_ws, json, len);
}

/* 1: fd is a push browser, its frame queued */
static int push_queue(int fd, const uint8_t *hdr, int hlen,
                      const char *msg, int len)
{
    t_ws_set *sets[2] = { &g_topo_ws, &g_images_ws };
    for (int s = 0; s < 2; s++) {
        pthread_mutex_lock(&sets[s]->mtx);
        for (int i = 0; i < sets[s]->n; i++) {
            if (sets[s]->cli[i]->fd == fd) {
                client_queue(sets[s]->cli[i], hdr, hlen, msg, len);
                pthread_mutex_unlock(&sets[s]->mtx);
                return 1;
            }
        }
        pthread_mutex_unlock(&sets[s]->mtx);
    }
    return 0;
}

/* The other websockets: a lock per socket (striped by number) for the
   threads that share one, /rec, so a socket taking nothing holds only its
   own writers. */
#define WS_FD_LOCKS 1024
static pthread_mutex_t g_fd_mtx[WS_FD_LOCKS] =
    { [0 ... WS_FD_LOCKS - 1] = PTHREAD_MUTEX_INITIALIZER };

/* A send taking nothing for WS_SEND_S returns. */
static void ws_bound(int fd)
{
    struct timeval tv = { WS_SEND_S, 0 };
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)))
        KERR("WARNING websocket fd %d: SO_SNDTIMEO: %s", fd, strerror(errno));
}

void ws_write_frame(int fd, const uint8_t *hdr, int hlen,
                    const char *msg, int len)
{
    struct iovec iov[2];
    int nb = 1;
    if (push_queue(fd, hdr, hlen, msg, len))
        return;
    iov[0].iov_base = (void *) hdr;
    iov[0].iov_len  = hlen;
    if ((msg) && (len > 0)) {
        iov[1].iov_base = (void *) msg;
        iov[1].iov_len  = len;
        nb = 2;
    }
    pthread_mutex_lock(&g_fd_mtx[fd % WS_FD_LOCKS]);
    (void) ws_write_iov(fd, iov, nb);
    pthread_mutex_unlock(&g_fd_mtx[fd % WS_FD_LOCKS]);
}

void ws_send_text(int fd, const char *msg, int len)
{
    uint8_t hdr[10];
    ws_write_frame(fd, hdr, ws_hdr(hdr, 1, len), msg, len);
}

/* The pong of a ping, its payload echoed, 125 bytes at most. */
static void ws_pong(int fd, const uint8_t *payload, uint64_t plen)
{
    uint8_t hdr[2] = { 0x8A, (uint8_t) ((plen < 125) ? plen : 125) };
    ws_write_frame(fd, hdr, 2, (const char *) payload, hdr[1]);
}

/* n bytes, or -1: a frame may come in pieces. */
static int read_full(int fd, void *buf, size_t n)
{
    size_t got = 0;
    ssize_t r;
    while (got < n) {
        r = read(fd, (char *) buf + got, n - got);
        if ((r < 0) && (errno == EINTR))
            continue;
        if (r <= 0)
            return -1;
        got += r;
    }
    return 0;
}

static int is_upgrade(const char *hdr)
{
    return (strcasestr(hdr, "Upgrade: websocket") != NULL);
}

/* A protocol nobody asked for in the answer, and chrome refuses it. */
static int ws_handshake(int fd, const char *full_hdr)
{
    const char *proto = strcasestr(full_hdr, "Sec-WebSocket-Protocol:") ?
                        "Sec-WebSocket-Protocol: binary\r\n" : "";
    char ws_key[128]={0};
    const char *kp=strcasestr(full_hdr,"Sec-WebSocket-Key:");
    if(!kp)return -1;
    kp+=18;while(*kp==' ')kp++;
    int ki=0;while(*kp&&*kp!='\r'&&*kp!='\n'&&ki<127)ws_key[ki++]=*kp++;
    while(ki>0&&(ws_key[ki-1]==' '||ws_key[ki-1]=='\t'))ws_key[--ki]=0;
    char combined[256], accept[64];
    uint8_t sha_out[20];
    SHA_CTX sha;
    snprintf(combined,sizeof(combined),"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",ws_key);
    /* not SHA1(), which reads the openssl.cnf of the host */
    SHA1_Init(&sha);
    SHA1_Update(&sha, combined, strlen(combined));
    SHA1_Final(sha_out, &sha);
    EVP_EncodeBlock((uint8_t *) accept, sha_out, sizeof(sha_out));
    char resp[512];
    int rlen=snprintf(resp,sizeof(resp),
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Accept: %s\r\n%s\r\n",accept,proto);
    return write(fd,resp,rlen)==rlen?0:-1;
}
static int ws_write(int fd, const void *data, size_t len)
{
    uint8_t hdr[10];
    struct iovec v[2] = {{hdr, ws_hdr(hdr, 2, (int) len)},
                         {(void *) data, len}};
    return ws_write_iov(fd, v, 2);
}
static int ws_read_frame(int fd, uint8_t **buf_out, uint64_t *plen_out)
{
    uint8_t hdr[10], mask[4] = {0};
    uint64_t plen;
    int opcode, masked;
    *buf_out = NULL;
    *plen_out = 0;
    if (read_full(fd, hdr, 2))
        return -1;
    opcode = hdr[0] & 0x0f;
    masked = (hdr[1] & 0x80) != 0;
    plen = hdr[1] & 0x7f;
    if (plen == 126) {
        if (read_full(fd, hdr + 2, 2))
            return -1;
        plen = ((uint64_t) hdr[2] << 8) | hdr[3];
    } else if (plen == 127) {
        if (read_full(fd, hdr + 2, 8))
            return -1;
        plen = 0;
        for (int i = 0; i < 8; i++)
            plen = (plen << 8) | hdr[2 + i];
    }
    if (plen > WS_RX_MAX) {
        KERR("WARNING websocket fd %d: a frame of %llu bytes, %d at most, "
             "closed", fd, (unsigned long long) plen, WS_RX_MAX);
        return -1;
    }
    if (masked && read_full(fd, mask, 4))
        return -1;
    *plen_out = plen;
    if (plen == 0)
        return opcode;
    *buf_out = malloc(plen + 1);
    if (!*buf_out) {
        KERR("ERROR websocket fd %d: no memory for a frame of %llu bytes",
             fd, (unsigned long long) plen);
        return -1;
    }
    if (read_full(fd, *buf_out, plen)) {
        free(*buf_out);
        *buf_out = NULL;
        return -1;
    }
    if (masked)
        for (uint64_t i = 0; i < plen; i++)
            (*buf_out)[i] ^= mask[i % 4];
    (*buf_out)[plen] = 0;
    return opcode;
}

