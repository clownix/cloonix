#define _GNU_SOURCE
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/fsuid.h>
#include <grp.h>
#include <errno.h>
#include <stdio.h>
#include <arpa/inet.h>

#include "glob_common.h"

int cloonix_caller_uid(void)
{
  char *v = getenv("CLOONIX_CALLER_UID");
  if ((v) && (v[0]))
    return (int) strtol(v, NULL, 10);
  return (int) getuid();
}

void cloonix_drop_root(void)
{
  uid_t uid = (uid_t) cloonix_caller_uid();
  gid_t gid = (gid_t) cloonix_caller_gid();
  if ((getuid() != 0) && (geteuid() != 0))
    return;
  if (uid == 0)
    return;
  if (setgroups(0, NULL))
    KERR("ERROR setgroups %s", strerror(errno));
  if (setresgid(gid, gid, gid))
    KOUT("ERROR setresgid %s", strerror(errno));
  if (setresuid(uid, uid, uid))
    KOUT("ERROR setresuid %s", strerror(errno));
}

int cloonix_caller_gid(void)
{
  char *v = getenv("CLOONIX_CALLER_GID");
  if ((v) && (v[0]))
    return (int) strtol(v, NULL, 10);
  return (int) getgid();
}

void cloonix_as_caller(int on)
{
  setfsgid(on ? (gid_t) cloonix_caller_gid() : getegid());
  setfsuid(on ? (uid_t) cloonix_caller_uid() : geteuid());
}

int name_is_sane(char *name)
{
  int i, len;
  if ((!name) || (!name[0]))
    return 0;
  len = strlen(name);
  if (len >= MAX_NAME_LEN)
    return 0;
  if ((name[0] == '-') || (name[0] == '.'))
    return 0;
  for (i=0; i<len; i++)
    {
    if ((name[i] >= 'a') && (name[i] <= 'z'))
      continue;
    if ((name[i] >= 'A') && (name[i] <= 'Z'))
      continue;
    if ((name[i] >= '0') && (name[i] <= '9'))
      continue;
    if ((name[i] == '_') || (name[i] == '-') || (name[i] == '.'))
      continue;
    return 0;
    }
  if (strstr(name, ".."))
    return 0;
  return 1;
}

/* A net works in /var/lib/cloonix/<net>, erased at its start and stop: */
/* not the bulk, nor the host bulk of a toy. */
int net_name_is_sane(char *name)
{
  return (name_is_sane(name) && strcmp(name, "bulk") &&
          strcmp(name, "bulk_host"));
}

/* A path is not a name: the helpers get one as argv[2]. */
int path_is_sane(char *path)
{
  int len;
  if ((!path) || (path[0] != '/'))
    return 0;
  len = strlen(path);
  if (len >= MAX_PATH_LEN)
    return 0;
  if (strstr(path, ".."))
    return 0;
  return 1;
}

int nat_publish_parse(char *tok, char *proto, char *addr, int *host,
                      int *guest)
{
  char a[MAX_NAME_LEN], b[MAX_NAME_LEN], extra;
  struct in_addr in;
  memset(proto, 0, MAX_NAME_LEN);
  memset(addr, 0, MAX_NAME_LEN);
  if (sscanf(tok, "%3[a-z]:%63[0-9.]:%63[0-9]:%d%c", proto, a, b, guest,
             &extra) == 4)
    {
    if (inet_pton(AF_INET, a, &in) != 1)
      return -1;
    strncpy(addr, a, MAX_NAME_LEN-1);
    *host = atoi(b);
    }
  else if (sscanf(tok, "%3[a-z]:%d:%d%c", proto, host, guest, &extra) != 3)
    return -1;
  if (strcmp(proto, "tcp") && strcmp(proto, "udp"))
    return -1;
  if ((*host < 1) || (*host > 65535) || (*guest < 1) || (*guest > 65535))
    return -1;
  return 0;
}
