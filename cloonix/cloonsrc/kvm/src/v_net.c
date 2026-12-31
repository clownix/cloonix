/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* An eth: its frames go from the memory of the guest to its tap by the vhost
   of the kernel, this only sets it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <linux/if_tun.h>
#include <linux/virtio_net.h>
#include <linux/vhost.h>
#include "kvm.h"

#define NET_QSIZE 256
#define HDR_LEN 12
/* vhost looks for the next frame for that long before it sleeps: an exit
   less for each the guest sends, a wake up and an interrupt less for each it
   receives. Shorter for those: two kvm on few cpus need them for the vcpus */
#define POLL_TX_US 50
#define POLL_RX_US 10
#define F_USO4 54
#define F_USO6 55
#define F_HOST_USO 56
#ifndef TUN_F_USO4
#define TUN_F_USO4 0x20
#define TUN_F_USO6 0x40
#endif

typedef struct t_net {
  t_vdev dev;
  int tap, vhost, up, going;
  char ifname[IFNAMSIZ];
} t_net;

static t_net *g_net[ETHS_MAX];

static int tap_open(char *ifname)
{
  struct ifreq r;
  int fd, len = HDR_LEN, room = 0x7FFFFFFF;
  fd = open("/dev/net/tun", O_RDWR | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0)
    KOUT("ERROR /dev/net/tun: %s", strerror(errno));
  memset(&r, 0, sizeof(r));
  r.ifr_flags = IFF_TAP | IFF_NO_PI | IFF_VNET_HDR;
  snprintf(r.ifr_name, IFNAMSIZ, "%s", ifname);
  if (ioctl(fd, TUNSETIFF, &r) || ioctl(fd, TUNSETVNETHDRSZ, &len) ||
      ioctl(fd, TUNSETSNDBUF, &room))
    KOUT("ERROR tap %s: %s", ifname, strerror(errno));
  return fd;
}

static unsigned tun_flags(uint64_t f)
{
  unsigned t = 0;
  if (!(f & (1ULL << VIRTIO_NET_F_GUEST_CSUM)))
    return 0;
  t = TUN_F_CSUM;
  if (f & (1ULL << VIRTIO_NET_F_GUEST_TSO4))
    t |= TUN_F_TSO4;
  if (f & (1ULL << VIRTIO_NET_F_GUEST_TSO6))
    t |= TUN_F_TSO6;
  if ((t & (TUN_F_TSO4 | TUN_F_TSO6)) && (f & (1ULL << VIRTIO_NET_F_GUEST_ECN)))
    t |= TUN_F_TSO_ECN;
  if (f & (1ULL << VIRTIO_NET_F_GUEST_UFO))
    t |= TUN_F_UFO;
  if (f & (1ULL << F_USO4))
    t |= TUN_F_USO4;
  if (f & (1ULL << F_USO6))
    t |= TUN_F_USO6;
  return t;
}

static void vh(t_net *n, unsigned long what, void *arg, const char *name)
{
  if (ioctl(n->vhost, what, arg))
    KOUT("ERROR %s of %s: %s", name, n->ifname, strerror(errno));
}

/* the two queues given to the tap, or to nothing */
static void backend(t_net *n, int fd)
{
  struct vhost_vring_file f;
  for (f.index = 0; f.index < 2; f.index++)
    {
    f.fd = fd;
    vh(n, VHOST_NET_SET_BACKEND, &f, "VHOST_NET_SET_BACKEND");
    }
}

static void memory(t_net *n)
{
  struct {
    struct vhost_memory m;
    struct vhost_memory_region r[2];
  } a;
  memset(&a, 0, sizeof(a));
  a.m.nregions = g_high ? 2 : 1;
  a.r[0].memory_size = g_low;
  a.r[0].userspace_addr = (uintptr_t) g_ram;
  a.r[1].guest_phys_addr = HIGH_BASE;
  a.r[1].memory_size = g_high;
  a.r[1].userspace_addr = (uintptr_t) (g_ram + g_low);
  vh(n, VHOST_SET_MEM_TABLE, &a, "VHOST_SET_MEM_TABLE");
}

