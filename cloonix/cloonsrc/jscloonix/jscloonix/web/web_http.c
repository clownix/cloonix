/* web_http.c — WebSocket upgrade handlers, connection dispatcher and the
 * HTTP accept loop. Part of the GUI server TU; see web_common.h. */

#include "web_common.h"

/* A push socket: handshake, snapshot, then pings answered until close; its
   frames are queued, its writer thread writes them. Past the bound of its
   set, a close frame. */
static void serve_push_ws(int fd, const char *full_hdr, t_ws_set *set,
                          void (*snapshot)(int))
{
    t_ws_client *c;
    if (ws_handshake(fd, full_hdr))
      {
      KERR("ERROR http: websocket upgrade refused: %s", strerror(errno));
      return;
      }
    ws_bound(fd);
    pthread_mutex_lock(&g_canvas_mtx);
    c = ws_set_add(set, fd);
    if (!c)
      {
      uint8_t bye[2] = {0x88, 0};
      pthread_mutex_unlock(&g_canvas_mtx);
      ws_write_frame(fd, bye, 2, NULL, 0);
      return;
      }
    snapshot(fd);
    pthread_mutex_unlock(&g_canvas_mtx);
    while (1) {
        uint8_t *payload = NULL; uint64_t plen = 0;
        int op = ws_read_frame(fd, &payload, &plen);
        if (op == 9)
            ws_pong(fd, payload, plen);
        free(payload);
        if (op < 0 || op == 8) break;
    }
    ws_set_del(set, c);
}

/* A receive returns after ms, 0 lifts it. */
static void rcv_deadline(int fd, int ms)
{
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)))
        KERR("WARNING http fd %d: SO_RCVTIMEO: %s", fd, strerror(errno));
}

/* A read of fd within secs from t0, a slow drip included: -1 with EAGAIN
   once the time is out. */
static ssize_t read_by(int fd, char *buf, size_t len,
                       const struct timespec *t0, int secs)
{
    struct timespec t;
    long long left;
    clock_gettime(CLOCK_MONOTONIC, &t);
    left = secs * 1000LL - ((t.tv_sec - t0->tv_sec) * 1000LL +
                                  (t.tv_nsec - t0->tv_nsec) / 1000000);
    if (left <= 0) {
        errno = EAGAIN;
        return -1;
    }
    rcv_deadline(fd, (int) left);
    return read(fd, buf, len);
}

/* A websocket, a POST, carry their Origin: this host. A GET of another site
   has none, its Sec-Fetch-Site says it: a link followed to a page is taken,
   nothing under /ctl/, and nowhere a frame, an image or a script. */
static int sender_is_ours(const char *hdr, const char *path)
{
    char origin[512], host[512], site[32], dest[32], *p;

    if (hdr_value(hdr, "Origin:", origin, sizeof(origin))) {
        p = strstr(origin, "://");      /* none in the null of a sandbox */
        return ((p) && (hdr_value(hdr, "Host:", host, sizeof(host))) &&
                (!strcmp(p + 3, host)));
    }
    if ((!hdr_value(hdr, "Sec-Fetch-Site:", site, sizeof(site))) ||
        (!strcmp(site, "same-origin")) || (!strcmp(site, "none")))
        return 1;                       /* ours, typed, or not a browser */
    return ((strncmp(path, "/ctl/", 5)) &&
            (hdr_value(hdr, "Sec-Fetch-Dest:", dest, sizeof(dest))) &&
            (!strcmp(dest, "document")));
}

/* The body of a POST: Content-Length bytes, size-2 at most, what came with
   the header first. A longer body is not read; one cut short is used as is. */
