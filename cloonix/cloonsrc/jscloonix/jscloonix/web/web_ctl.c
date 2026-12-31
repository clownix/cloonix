/* web_ctl.c — the children of /ctl (start/list/stop), signal handling and static
 * file serving. Part of the GUI server TU; see web_common.h. */

#include "web_common.h"

#define MAX_PROCS 32
static struct {
    char sock[128];
    char snf[512];
    pid_t pid;
} g_procs[MAX_PROCS];
static int g_nprocs = 0;
static pthread_mutex_t g_procs_mutex = PTHREAD_MUTEX_INITIALIZER;

static void kill_all_children(void)
{
    rec_stop_all_unlocked();

    pthread_mutex_lock(&g_procs_mutex);
    for (int i = 0; i < g_nprocs; i++)
        kill(g_procs[i].pid, SIGTERM);
    g_nprocs = 0;
    pthread_mutex_unlock(&g_procs_mutex);
}

static void sighandler(int sig)
{
    (void)sig;
    kill_all_children();
    if (g_srv_fd >= 0) close(g_srv_fd);
    _exit(0);
}

static void url_decode(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {
            char hex[3] = { r[1], r[2], 0 };
            *w++ = (char)strtol(hex, NULL, 16);
            r += 3;
        } else if (*r == '+') {
            *w++ = ' '; r++;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
}

/* In a child of this multithreaded process: its descriptors closed but
   keep (-1: none), with async-signal-safe calls only. */
static void child_close_fds(int keep)
{
    struct rlimit rl;
    int i, top = 1024;
    if ((getrlimit(RLIMIT_NOFILE, &rl) == 0) && (rl.rlim_cur < 65536))
        top = (int) rl.rlim_cur;
    for (i = 3; i < top; i++)
        if (i != keep)
            close(i);
}

/* A watchdog kills the child when this process dies. It is the child of a
   child gone at once: init reaps it, no zombie is left here. */
static void spawn_child_watchdog(pid_t child_pid)
{
    pid_t guiserver_pid = getpid();   /* worker threads share the process pid */
    pid_t mid = fork();
    if (mid < 0) {
        KERR("WARNING no watchdog for pid %d: fork: %s", child_pid,
             strerror(errno));
        return;
    }
    if (mid > 0) {
        int st = 0;
        while ((waitpid(mid, &st, 0) < 0) && (errno == EINTR))
            ;
        if (WIFEXITED(st) && WEXITSTATUS(st))
            KERR("WARNING no watchdog for pid %d: its second fork failed",
                 child_pid);
        return;
    }
    /* the exit status says a failed fork: no KERR in a child of threads */
    mid = fork();
    if (mid != 0)
        _exit(mid < 0);
    setsid();
    child_close_fds(-1);
    while (1) {
        if (kill(guiserver_pid, 0) < 0 && errno == ESRCH) {
            kill(-child_pid, SIGTERM);
            usleep(200 * 1000);
            kill(-child_pid, SIGKILL);
            kill(child_pid, SIGKILL);   /* in case child is not a group leader */
            _exit(0);
        }
        if (kill(child_pid, 0) < 0 && errno == ESRCH)
            _exit(0);                 /* child already gone */
        usleep(1000 * 1000);
    }
}

/* A child stopped is gone and reaped on return: sig, then SIGKILL after
   2 s. A webshark also before a new one binds the path it unlinks. */
static void child_stop(pid_t pid, int sig, const char *what)
{
    int i;
    kill(pid, sig);
    for (i = 0; i < 100; i++) {
        if (waitpid(pid, NULL, WNOHANG) == pid ||
            (kill(pid, 0) < 0 && errno == ESRCH))
            return;
        usleep(20 * 1000);
    }
    KERR("WARNING %s %d still there 2 s after signal %d, killed", what, pid,
         sig);
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
}

/* g_procs_mutex held: the websharks ended by themselves, reaped. */
static void prune_dead_procs(void)
{
    int st;
    for (int i = 0; i < g_nprocs; ) {
        pid_t pid = g_procs[i].pid;
        if (waitpid(pid, &st, WNOHANG) == pid) {
            KERR("WARNING webshark %d of %s ended by itself, %s %d", pid,
                 g_procs[i].sock, WIFSIGNALED(st) ? "signal" : "exit",
                 WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
            g_procs[i] = g_procs[--g_nprocs];
        }
        else if (kill(pid, 0) < 0 && errno == ESRCH) {
            KERR("WARNING webshark %d of %s gone", pid, g_procs[i].sock);
            g_procs[i] = g_procs[--g_nprocs];
        }
        else
            i++;
    }
}

static void webshark_refused(int fd, const char *sock)
{
    KERR("WARNING ctl_start: %d websharks run, the most: %s refused",
         MAX_PROCS, sock);
    http_fail(fd, 503, NULL, "too many websharks");
}

/* The starts and the stops one at a time: two starts leave one webshark, a
   stop ends the start it comes after. */
static pthread_mutex_t g_start_mutex = PTHREAD_MUTEX_INITIALIZER;

static void ctl_start(int fd, const char *query)
{
    char sock[128] = {0}, snf[512] = {0}, snf_sock[256] = {0};
    const char *p;
    if ((p = strstr(query, "sock=")))     sscanf(p + 5,     "%127[^&]", sock);
    if ((p = strstr(query, "snf=")))      sscanf(p + 4,     "%511[^&]", snf);
    if ((p = strstr(query, "snf_sock="))) sscanf(p + 9,     "%255[^&]", snf_sock);
    url_decode(sock); url_decode(snf); url_decode(snf_sock);

    if (!sock[0]) {
        http_fail(fd, 400, "ctl_start", "Missing params"); return;
    }
    if ((!web_name_ok(sock)) ||
        (snf_sock[0] && (!web_name_ok(snf_sock))) ||
        (snf[0] && (!web_name_ok(snf)))) {
        KERR("ERROR ctl_start: refused sock=[%s] snf=[%s] snf_sock=[%s]: "
             "these are names, not paths", sock, snf, snf_sock);
        http_fail(fd, 400, "ctl_start", "bad name"); return;
    }

    if (!snf[0]) snprintf(snf, sizeof(snf), "%s", g_snf_dir);

    char snf_path[640];
    if (snf_sock[0])
        snprintf(snf_path, sizeof(snf_path), "%s/%s", g_snf_dir, snf_sock);
    else
        snprintf(snf_path, sizeof(snf_path), "%s", snf);

    /* One webshark per interface, and a start is a fresh one */
    pid_t old[MAX_PROCS];
    int nold = 0, full;
    pthread_mutex_lock(&g_procs_mutex);
    prune_dead_procs();
    for (int i = 0; i < g_nprocs; ) {
        if (strcmp(g_procs[i].sock, sock) == 0) {
            KTRC("ctl_start: %s had webshark pid %d, replaced", sock,
                 g_procs[i].pid);
            old[nold++] = g_procs[i].pid;
            g_procs[i] = g_procs[--g_nprocs];
        }
        else
            i++;
    }
    full = (g_nprocs >= MAX_PROCS);
    pthread_mutex_unlock(&g_procs_mutex);
    for (int i = 0; i < nold; i++)
        child_stop(old[i], SIGTERM, "webshark");
    if (full) {
        webshark_refused(fd, sock);
        return;
    }

    char sock_path[640];
    snprintf(sock_path, sizeof(sock_path), "%s/%s", g_snf_dir, sock);
    KTRC("ctl_start: webshark -f %s %s  (output in %s/webshark_%s.log)",
         sock_path, snf_path, g_snf_dir, sock);

    /* No head start here: webshark waits for the fan-out fifo itself, in its
       capture thread. */

    int efd[2];
    if (pipe2(efd, O_CLOEXEC)) {
        efd[0] = -1;
        efd[1] = -1;
    }

    unlink(sock_path);              /* left by one killed */
    webshark_libs();
    pid_t pid = fork();
    if (pid < 0) {
        if (efd[0] >= 0) { close(efd[0]); close(efd[1]); }
        KERR("ERROR ctl_start: fork failed: %s", strerror(errno));
        http_fail(fd, 500, "ctl_start", "fork failed"); return;
    }
    if (pid == 0) {
        int err, lfd;
        char logfile[700];
        setsid();
        child_close_fds(efd[1]);
        snprintf(logfile, sizeof(logfile), "%s/webshark_%s.log", g_snf_dir, sock);
        lfd = open(logfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (lfd >= 0) {
            dup2(lfd, 1);
            dup2(lfd, 2);
            if (lfd > 2)
                close(lfd);
        }
        setenv("CLOONIX_NET", g_net_name, 1);
        err = -webshark_confine();
        if (err && (efd[1] >= 0))
            (void)write(efd[1], &err, sizeof(err));
        execl(g_webshark_bin, g_webshark_bin, "-f", sock_path, snf_path, NULL);
        err = errno;
        if (efd[1] >= 0)
            (void)write(efd[1], &err, sizeof(err));
        _exit(127);
    }

    if (efd[0] >= 0) {
        int err = 0, n;
        close(efd[1]);
        n = (int) read(efd[0], &err, sizeof(err));
        if ((n == (int) sizeof(err)) && (err < 0)) {
            KERR("ERROR webshark of %s is not confined: %s", sock,
                 strerror(-err));
            n = (int) read(efd[0], &err, sizeof(err));
        }
        close(efd[0]);
        if (n == (int) sizeof(err)) {
            KERR("ERROR ctl_start: cannot exec %s: %s", g_webshark_bin,
                 strerror(err));
            waitpid(pid, NULL, 0);
            http_fail(fd, 500, "ctl_start", "exec failed");
            return;
        }
    }

    /* its socket made, it is started */
    for (int i = 0; access(sock_path, F_OK); i++) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid) {
            KERR("ERROR ctl_start: webshark of %s ended at its start, %s %d",
                 sock, WIFSIGNALED(status) ? "signal" : "exit",
                 WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
            http_fail(fd, 500, "ctl_start", "webshark died at once");
            return;
        }
        if (i == 1000) {
            child_stop(pid, SIGKILL, "webshark");
            http_fail(fd, 500, "ctl_start", "webshark made no socket in 10 s");
            return;
        }
        usleep(10000);
    }

    /* two starts at once may both have seen a free place */
    pthread_mutex_lock(&g_procs_mutex);
    full = (g_nprocs >= MAX_PROCS);
    for (int i = 0; i < g_nprocs; i++)
        if (!strcmp(g_procs[i].sock, sock))
            KERR("WARNING ctl_start: two websharks of %s, pids %d and %d", sock,
                 g_procs[i].pid, pid);
    if (!full) {
        snprintf(g_procs[g_nprocs].sock, sizeof(g_procs[0].sock), "%s", sock);
        snprintf(g_procs[g_nprocs].snf, sizeof(g_procs[0].snf), "%s", snf);
        g_procs[g_nprocs].pid = pid;
        g_nprocs++;
    }
    pthread_mutex_unlock(&g_procs_mutex);
    if (full) {
        child_stop(pid, SIGTERM, "webshark");
        webshark_refused(fd, sock);
        return;
    }

    spawn_child_watchdog(pid);

    http_ok(fd, "started");
}

/* The webshark of name num stopped, if one runs: 1 when there was one. */
int snf_webshark_stop(const char *name, int num)
{
    char want[160];
    pid_t pid = 0;
    int i;
    snprintf(want, sizeof(want), "sock_%s_%d", name, num);
    pthread_mutex_lock(&g_procs_mutex);
    for (i = 0; i < g_nprocs; i++) {
        if (!strcmp(g_procs[i].sock, want)) {
            pid = g_procs[i].pid;
            g_procs[i] = g_procs[--g_nprocs];
            break;
        }
    }
    pthread_mutex_unlock(&g_procs_mutex);
    if (pid)
        child_stop(pid, SIGTERM, "webshark");
    return (pid != 0);
}

static void ctl_stop(int fd, const char *query)
{
    char sock[128] = {0};
    const char *p = strstr(query, "sock=");
    if (p) sscanf(p + 5, "%127[^&]", sock);
    if (!web_name_ok(sock)) {
        KERR("ERROR ctl_stop: refused sock=[%s]", sock);
        http_fail(fd, 400, "ctl_stop", "bad name"); return;
    }

    pthread_mutex_lock(&g_procs_mutex);
    prune_dead_procs();
    for (int i = 0; i < g_nprocs; i++) {
        if (strcmp(g_procs[i].sock, sock) == 0) {
            pid_t pid = g_procs[i].pid;
            g_procs[i] = g_procs[--g_nprocs];
            pthread_mutex_unlock(&g_procs_mutex);
            child_stop(pid, SIGTERM, "webshark");
            http_ok(fd, "stopped"); return;
        }
    }
    pthread_mutex_unlock(&g_procs_mutex);
    /* Stopping what is not there is not a fault: every closed panel asks. */
    http_ok(fd, "none");
}

static const char *mime(const char *path)
{
    const char *ext = strrchr(path, '.');
    if (!ext) return "application/octet-stream";
    if (!strcmp(ext, ".html")) return "text/html; charset=utf-8";
    if (!strcmp(ext, ".js"))   return "application/javascript; charset=utf-8";
    if (!strcmp(ext, ".css"))  return "text/css; charset=utf-8";
    if (!strcmp(ext, ".ico"))  return "image/x-icon";
    if (!strcmp(ext, ".png"))  return "image/png";
    if (!strcmp(ext, ".svg"))  return "image/svg+xml";
    if (!strcmp(ext, ".json")) return "application/json; charset=utf-8";
    if (!strcmp(ext, ".py"))   return "text/plain; charset=utf-8";
    if (!strcmp(ext, ".ogg"))  return "audio/ogg";
    return "application/octet-stream";
}

/* the header then the file: a client gone, or a read failed, said with
   the bytes it concerns; 1 when it went whole */
static int send_file(int fd, int f, const char *full, off_t size,
                     const char *type, const char *more)
{
    char buf[BUF_SIZE];
    ssize_t n;
    long long sent = 0;
    if (http_head(fd, 200, type, size, more)) {
        KERR("WARNING http: %s not sent, the client gone before its "
             "header: %s", full, strerror(errno));
        return 0;
    }
    while ((n = read(f, buf, sizeof(buf))) > 0) {
        if (util_write_all(fd, buf, (int)n)) {
            KERR("WARNING http: %s cut, the client gone in its bytes %lld "
                 "to %lld of %lld: %s", full, sent, sent + n,
                 (long long)size, strerror(errno));
            return 0;
        }
        sent += n;
    }
    if (n < 0)
        KERR("WARNING http: %s cut after %lld of its %lld bytes, a read "
             "failed: %s", full, sent, (long long)size, strerror(errno));
    return (sent == size);
}

/* A file of the canvas, kept by the browser, which asks each time whether it
   changed: its tag is of its install. keep: the connection goes on, 1 when it
   can. */
static int serve_file(int fd, const char *rel_path, const char *hdr, int keep)
{
    char full[1024], more[512], tag[64], had[128];
    const char *file = strcmp(rel_path, "/") ? rel_path : "/cloonix.html";
    struct stat st;
    int f, ok;
    if (strstr(file, "..")) {
        http_fail(fd, 403, "static file", "path contains ..");
        return 0;
    }
    if (strcmp(file, "/favicon.ico") == 0) {
        const char *rsp = "HTTP/1.1 204 No Content\r\n"
                          "Connection: close\r\n\r\n";
        (void) write(fd, rsp, strlen(rsp));
        return 0;
    }
    snprintf(full, sizeof(full), "%s%s", g_www_dir, file);
    f = open(full, O_RDONLY | O_CLOEXEC);
    if ((f < 0) || fstat(f, &st) || !S_ISREG(st.st_mode)) {
        KERR("WARNING http 404 static file: cannot open %s: %s",
             full, (f < 0) ? strerror(errno) : "not a file");
        if (f >= 0)
            close(f);
        http_fail(fd, 404, NULL, "no such file");
        return 0;
    }
    snprintf(tag, sizeof(tag), "\"%llx-%llx-%llx\"",
             (unsigned long long) st.st_ino, (unsigned long long) st.st_size,
             st.st_ctim.tv_sec * 1000000000ULL + st.st_ctim.tv_nsec);
    /* the canvas runs its files only, no script a text would bring; the
       pages of a console and of a desktop have theirs inside */
    snprintf(more, sizeof(more), "Cache-Control: private, no-cache\r\n"
             "ETag: %s\r\nConnection: %s\r\n%s", tag,
             keep ? "keep-alive" : "close",
             strcmp(file, "/cloonix.html") ? "" :
             "Content-Security-Policy: script-src 'self'; object-src 'none';"
             " base-uri 'none'; form-action 'none'; frame-ancestors 'self'"
             "\r\n");
    if (hdr_value(hdr, "If-None-Match:", had, sizeof(had)) && strstr(had, tag))
        ok = !http_head(fd, 304, mime(file), st.st_size, more);
    else
        ok = send_file(fd, f, full, st.st_size, mime(file), more);
    close(f);
    return keep && ok;
}

static void share_dir_check(void)
{
    struct stat st;
    /* Not created here: the directory is the installer's. */
    if (stat(CLOONIX_SHARE_DIR, &st) != 0 || !S_ISDIR(st.st_mode))
        KERR("WARNING %s is missing, the demo panel will be empty. "
             "It is created by install_cloonfs.", CLOONIX_SHARE_DIR);
}

/* a name safe as a path component and inside json */
static int web_name_ok(const char *s)
{
    int i;
    if ((!s) || (!s[0]) || (s[0] == '.'))
        return 0;
    if (strstr(s, ".."))
        return 0;
    for (i = 0; s[i]; i++) {
        if ((s[i] == '/') || (s[i] == '\\') || (s[i] == '"') ||
            ((unsigned char) s[i] < 0x20))
            return 0;
    }
    return 1;
}

/* a directory under the share directory, out its full path: no .., no
   part starting with a dot, nothing a path or json would take otherwise */
static int safe_subdir(const char *sub, char *out, int outsz)
{
    const char *p;
    if (!sub) sub = "";
    while (*sub == '/') sub++;
    if (strstr(sub, "..") || (strlen(sub) >= 512))
        return 0;
    for (p = sub; *p; p++) {
        if ((*p == '.' && (p == sub || p[-1] == '/')) || (*p == '\\') ||
            (*p == '"') || ((unsigned char) *p < 0x20))
            return 0;
    }
    if (sub[0])
        snprintf(out, outsz, "%s/%s", CLOONIX_SHARE_DIR, sub);
    else
        snprintf(out, outsz, "%s", CLOONIX_SHARE_DIR);
    return 1;
}

static void files_list(int fd, const char *query)
{
    char sub[512] = {0};
    const char *p = strstr(query, "dir=");
    if (p) { sscanf(p + 4, "%511[^&]", sub); url_decode(sub); }

    char base[1024];
    if (!safe_subdir(sub, base, sizeof(base))) {
        http_fail(fd, 400, "files/list", "bad directory"); return;
    }

    char dirs[256][256];  int nd = 0;
    char files[256][256]; int nf = 0;
    int over = 0, odd = 0;
    DIR *d = opendir(base);
    if (!d) {
        KERR("WARNING files/list %s: %s", base, strerror(errno));
        http_fail(fd, 404, NULL, "no such directory"); return;
    }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        if (!web_name_ok(e->d_name) || (strlen(e->d_name) >= 256)) {
            odd++;
            continue;
        }
        char full[1280];
        snprintf(full, sizeof(full), "%s/%s", base, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            if (nd < 256) snprintf(dirs[nd++], sizeof(dirs[0]), "%s", e->d_name);
            else over++;
        } else if (S_ISREG(st.st_mode)) {
            if (nf < 256) snprintf(files[nf++], sizeof(files[0]), "%s", e->d_name);
            else over++;
        }
    }
    closedir(d);
    if (over)
        KERR("WARNING files/list %s: %d names past the 256 directories and "
             "256 files listed, not shown", base, over);
    if (odd)
        KERR("WARNING files/list %s: %d names a path or json would not take, "
             "not shown", base, odd);
    for (int i = 1; i < nd; i++) {
        char t[256]; memcpy(t, dirs[i], sizeof(t)); int j = i - 1;
        while (j >= 0 && strcmp(dirs[j], t) > 0) { memcpy(dirs[j+1], dirs[j], sizeof(dirs[0])); j--; }
        memcpy(dirs[j+1], t, sizeof(dirs[0]));
    }
    for (int i = 1; i < nf; i++) {
        char t[256]; memcpy(t, files[i], sizeof(t)); int j = i - 1;
        while (j >= 0 && strcmp(files[j], t) > 0) { memcpy(files[j+1], files[j], sizeof(files[0])); j--; }
        memcpy(files[j+1], t, sizeof(files[0]));
    }

    char body[512 * 260 + 64];
    int  bl = 0;
    bl += snprintf(body + bl, sizeof(body) - bl, "{\"dir\":\"%s\",\"dirs\":[", sub);
    for (int i = 0; i < nd; i++)
        bl += snprintf(body + bl, sizeof(body) - bl, "%s\"%s\"", i ? "," : "", dirs[i]);
    bl += snprintf(body + bl, sizeof(body) - bl, "],\"files\":[");
    for (int i = 0; i < nf; i++)
        bl += snprintf(body + bl, sizeof(body) - bl, "%s\"%s\"", i ? "," : "", files[i]);
    bl += snprintf(body + bl, sizeof(body) - bl, "]}");

    http_send(fd, 200, "application/json", body);
}

static void files_get(int fd, const char *query)
{
    char name[256] = {0}, sub[512] = {0};
    const char *p = strstr(query, "name=");
    if (p) { sscanf(p + 5, "%255[^&]", name); url_decode(name); }
    p = strstr(query, "dir=");
    if (p) { sscanf(p + 4, "%511[^&]", sub); url_decode(sub); }
    char base[1024];
    if (!web_name_ok(name) || !safe_subdir(sub, base, sizeof(base))) {
        http_fail(fd, 400, "files/get", "bad demo name or directory"); return;
    }
    char full[1300];
    snprintf(full, sizeof(full), "%s/%s", base, name);
    struct stat st;
    int f = open(full, O_RDONLY);
    if ((f < 0) || fstat(f, &st) || !S_ISREG(st.st_mode)) {
        KERR("WARNING files/get %s: %s", full,
             (f < 0) ? strerror(errno) : "not a file");
        if (f >= 0)
            close(f);
        http_fail(fd, 404, NULL, "no such file"); return;
    }
    (void) send_file(fd, f, full, st.st_size, "text/plain", HDR_LAST);
    close(f);
}

static void ctl_topo(int fd)
{
    int len = 0;
    char *json;

    pthread_mutex_lock(&g_canvas_mtx);
    json = topo_web_get_snapshot_json(&len);
    pthread_mutex_unlock(&g_canvas_mtx);
    if ((!json) || (len <= 0)) {
        if (json)
            clownix_free(json, __FUNCTION__);
        http_fail(fd, 503, "ctl/topo", "topology not known yet");
        return;
    }
    http_send(fd, 200, "application/json", json);
    clownix_free(json, __FUNCTION__);
}