static void go(t_vdev *dev)
{
  t_net *n = (t_net *) dev->own;
  struct vhost_vring_state s;
  struct vhost_vring_addr a;
  struct vhost_vring_file f;
  uint64_t feat;
  unsigned i;
  if ((!dev->q[0].on) || (!dev->q[1].on))
    {
    KERR("WARNING %s: its driver is ready without its queues", n->ifname);
    return;
    }
  vh(n, VHOST_SET_OWNER, NULL, "VHOST_SET_OWNER");
  vh(n, VHOST_GET_FEATURES, &feat, "VHOST_GET_FEATURES");
  feat &= dev->takes;
  vh(n, VHOST_SET_FEATURES, &feat, "VHOST_SET_FEATURES");
  memory(n);
  if (ioctl(n->tap, TUNSETOFFLOAD, tun_flags(dev->takes)))
    KERR("WARNING offloads of %s: %s", n->ifname, strerror(errno));
  for (i = 0; i < 2; i++)
    {
    t_vq *q = &dev->q[i];
    s.index = i;
    s.num = q->num;
    vh(n, VHOST_SET_VRING_NUM, &s, "VHOST_SET_VRING_NUM");
    s.num = 0;
    vh(n, VHOST_SET_VRING_BASE, &s, "VHOST_SET_VRING_BASE");
    memset(&a, 0, sizeof(a));
    a.index = i;
    a.desc_user_addr = (uintptr_t) q->d;
    a.avail_user_addr = (uintptr_t) q->a;
    a.used_user_addr = (uintptr_t) q->u;
    vh(n, VHOST_SET_VRING_ADDR, &a, "VHOST_SET_VRING_ADDR");
    f.index = i;
    f.fd = q->kick;
    vh(n, VHOST_SET_VRING_KICK, &f, "VHOST_SET_VRING_KICK");
    f.fd = (q->vector < VECTORS) ? dev->pci.vec_irq[q->vector] : -1;
    vh(n, VHOST_SET_VRING_CALL, &f, "VHOST_SET_VRING_CALL");
    s.num = i ? POLL_TX_US : POLL_RX_US;
    ioctl(n->vhost, VHOST_SET_VRING_BUSYLOOP_TIMEOUT, &s);
    }
  n->going = 1;
  if (n->up)
    backend(n, n->tap);
}

static void stop(t_vdev *dev)
{
  t_net *n = (t_net *) dev->own;
  if (!n->going)
    return;
  n->going = 0;
  backend(n, -1);
  vh(n, VHOST_RESET_OWNER, NULL, "VHOST_RESET_OWNER");
}

void net_stop_all(void)
{
  int i;
  for (i = 0; i < ETHS_MAX; i++)
    if (g_net[i])
      stop(&g_net[i]->dev);
}

/* what waited on a cable that was out is lost */
static void drain(t_net *n)
{
  static uint8_t trash[70000];
  int i;
  for (i = 0; (i < 100000) && (read(n->tap, trash, sizeof(trash)) > 0); i++)
    ;
}

int net_link(int num, int up)
{
  t_net *n = ((num >= 0) && (num < ETHS_MAX)) ? g_net[num] : NULL;
  if (!n)
    {
    errno = ENODEV;
    return -1;
    }
  pthread_mutex_lock(&g_dev);
  if (up != n->up)
    {
    if (up)
      drain(n);
    n->up = up;
    if (n->going)
      backend(n, up ? n->tap : -1);
    ((struct virtio_net_config *) n->dev.cfg)->status = up;
    virtio_cfg_told(&n->dev);
    }
  pthread_mutex_unlock(&g_dev);
  return 0;
}