static void read_body(int fd, const char *hdr, const char *left, int nleft,
                      char *body, int size, const char *path)
{
    int blen = 0, content_len = 0;
    char cl[16];
    body[0] = 0;
    if (hdr_value(hdr, "Content-Length:", cl, sizeof(cl)))
        content_len = atoi(cl);
    if (content_len <= 0)
        return;
    if (content_len >= size - 1) {
        KERR("WARNING http %s: a body of %d bytes, %d at most, not read",
             path, content_len, size - 2);
        return;
    }
    if (nleft > 0) {
        blen = (nleft < content_len) ? nleft : content_len;
        memcpy(body, left, blen);
    }
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while (blen < content_len) {
        ssize_t n = read_by(fd, body + blen, content_len - blen, &t0,
                            HDR_WAIT_S);
        if (n <= 0) {
            KERR("WARNING http %s: the body ended at %d of its %d bytes: %s",
                 path, blen, content_len, (n == 0) ? "the peer left" :
                 ((errno == EAGAIN) || (errno == EWOULDBLOCK)) ?
                 "nothing more in time" : strerror(errno));
            break;
        }
        blen += (int)n;
    }
    rcv_deadline(fd, 0);
    body[blen] = 0;
}

/* a GET with no body, whose peer does not close after it */
static int may_go_on(const char *method, const char *proto, const char *hdr)
{
    char v[64];
    return ((!strcmp(method, "GET")) && (!strcmp(proto, "HTTP/1.1")) &&
            (!hdr_value(hdr, "Content-Length:", v, sizeof(v))) &&
            (!hdr_value(hdr, "Transfer-Encoding:", v, sizeof(v))) &&
            ((!hdr_value(hdr, "Connection:", v, sizeof(v))) ||
             (!strcasestr(v, "close"))));
}

/* One request, its header come within secs: 1 when another may follow, the
   files of the canvas only. */
