/* web_pty.c — PTY shell bridge (ssh / console / container shell).
 * Part of the GUI server TU; see web_common.h. */

#include "web_common.h"

/* A paste longer than the room of the pty waits here, the browser not read
   meanwhile, the output of the pty still is: each would wait for the other.
   A long message comes in several frames, the next ones with the opcode 0.
   A page that tells what its terminal has shown, {"ack":<bytes>}, is never
   SHELL_AHEAD late: a Ctrl-C stops what one sees, and nothing is lost. */
#define SHELL_AHEAD 1000000
static void ws_pty_bridge(int browser_fd, int pty_master)
{
    char buf[BUF_SIZE];
    uint8_t *payload=NULL;uint64_t plen=0,done=0;
    int tells=0;long ahead=0;
    struct pollfd p[2]={{browser_fd,POLLIN,0},{pty_master,POLLIN,0}};
    if(fcntl(pty_master,F_SETFL,O_NONBLOCK))
        KERR("WARNING pty: not made non blocking: %s",strerror(errno));
    while(1){
        p[0].events=payload?0:POLLIN;
        /* its acks are not read while a paste waits */
        p[1].events=payload?(POLLIN|POLLOUT):
                    (tells&&(ahead>SHELL_AHEAD))?0:POLLIN;
        if(poll(p,2,-1)<0){
            if(errno==EINTR)continue;
            break;}
        if(payload&&(p[1].revents&POLLOUT)){
            ssize_t n=write(pty_master,payload+done,plen-done);
            if(n>0)done+=n;
            else if((n<0)&&(errno!=EAGAIN)&&(errno!=EINTR))break;
            if(done==plen){free(payload);payload=NULL;done=0;}}
        else if(p[0].revents){
            if(payload)break;                  /* gone with a paste waiting */
            int op=ws_read_frame(browser_fd,&payload,&plen);
            if((op<0)||(op==8))break;
            if((op<=2)&&payload){
                int cols=0,rows=0,ack=0;
                /* a text frame of json is an ack or a resize, any spacing */
                if((op==1)&&(payload[0]=='{')&&
                   (!json_get_int((char*)payload,"ack",&ack))&&(ack>0)){
                    tells=1;ahead=(ahead>ack)?ahead-ack:0;}
                else if((op==1)&&(payload[0]=='{')&&
                   (!json_get_int((char*)payload,"cols",&cols))&&
                   (!json_get_int((char*)payload,"rows",&rows))&&
                   (cols>0)&&(rows>0)){
                    struct winsize ws2={0};ws2.ws_col=(unsigned short)cols;ws2.ws_row=(unsigned short)rows;
                    ioctl(pty_master,TIOCSWINSZ,&ws2);}
                else op=-1;}                   /* kept, for the pty */
            if(op==9)ws_pong(browser_fd,payload,plen);
            if(op>=0){free(payload);payload=NULL;}}
        if(p[1].revents&(POLLIN|POLLHUP|POLLERR)){
            ssize_t n=read(pty_master,buf,sizeof(buf));
            if((n==0)||((n<0)&&(errno!=EAGAIN)&&(errno!=EINTR)))break;
            if(n>0){ahead+=n;ws_write(browser_fd,buf,n);}}}
    free(payload);
}

static int ask_box_console(const char *net, const char *vm,
                            char *sock, int sock_len)
{
    char path[512], req[512], resp[512], name[128];
    struct sockaddr_un addr;
    int fd, len, result = -1;
    snprintf(path, sizeof(path), "/var/lib/cloonix/%s/%s", net, CONSOLE_SOCK);
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
      {
      KERR("ERROR console socket: %s", strerror(errno));
      return -1;
      }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path)-1, "%s", path);
    if (connect(fd, (struct sockaddr *) &addr, sizeof(addr)))
      KERR("ERROR cannot reach suid-power on %s: %s", path, strerror(errno));
    else
      {
      len = snprintf(req, sizeof(req), "console_box name=%s", vm);
      if (write(fd, req, len + 1) != len + 1)
        KERR("ERROR console request for %s", vm);
      else
        {
        memset(resp, 0, sizeof(resp));
        len = read(fd, resp, sizeof(resp) - 1);
        if (len <= 0)
          KERR("ERROR no console response for %s", vm);
        else if (sscanf(resp, "console_box_ok name=%127s sock=%299s",
                        name, sock) != 2)
          KERR("ERROR console refused for %s: %s", vm, resp);
        else if (strcmp(name, vm))
          KERR("ERROR console response for %s answered %s", vm, name);
        else
          result = 0;
        }
      }
    close(fd);
    (void)sock_len;
    return result;
}

/* A console refused once its websocket is open: the reason in the
   terminal, then a close frame. */
static void sh_refuse(int fd, const char *why)
{
    char msg[300];
    uint8_t bye[2] = {0x88, 0};
    int len = snprintf(msg, sizeof(msg), "\r\n\x1b[31mcloonix: %s\x1b[0m\r\n",
                       why);
    (void) ws_write(fd, msg, len);
    (void) write(fd, bye, 2);
}

