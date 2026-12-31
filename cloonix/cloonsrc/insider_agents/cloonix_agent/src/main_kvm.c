/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The agent of a kvm: the host is at the end of a virtio port. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/sysmacros.h>

#include "glob_common.h"
#include "sock.h"
#include "commun.h"

/* of 100 ms */
#define PORT_BUSY_TRIES 50

/* No udev (alpine and its mdev): no /dev/virtio-ports link. The port is
   found by its name in sysfs, its node made when /dev has none. */
static int open_port_by_name(void)
{
  DIR *dir = opendir("/sys/class/virtio-ports");
  struct dirent *ent;
  char path[512], name[64];
  unsigned int dev[2];
  int fd = -1;
  FILE *f;
  if (!dir)
    return -1;
  while ((fd < 0) && ((ent = readdir(dir)) != NULL))
    {
    if (ent->d_name[0] == '.')
      continue;
    snprintf(path, sizeof(path), "/sys/class/virtio-ports/%s/name",
             ent->d_name);
    if ((f = fopen(path, "r")) == NULL)
      {
      /* a port the host gave no name */
      if (errno != ENOENT)
        KERR("ERROR the name of port %s is unreadable: %s", ent->d_name,
             strerror(errno));
      continue;
      }
    if (!fgets(name, sizeof(name), f))
      name[0] = 0;
    fclose(f);
    name[strcspn(name, "\n")] = 0;
    if (strcmp(name, VIRTIOPORT_NAME))
      continue;
    snprintf(path, sizeof(path), "/dev/%s", ent->d_name);
    fd = sock_open_virtio_port(path);
    if ((fd >= 0) || (errno == EBUSY))
      break;
    snprintf(path, sizeof(path), "/sys/class/virtio-ports/%s/dev",
             ent->d_name);
    if ((f = fopen(path, "r")) == NULL)
      {
      KERR("ERROR port %s is %s with no /dev node and an unreadable dev: %s",
           ent->d_name, VIRTIOPORT_NAME, strerror(errno));
      continue;
      }
    if ((!fgets(name, sizeof(name), f)) || (!scan_numbers(name, "%d:%d", dev)))
      KERR("ERROR port %s is %s with no /dev node and an unreadable dev",
           ent->d_name, VIRTIOPORT_NAME);
    else
      {
      snprintf(path, sizeof(path), "/cloonixmnt/tmp/%s", ent->d_name);
      unlink(path);
      if (mknod(path, S_IFCHR | 0600, makedev(dev[0], dev[1])))
        KERR("ERROR the node %s of the port not made: %s", path,
             strerror(errno));
      else
        fd = sock_open_virtio_port(path);
      }
    fclose(f);
    }
  closedir(dir);
  return fd;
}

static int port_open(void)
{
  int fd = sock_open_virtio_port(VIRTIOPORT);
  if ((fd < 0) && (errno != EBUSY))
    fd = open_port_by_name();
  return fd;
}

int main(int argc, char *argv[])
{
  int fd, busy = 0;
  char *name = strrchr(argv[0], '/');
  if (!strcmp(name ? name + 1 : argv[0], "cloonix-cxp-srv"))
    return cxp_srv(argc, argv);
  if ((argc == 3) && !strcmp(argv[1], "dhcp"))
    return dhcp(argv[2]);
  /* before the daemon() of agent_init: a failure goes to the stderr the
     launcher reads, and its exit status says it. The port opens once: an
     agent just killed by the launcher holds it a moment. */
  while (((fd = port_open()) < 0) && (errno == EBUSY) &&
         (busy++ < PORT_BUSY_TRIES))
    usleep(100000);
  if (fd < 0)
    {
    char *why = busy ? "held by another program" : "not found";
    fprintf(stderr, "virtio port %s %s\n", VIRTIOPORT, why);
    KOUT("ERROR virtio port %s %s", VIRTIOPORT, why);
    }
  agent_init();
  agent_purge(fd);
  agent_run(fd);
  return 0;
}