static int one_request(int fd, int secs)
{
    int keep = 0;
    char hdr[MAX_HDR + 1];
    int  hlen = 0;
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while (hlen < MAX_HDR) {
        ssize_t n = read_by(fd, hdr + hlen, MAX_HDR - hlen, &t0, secs);
        if (n <= 0) {
            /* opened and left unused: what a browser does ahead of time */
            if ((hlen > 0) && (n < 0))
                KERR("WARNING http: %d bytes of a request header and no end "
                     "in %d s, closed", hlen, secs);
            else if (hlen > 0)
                KERR("WARNING http: the peer left after %d bytes of a request "
                     "header with no end", hlen);
            return 0;
        }
        hlen += (int)n;
        hdr[hlen] = '\0';
        if (strstr(hdr, "\r\n\r\n") || strstr(hdr, "\n\n"))
            break;
    }
    rcv_deadline(fd, 0);

    int hdr_end = 0;
    char *hdr_end_ptr = strstr(hdr, "\r\n\r\n");
    if (hdr_end_ptr) hdr_end = (int)(hdr_end_ptr - hdr) + 4;
    else { hdr_end_ptr = strstr(hdr, "\n\n"); if (hdr_end_ptr) hdr_end = (int)(hdr_end_ptr - hdr) + 2; }
    if (!hdr_end) {
        KERR("WARNING http answer 431 to a request header with no end in its "
             "first %d bytes", MAX_HDR);
        http_fail(fd, 431, NULL, "no end to the request header");
        return 0;
    }
    int hdr_leftover = hlen - hdr_end;
    char *hdr_leftover_p = hdr + hdr_end;

    char method[16], path[512], proto[16];
    if (sscanf(hdr, "%15s %511s %15s", method, path, proto) != 3) {
        http_fail(fd, 400, "request line", "cannot parse the request line");
        return 0;
    }
    int auth = auth_ok(hdr);
    if (auth != 1) {
        /* auth_ok said why; no credentials is how every login begins. */
        auth_refuse(fd, auth ? WEB_WRONG_PASS : "HTTP/1.1 401 Unauthorized");
        return 0;
    }

    if (!sender_is_ours(hdr, path)) {
        char why[600];
        snprintf(why, sizeof(why), "another origin, %s %s", method, path);
        http_fail(fd, 403, "origin check", why);
        return 0;
    }

    /* a browser sends no frame before the answer to its upgrade */
    if (hdr_leftover && (!strcmp(method, "GET")) &&
        is_upgrade(hdr)) {
        http_fail(fd, 400, path, "data before the websocket is open");
        return 0;
    }

    int may_keep = (!hdr_leftover) && may_go_on(method, proto, hdr);

    if (strncmp(path, "/ctl/", 5) == 0) {
        const char *q = strchr(path, '?');
        const char *query = q ? q+1 : "";
        const char *r = path + 5;
        const struct t_route *route = route_of(r);
        char *body;
        if (strncmp(r, "topo", 4) == 0) ctl_topo(fd);
        else if (strncmp(r, "commands", 8) == 0) topo_web_commands(fd);
        else if ((!strncmp(r, "start", 5)) || (!strncmp(r, "stop", 4))) {
            pthread_mutex_lock(&g_start_mutex);
            if (r[2] == 'a')
                ctl_start(fd, query);
            else
                ctl_stop(fd, query);
            pthread_mutex_unlock(&g_start_mutex);
        }
        else if ((strncmp(r, "rma", 3) == 0) && (!strcmp(method, "POST")))
            handle_rma(fd);
        else if (!route)
            http_fail(fd, 404, "ctl", path);
        else {
            body = (char *) malloc(route->size);
            if (!body)
                KOUT("ERROR web %s: out of memory", route->name);
            read_body(fd, hdr, hdr_leftover_p, hdr_leftover, body, route->size,
                      path);
            if (route->fn)
                route->fn(fd, body);
            else
                handle_simple_name(fd, body, route->label, route->by_name);
            free(body);
        }
    } else if (strncmp(path, VNC_PREFIX, strlen(VNC_PREFIX)) == 0) {
        const char *subpath = strchr(path + strlen(VNC_PREFIX), '/');
        if (subpath && strncmp(subpath, "/novnc/", 7) == 0) {
            keep = serve_file(fd, subpath, hdr, may_keep);
        } else {
            proxy_to_vnc_unix(fd, path, hdr);
        }
    } else if (strncmp(path, XTERM_PREFIX, strlen(XTERM_PREFIX)) == 0) {
        keep = serve_file(fd, path, hdr, may_keep);
    } else if (strncmp(path, SH_PREFIX, strlen(SH_PREFIX)) == 0) {
        proxy_to_sh(fd, method, path, proto, hdr, hlen);
    } else if (strncmp(path, WS_PREFIX, strlen(WS_PREFIX)) == 0) {
        proxy_to_unix(fd, method, path, proto, hdr, hlen);
    } else if ((!strcmp(path, "/images")) || (!strcmp(path, "/topo")) ||
               (!strcmp(path, "/play")) || (!strcmp(path, "/rec"))) {
        if (!is_upgrade(hdr))
            http_fail(fd, 400, path, "WebSocket upgrade required");
        else if (path[1] == 'p')
            handle_play_ws(fd, hdr);
        else if (path[1] == 'r')
            handle_rec_ws(fd, hdr);
        else if (path[1] == 'i')
            serve_push_ws(fd, hdr, &g_images_ws, topo_web_send_images_snapshot);
        else
            serve_push_ws(fd, hdr, &g_topo_ws, topo_web_send_snapshot);
    } else if (strncmp(path, "/files/", 7) == 0) {
        const char *q = strchr(path, '?');
        const char *query = q ? q + 1 : "";
        char route[64] = {0};
        sscanf(path + 7, "%63[^/?]", route);
        if (strcmp(route, "list") == 0) {
            files_list(fd, query);
        } else if (strcmp(route, "get") == 0) {
            files_get(fd, query);
        } else {
            http_fail(fd, 404, "files", path);
        }
    } else {
        keep = serve_file(fd, path, hdr, may_keep);
    }
    return keep;
}

