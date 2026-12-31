/* web_save.c — the Save of a webshark on this machine: it writes no file, its
 * pcap is asked here and put at the path the user named.
 * Part of the GUI server TU; see web_common.h. */

#include "web_common.h"
#include <pwd.h>

#define SAVE_WAIT_S 30          /* a webshark silent that long is given up */

/* The home of the user running the net: $HOME is not trusted. */
static void save_home(char *home, int size)
{
    char buf[4096];
    struct passwd pw, *got = NULL;
    snprintf(home, size, "/tmp");
    if ((!getpwuid_r(getuid(), &pw, buf, sizeof(buf), &got)) && (got) &&
        (got->pw_dir) && (got->pw_dir[0]))
        snprintf(home, size, "%s", got->pw_dir);
}

/* A save stays inside that home; ".." is refused, not resolved. NULL when
   fine, else the reason. */
static const char *save_refused(const char *path, const char *home)
{
    size_t hlen = strlen(home);
    if (path[0] != '/')
        return "The path has to be absolute";
    if (strstr(path, ".."))
        return "The path may not contain ..";
    if (strncmp(path, home, hlen) || (path[hlen] != '/'))
        return "The path has to be inside your home directory";
    if (path[hlen + 1] == 0)
        return "That is the directory itself, not a file";
    return NULL;
}

/* read by the page as a message of webshark */
static void save_answer(int fd, const char *type, const char *key,
                        const char *txt, int frames)
{
    char esc[2 * PATH_MAX], body[2 * PATH_MAX + 128];
    json_escape(esc, txt, sizeof(esc));
    snprintf(body, sizeof(body), "{\"type\":\"%s\",\"%s\":\"%s\","
             "\"frames\":%d}", type, key, esc, frames);
    http_send(fd, 200, "application/json", body);
}

static void send_error(int fd, const char *sock, const char *why)
{
    KERR("WARNING save of %s: %s", sock, why);
    save_answer(fd, "error", "msg", why, 0);
}

/* The pcap of that webshark, its size and its frames told: a descriptor at
   its first byte, or -1 and why. */
static int save_ask(const char *sock, long long *size, int *frames,
                    const char **why)
{
    static const char ask[] = "GET /save.pcap HTTP/1.1\r\n\r\n";
    struct sockaddr_un sun = { .sun_family = AF_UNIX };
    char hdr[1024], val[32];
    int n = 0, fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    *why = "webshark does not answer";
    snprintf(sun.sun_path, sizeof(sun.sun_path), "%s/%s", g_snf_dir, sock);
    if (fd < 0)
        return -1;
    rcv_deadline(fd, SAVE_WAIT_S * 1000);
    hdr[0] = 0;
    if ((!connect(fd, (struct sockaddr *) &sun, sizeof(sun))) &&
        (!util_write_all(fd, ask, sizeof(ask) - 1)))
        while ((n < (int) sizeof(hdr) - 1) && (!strstr(hdr, "\r\n\r\n")) &&
               (read(fd, hdr + n, 1) == 1))
            hdr[++n] = 0;
    if (!strncmp(hdr, "HTTP/1.1 404", 12))
        *why = "No packets to save";
    else if ((!strncmp(hdr, "HTTP/1.1 200", 12)) &&
             (hdr_value(hdr, "Content-Length:", val, sizeof(val)))) {
        *size = atoll(val);
        *frames = hdr_value(hdr, "X-Frames:", val, sizeof(val)) ? atoi(val) : 0;
        return fd;
    }
    close(fd);
    return -1;
}

/* {sock} asks the default path, <machine>_<eth>.pcap in the home, _2 and so on
   when it is there: a capture does not take the place of the one before.
   {sock,path} saves there. */
static void handle_webshark_save(int fd, char *body)
{
    char sock[256], path[PATH_MAX], home[512], txt[PATH_MAX + 128];
    char buf[BUF_SIZE];
    const char *why, *name;
    long long size = 0;
    int frames = 0, in, out, i = 1;
    ssize_t n;
    json_get_str(body, "sock", sock, sizeof(sock));
    json_get_str(body, "path", path, sizeof(path));
    if (!web_name_ok(sock)) {
        http_fail(fd, 400, "webshark-save", "bad name");
        return;
    }
    save_home(home, sizeof(home));
    if (!strstr(body, "\"path\"")) {
        name = sock + (strncmp(sock, "sock_", 5) ? 0 : 5);
        snprintf(path, sizeof(path), "%s/%s.pcap", home, name);
        while ((!access(path, F_OK)) && (++i < 1000))
            snprintf(path, sizeof(path), "%s/%s_%d.pcap", home, name, i);
        save_answer(fd, "save_where", "path", path, 0);
        return;
    }
    why = save_refused(path, home);
    in = why ? -1 : save_ask(sock, &size, &frames, &why);
    if (in < 0) {
        send_error(fd, sock, why);
        return;
    }
    out = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0) {
        snprintf(txt, sizeof(txt), "Cannot write %s: %s", path,
                 strerror(errno));
        send_error(fd, sock, txt);
    }
    else {
        while ((size > 0) && ((n = read(in, buf, sizeof(buf))) > 0) &&
               (!util_write_all(out, buf, (int) n)))
            size -= n;
        close(out);
        if (size) {
            snprintf(txt, sizeof(txt), "Write error while saving %s", path);
            unlink(path);
            send_error(fd, sock, txt);
        }
        else
            save_answer(fd, "saved", "path", path, frames);
    }
    close(in);
}