/* an order of a driver: its offloads, that an xdp program turns off */
static uint32_t ordered(t_vdev *dev, t_seg *s, int nb)
{
  struct virtio_net_ctrl_hdr h;
  uint8_t ack = VIRTIO_NET_ERR;
  uint64_t v = 0;
  int i;
  if ((nb >= 2) && (s[0].len >= sizeof(h)))
    {
    memcpy(&h, s[0].at, sizeof(h));
    for (i = 1; i < nb - 1; i++)
      if (s[i].len == 8)
        memcpy(&v, s[i].at, 8);
    if ((h.class == VIRTIO_NET_CTRL_GUEST_OFFLOADS) &&
        (!ioctl(((t_net *) dev->own)->tap, TUNSETOFFLOAD, tun_flags(v))))
      ack = VIRTIO_NET_OK;
    }
  if (s[nb - 1].in && s[nb - 1].len)
    s[nb - 1].at[0] = ack;
  return 1;
}

static void control(void *arg)
{
  t_net *n = (t_net *) arg;
  pthread_mutex_lock(&g_dev);
  vq_serve(&n->dev, &n->dev.q[2], ordered);
  pthread_mutex_unlock(&g_dev);
}

void net_add(int num, char *tap, uint8_t *mac, int plain)
{
  t_net *n = calloc(1, sizeof(t_net));
  struct virtio_net_config *c;
  char key[32];
  uint64_t feat, in, all;
  if (!n)
    KOUT("ERROR no memory");
  snprintf(n->ifname, sizeof(n->ifname), "%s", tap);
  snprintf(key, sizeof(key), "tap%d", num);
  n->tap = fd_kept(key);
  if (n->tap < 0)
    n->tap = tap_open(tap);
  fd_keep(key, n->tap);
  snprintf(key, sizeof(key), "vhost%d", num);
  n->vhost = fd_kept(key);
  if (n->vhost < 0)
    n->vhost = open("/dev/vhost-net", O_RDWR | O_CLOEXEC);
  if (n->vhost < 0)
    KOUT("ERROR /dev/vhost-net: %s", strerror(errno));
  fd_keep(key, n->vhost);
  vh(n, VHOST_GET_FEATURES, &feat, "VHOST_GET_FEATURES");
  n->up = 1;
  n->dev.name = n->ifname;
  n->dev.own = n;
  n->dev.type = 1;
  n->dev.nq = 3;
  n->dev.qsize = NET_QSIZE;
  n->dev.go = go;
  n->dev.stop = stop;
  /* what the guest may get unfinished: from a tap of our lans, always; a
     disk with no agent may forward by a driver of its own: its frames come
     finished and of the mtu, as on a cable */
  in = (1ULL << VIRTIO_NET_F_GUEST_CSUM) | (1ULL << VIRTIO_NET_F_GUEST_TSO4) |
       (1ULL << VIRTIO_NET_F_GUEST_TSO6) | (1ULL << VIRTIO_NET_F_GUEST_ECN) |
       (1ULL << VIRTIO_NET_F_GUEST_UFO);
  /* no host_ufo: that of old guests is cut by nobody but the host, no sniff
     takes it */
  all = (1ULL << VIRTIO_NET_F_CSUM) | (1ULL << VIRTIO_NET_F_HOST_TSO4) |
        (1ULL << VIRTIO_NET_F_HOST_TSO6) | (1ULL << VIRTIO_NET_F_HOST_ECN);
  if (!ioctl(n->tap, TUNSETOFFLOAD, TUN_F_CSUM | TUN_F_USO4 | TUN_F_USO6))
    {
    in |= (1ULL << F_USO4) | (1ULL << F_USO6);
    all |= 1ULL << F_HOST_USO;
    }
  if (!plain)
    all |= in | (1ULL << VIRTIO_NET_F_CTRL_GUEST_OFFLOADS);
  n->dev.offers = all | (1ULL << VIRTIO_NET_F_MAC) |
                  (1ULL << VIRTIO_NET_F_STATUS) |
                  (1ULL << VIRTIO_NET_F_CTRL_VQ) |
                  (feat & (1ULL << VIRTIO_NET_F_MRG_RXBUF));
  c = (struct virtio_net_config *) n->dev.cfg;
  memcpy(c->mac, mac, 6);
  c->status = 1;
  n->dev.cfg_len = sizeof(*c);
  virtio_add(&n->dev, 0x020000, ETH_UNIT + num);
  g_net[num] = n;
  loop_add(n->dev.q[2].kick, control, n);
}