static void *handle_conn(void *arg)
{
    conn_t *c = arg;
    int fd = c->fd, secs = HDR_WAIT_S;
    free(c);
    pthread_detach(pthread_self());
    while (one_request(fd, secs))
        secs = KEEP_WAIT_S;
    close(fd);
    return NULL;
}

static int unix_listener(const char *path)
{
    struct sockaddr_un addr = {0};
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) { KERR("ERROR socket %s: %s", path, strerror(errno)); return -1; }
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path) - 1, "%s", path);

    /* The parent dir is proxymous'; made here too in case the gui server
       starts first. */
    {
        char dir[MAX_PATH_LEN];
        char *slash;
        snprintf(dir, sizeof(dir), "%s", path);
        slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            if (mkdir(dir, 0700) < 0 && errno != EEXIST)
                KERR("WARNING mkdir %s failed: %s", dir, strerror(errno));
        }
    }
    unlink(path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        KERR("ERROR bind %s: %s", path, strerror(errno)); close(fd); return -1;
    }
    if (listen(fd, 32) < 0) {
        KERR("ERROR listen %s: %s", path, strerror(errno)); close(fd); return -1;
    }
    return fd;
}

static int http_server_init(const char *snf_dir, const char *unix_path)
{
    snprintf(g_snf_dir, sizeof(g_snf_dir), "%s", snf_dir);

    {
        char self[512] = {0};
        ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
        if (n > 0) {
            self[n] = '\0';
            char *slash = strrchr(self, '/');
            if (slash) slash[1] = '\0';
            else       strcpy(self, "./");
        } else {
            strcpy(self, "./");
        }
        snprintf(g_www_dir, sizeof(g_www_dir), "%s", self);
        size_t len = strlen(g_www_dir);
        if (len > 1 && g_www_dir[len-1] == '/')
            g_www_dir[len-1] = '\0';
        snprintf(g_webshark_bin, sizeof(g_webshark_bin),
                 "%scloonix-webshark", self);
    }

    share_dir_check();

    auth_init(g_net_name);

    signal(SIGPIPE, SIG_IGN);
    /* SIGCHLD must NOT be ignored: pid_clone needs it */

    g_srv_fd = unix_listener(unix_path);
    if (g_srv_fd < 0)
      {
        KERR("ERROR http: no listening socket, the server cannot accept anything");
        return -1;
      }

    return g_srv_fd;
}

static void *http_server_thread(void *arg)
{
    struct pollfd pfd;
    (void)arg;

    pfd.fd = g_srv_fd;
    pfd.events = POLLIN;
    while (1) {
        int cfd;
        conn_t *c;
        pthread_t tid;
        int n = poll(&pfd, 1, -1);
        if (n < 0) {
            if (errno == EINTR) continue;
            KERR("ERROR http listener stops, poll: %s", strerror(errno));
            break;
        }
        if (!(pfd.revents & POLLIN))
            continue;
        cfd = accept4(pfd.fd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd < 0) {
            if ((errno == EINTR) || (errno == ECONNABORTED))
                continue;
            /* out of descriptors or memory: wait, the listener must live */
            if ((errno == EMFILE) || (errno == ENFILE) ||
                (errno == ENOBUFS) || (errno == ENOMEM)) {
                KERR("WARNING http accept: %s, retrying", strerror(errno));
                usleep(100000);
                continue;
            }
            KERR("ERROR http listener stops, accept: %s", strerror(errno));
            break;
        }
        c = malloc(sizeof(conn_t));
        if (!c) {
            KERR("WARNING http: no memory for a connection, closed");
            close(cfd);
            continue;
        }
        c->fd = cfd;
        if (pthread_create(&tid, NULL, handle_conn, c)) {
            KERR("WARNING http: no thread for a connection, closed");
            close(cfd);
            free(c);
            continue;
        }
    }
    close(g_srv_fd);
    return NULL;
}

