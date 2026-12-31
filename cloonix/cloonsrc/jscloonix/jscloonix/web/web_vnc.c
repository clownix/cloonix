/* web_vnc.c — VNC WebSocket bridge and generic Unix-socket proxy.
 * Part of the GUI server TU; see web_common.h. */

#include "web_common.h"

static void ws_vnc_bridge(int browser_fd, int vnc_fd)
{
    char buf[BUF_SIZE];
    uint8_t *payload;
    uint64_t plen;
    ssize_t n;
    int rd, op, end = 0;
    while (!end && ((rd = poll_two(browser_fd, vnc_fd)) > 0)) {
        if (rd & 1) {
            op = ws_read_frame(browser_fd, &payload, &plen);
            if (op == 9)
                ws_pong(browser_fd, payload, plen);
            else if ((op < 0) || (op == 8))
                end = 1;
            else if (payload)
                end = util_write_all(vnc_fd, (char *) payload, (int) plen);
            free(payload);
        }
        if (!end && (rd & 2)) {
            n = read(vnc_fd, buf, sizeof(buf));
            end = (n <= 0) || ws_write(browser_fd, buf, n);
        }
    }
}

/* Connected to the unix socket of a program that may still be starting, or
   -1 after 10 s. */
static int unix_wait(const char *path)
{
    struct sockaddr_un sun = {0};
    int fd, i;
    sun.sun_family = AF_UNIX;
    snprintf(sun.sun_path, sizeof(sun.sun_path), "%s", path);
    for (i = 0; i < 1000; i++) {
        fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            KERR("ERROR web proxy to %s: socket: %s", path, strerror(errno));
            return -1;
        }
        if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) == 0)
            return fd;
        close(fd);
        usleep(10000);
    }
    return -1;
}

static void proxy_to_vnc_unix(int browser_fd, const char *path,
                              const char *full_hdr)
{
    const char *after=path+strlen(VNC_PREFIX);
    const char *slash=strchr(after,'/');
    char vm[128]={0};
    if(slash){size_t nlen=slash-after;
        if(nlen>=sizeof(vm)){KERR("WARNING vnc: a guest name of %zu chars in "
            "the path, %zu at most",nlen,sizeof(vm)-1);goto err;}
        memcpy(vm,after,nlen);}
    else snprintf(vm,sizeof(vm),"%s",after);

    /* the desktop of a kvm of the net, found in its topology: a name the
       net has no kvm of is refused, page and websocket alike */
    char sock_path[512]={0};
    int vm_id=topo_web_kvm_id(vm);
    if(vm_id<0){
        char ctx[200];
        snprintf(ctx,sizeof(ctx),"the desktop of %.127s",vm[0]?vm:"(none)");
        http_fail(browser_fd,404,ctx,"the net has no kvm of that name");
        return;}
    snprintf(sock_path,sizeof(sock_path),"%s/../%s/vm%d_%s",g_snf_dir,
             SOCK_DIR,vm_id,VNC_SOCK);

    if(!is_upgrade(full_hdr)){
        (void) serve_file(browser_fd,"/cloonix-novnc.html",full_hdr,0);
        return;}

    int sfd=unix_wait(sock_path);
    if(sfd<0){
        KERR("WARNING the desktop of %s: nothing listens on %s after 10 s",
             vm,sock_path);
        http_fail(browser_fd,502,NULL,"this kvm has no screen");
        return;}

    if (ws_handshake(browser_fd, full_hdr))
        KERR("WARNING vnc %s: websocket handshake failed", vm);
    else
        ws_vnc_bridge(browser_fd,sfd);
    close(sfd);return;

err:http_fail(browser_fd,500,NULL,"");
}

static void pump(int a, int b)
{
    char buf[BUF_SIZE];
    while (1) {
        int rd = poll_two(a, b);
        if (rd <= 0) break;
        if (rd & 1) {
            ssize_t n = read(a, buf, sizeof(buf));
            if (n <= 0) break;
            if (write(b, buf, n) != n) break;
        }
        if (rd & 2) {
            ssize_t n = read(b, buf, sizeof(buf));
            if (n <= 0) break;
            if (write(a, buf, n) != n) break;
        }
    }
}

static void proxy_to_unix(int browser_fd,
                           const char *method,
                           const char *path,
                           const char *proto,
                           const char *full_hdr,
                           int         full_hdr_len)
{
    const char *after = path + strlen(WS_PREFIX);
    const char *slash = strchr(after, '/');
    char sockname[256];
    char new_path[512];

    if (slash) {
        size_t nlen = slash - after;
        if (nlen >= sizeof(sockname)) {
            KERR("ERROR ws proxy: socket name too long in %s", path);
            goto err;
        }
        memcpy(sockname, after, nlen);
        sockname[nlen] = '\0';
        snprintf(new_path, sizeof(new_path), "%s", slash[0] ? slash : "/");
    } else {
        snprintf(sockname, sizeof(sockname), "%s", after);
        strcpy(new_path, "/");
    }

    if (!web_name_ok(sockname)) {
        KERR("ERROR ws proxy: refused the socket name [%s] in %s", sockname, path);
        goto err;
    }

    /* its page is not its own to send: it would run as the canvas; its
       websocket waits for the webshark */
    if (!strcmp(new_path, "/")) {
        (void) serve_file(browser_fd, "/webshark.html", full_hdr, 0);
        return;
    }

    char sock_path[512];
    snprintf(sock_path, sizeof(sock_path), "%s/%s", g_snf_dir, sockname);

    int ufd = unix_wait(sock_path);
    if (ufd < 0) {
        KERR("ERROR ws proxy: nothing listens on %s after 10 s", sock_path);
        http_fail(browser_fd, 502, NULL,
                  "webshark not running for this socket.\n");
        return;
    }

    char fwd[MAX_HDR + 512];
    int  flen = 0;

    flen += snprintf(fwd + flen, sizeof(fwd) - flen,
                     "%s %s %s\r\n", method, new_path, proto);

    const char *hdr_rest = strstr(full_hdr, "\r\n");
    if (hdr_rest) {
        hdr_rest += 2;
        size_t rlen = full_hdr_len - (hdr_rest - full_hdr);
        if (flen + (int)rlen < (int)sizeof(fwd)) {
            memcpy(fwd + flen, hdr_rest, rlen);
            flen += rlen;
        }
    }

    if (write(ufd, fwd, flen) != flen) {
        KERR("ERROR ws proxy: cannot forward the request to %s: %s",
             sock_path, strerror(errno));
        close(ufd);
        return;
    }

    pump(browser_fd, ufd);
    close(ufd);
    return;

err: {
        http_fail(browser_fd, 500, "ws proxy", "cannot reach the panel");
    }
}