static void proxy_to_sh(int browser_fd,
                        const char *method, const char *path,
                        const char *proto, const char *full_hdr,
                        int full_hdr_len)
{
    const char *after=path+strlen(SH_PREFIX);
    const char *s1=strchr(after,'/');
    char net[128]={0},kind[32]={0},vm[128]={0};
    if(!s1) snprintf(net,sizeof(net),"%s",after);
    else{
        size_t n=s1-after;
        if(n>=sizeof(net)){KERR("WARNING pty: refused a console path with a net name of %zu chars, %zu at most",n,sizeof(net)-1);goto sh_err;}
        memcpy(net,after,n);s1++;
        const char *s2=strchr(s1,'/');
        if(!s2){if(strcmp(s1,"ws"))snprintf(kind,sizeof(kind),"%s",s1);}
        else{
            size_t k=s2-s1;
            if(k>=sizeof(kind)){KERR("WARNING pty: refused a console path with a kind of %zu chars, %zu at most",k,sizeof(kind)-1);goto sh_err;}
            memcpy(kind,s1,k);s2++;
            const char *s3=strchr(s2,'/');
            if(!s3){if(strcmp(s2,"ws"))snprintf(vm,sizeof(vm),"%s",s2);}
            else{size_t m=s3-s2;if(m<sizeof(vm))memcpy(vm,s2,m);}}}

    if(!is_upgrade(full_hdr)){
        (void) serve_file(browser_fd,"/cloonix-ssh.html",full_hdr,0);
        return;}

    if(ws_handshake(browser_fd,full_hdr))
      {
      KERR("ERROR pty: websocket handshake failed");
      goto sh_err;
      }

    /* The consoles of this net only: another net has its own password. */
    if (strcmp(net, g_net_name))
      {
      KERR("WARNING pty: refused a console of the net %s: this port serves "
           "its own net only", net[0]?net:"(none)");
      sh_refuse(browser_fd, "this port serves the consoles of its own net only");
      return;
      }

    /* ip, port and password from the linked cloonix.cfg parser. */
    t_cloonix_conf_info *cnf = get_own_cloonix_conf_info();
    char cfg_pass[MSG_DIGEST_LEN] = {0};
    char ipport_sh[512];
    if (cnf)
      snprintf(cfg_pass, sizeof(cfg_pass), "%s", cnf->passwd);
    {char psx[512];
     snprintf(psx,sizeof(psx),"%s_%s/proxy_pmain.sock",PROXYSHARE_IN,net);
     if (access(psx,F_OK)==0)
       snprintf(ipport_sh,sizeof(ipport_sh),"%s",psx);
     else if (cnf)
       {
       struct in_addr ia;
       ia.s_addr = cnf->ip;
       snprintf(ipport_sh,sizeof(ipport_sh),"%s:%d",inet_ntoa(ia),cnf->port);
       }
     else
       snprintf(ipport_sh,sizeof(ipport_sh),"127.0.0.1:45211");}

    char box_sock[512];
    const char *ssh_bin = pthexec_cxp_cli();
    const char *dtach_bin = pthexec_dtach_bin();

    /* Refuse anything that is not one of the three consoles, HERE, before the
       fork. */
    if (((strcmp(kind,"ssh")) && (strcmp(kind,"shk")) && (strcmp(kind,"box")))
        || (!name_is_sane(vm)))
      {
      KERR("ERROR pty: refused console kind=[%s] vm=[%s]: a console is ssh, "
           "shk or box, and needs a guest name",
           kind[0]?kind:"(none)", vm[0]?vm:"(none)");
      sh_refuse(browser_fd, "a console is ssh, shk or box, and needs a guest name");
      return;
      }

    /* Before the fork: this process is multithreaded and the child may only
       call async-signal-safe functions before exec. */
    memset(box_sock, 0, sizeof(box_sock));
    if (!strcmp(kind,"box"))
      {
      if (ask_box_console(net, vm, box_sock, sizeof(box_sock)))
        {
        KERR("ERROR pty: no console for container %s", vm);
        sh_refuse(browser_fd, "no console: not a running container of "
                  "this net");
        return;
        }
      }

    char passenv[MSG_DIGEST_LEN+32];
    snprintf(passenv,sizeof(passenv),"CLOONIX_PASSWD=%s",cfg_pass);
    int pty_master=-1;
    pid_t child=forkpty(&pty_master,NULL,NULL,NULL);
    if(child<0){KERR("WARNING shell: forkpty: %s",strerror(errno));
        sh_refuse(browser_fd, "no pseudo-terminal left on the host");return;}
    if(child==0){
        child_close_fds(-1);
        /* The password travels in the environment, not on argv where ps would
           show it to every user of the machine. */
        char *env[]={"TERM=xterm-256color","LANG=C","LC_ALL=C",passenv,NULL};
        if(!strcmp(kind,"ssh")&&vm[0])
            execve(ssh_bin,(char*[]){(char*)ssh_bin,ipport_sh,"-",vm,NULL},env);
        else if(!strcmp(kind,"shk")&&vm[0]){
            char dsock[600];
            snprintf(dsock,sizeof(dsock),"/var/lib/cloonix/%s/dtach/%s",net,vm);
            execve(dtach_bin,(char*[]){(char*)dtach_bin,"-a",dsock,NULL},env);}
        else if(!strcmp(kind,"box")&&vm[0]){
            execve(dtach_bin,(char*[]){(char*)dtach_bin,"-a",box_sock,NULL},env);}
        _exit(1);}

    spawn_child_watchdog(child);
    ws_pty_bridge(browser_fd,pty_master);
    close(pty_master);child_stop(child,SIGHUP,"console");
    return;
sh_err:http_fail(browser_fd,500,NULL,"");
}

