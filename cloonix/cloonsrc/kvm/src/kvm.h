/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef KVM_H
#define KVM_H
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include <linux/kvm.h>

/* a KERR line of the net, on stderr and in the syslog */
#define KERR(format, a...) kvm_say(__FILE__, __FUNCTION__, __LINE__, format, ## a)
/* the same, and the end */
#define KOUT(format, a...) \
  do { KERR(format, ## a); kvm_exit(255); } while (0)
/* the end, its status the last line of its log */
void kvm_exit(int status) __attribute__((noreturn));
void kvm_say(const char *file, const char *fct, int line, const char *fmt, ...)
  __attribute__((format(printf, 4, 5)));

/* a line, whole, on stderr and in the syslog; no lock */
void log_line(const char *txt);

/* jail.c: what is left to the program from there; a refusal is told */
void jail(void);
void jail_told(void);

/* stats.c: what is counted */
uint64_t now_us(void);
enum { step_start, step_open, step_kernel, step_run, step_disk, step_agent,
       STEPS };
#define STEP_NAMES { "", "open_ms", "kernel_ms", "run_ms", "disk_ms", \
                     "agent_ms" }
void stats_step(int step);
void stats_open(const char *order);
void stats_beat(void);
void stats_end(void);
void stats_line(const char *who, int nb);
void stats_put(const char *what, uint64_t v);
void cpu_stats(void);
void virtio_stats(void);
void ports_stats(void);

/* kvm.c: the machine */
#define CPUS_MAX 255
#define ETHS_MAX 32
#define PORTS_MAX 4
extern int g_kvm, g_vm, g_cpus, g_uid, g_gid;
extern char *g_name;
extern pthread_mutex_t g_dev;          /* the devices, one access at a time */
void machine_reset(void) __attribute__((noreturn));
void machine_off(void) __attribute__((noreturn));
/* an fd that the machine keeps over its resets, -1 when there is none */
int  fd_kept(const char *key);
void fd_keep(const char *key, int fd);
/* a thread of its own, named */
void thread_go(const char *name, void *(*fn)(void *), void *arg);

/* the memory of the guest: below 3 GB, the rest from 4 GB */
#define LOW_MAX   0xC0000000ULL
#define HIGH_BASE 0x100000000ULL
extern uint8_t *g_ram;
extern uint64_t g_ram_len, g_low, g_high;
void ram_init(uint64_t len);
/* len bytes at gpa, NULL when they are not all memory */
void *ram(uint64_t gpa, uint64_t len);

/* cpu.c */
void cpu_init(void);
void cpus_go(uint64_t entry, uint64_t boot_params, uint64_t cr3);

/* boot.c: a kernel, its initrd and its line, in memory; ends in cpus_go() */
typedef struct t_image t_image;
void boot_linux(t_image *img);
int  boot_read(t_image *img, uint64_t off, void *buf, uint32_t len);
/* acpi.c: the tables, the address of the first */
#define ACPI_AT    0xE0000
#define PM_EVT     0x600
#define PM_CNT     0x604
#define RESET_PORT 0xCF9
uint64_t acpi_tables(void);

/* legacy.c: the ports of a pc, the serial line on stdin and stdout */
void legacy_init(void);
void pio(int port, int out, int size, uint8_t *data);
void irq_line(int gsi, int level);

/* pci.c */
#define MMIO_BASE 0xC0000000ULL
#define MMIO_END  0xFEBFFFFFULL
#define BAR_LEN   0x10000
#define VECTORS   16
struct t_vdev;
typedef struct t_pci {
  uint8_t cfg[256];
  int nb;
  int vec_irq[VECTORS];                /* an eventfd each */
  int vec_on[VECTORS];
  uint32_t table[VECTORS][4];
  struct t_vdev *dev;
} t_pci;
void pci_init(void);
/* the units of the bus, 8 for a slot: the next slot free, or the eths */
#define NEXT_SLOT -1
#define ETH_UNIT 128
void pci_add(struct t_vdev *dev, uint32_t class_code, int unit);
void pci_vector(t_pci *pci, int v);
/* the device i of the bus, NULL past the last */
struct t_vdev *pci_dev(int i);
void pci_conf(int port, int out, int size, uint8_t *data);
void mmio(uint64_t addr, int out, int size, uint8_t *data);

/* virtio.c: virtio over pci, 1.0 only */
#define QUEUES_MAX 12
/* as many as linux puts in one table: a pipe of 1 MB spliced to a port has 256 */
#define SEGS_MAX 1024
typedef struct t_seg { uint8_t *at; uint32_t len; int in; } t_seg;
typedef struct t_vq {
  uint32_t num;
  int on, vector, kick, event;
  int nb;                              /* among those of its device */
  const char *name;                    /* of the device */
  uint64_t desc, avail, used;          /* addresses in the guest */
  struct vring_desc *d;
  struct vring_avail *a;
  struct vring_used *u;
  uint16_t last;                       /* the next to take */
  uint16_t told;                       /* used idx at the last interrupt */
  uint64_t due;                        /* of an interrupt held, in us */
  pthread_mutex_t lock;
  /* counted: its doorbell, the times it was looked at, the chains taken, the
     times all were waiting; the interrupts, those the driver did not want; the
     bytes; the time of its thread */
  struct { uint64_t kicks, turns, chains, full, irqs, spared, to_guest,
                    from_guest, busy_us; } n;
} t_vq;
typedef struct t_vdev {
  const char *name;
  int type;                            /* of virtio */
  uint64_t offers, takes;
  int nq, qsize, status, gen, cfg_vector;
  uint32_t sel_offer, sel_take;
  int sel_q;
  uint8_t cfg[136];
  int cfg_len;
  int isr;
  t_vq q[QUEUES_MAX];
  t_pci pci;
  void *own;
  void (*go)(struct t_vdev *dev);      /* its driver is ready; may be NULL */
  void (*stop)(struct t_vdev *dev);    /* it resets it; may be NULL */
  /* it writes in its config; may be NULL */
  void (*cfg_out)(struct t_vdev *dev, uint32_t at, int size, uint8_t *data);
} t_vdev;
void virtio_add(t_vdev *dev, uint32_t class_code, int unit);
void virtio_io(t_vdev *dev, uint32_t at, int out, int size, uint8_t *data);
/* its doorbells are at another port, 0 nowhere */
void virtio_moved(t_vdev *dev, uint16_t from, uint16_t to);
/* the config changed: its generation, its interrupt */
void virtio_cfg_told(t_vdev *dev);
/* its doorbell read: how many times it was rung */
uint64_t vq_rung(t_vq *q);
/* A queue, its lock held: the next chain, its segments, -1 when none waits;
   a chain given back, len bytes written in it; the interrupt of those given,
   when the driver wants it; before a sleep, 1 when more came meanwhile. */
int  vq_take(t_vq *q, t_seg *seg, int *nb);
void vq_give(t_vq *q, int head, uint32_t len);
void vq_irq(t_vdev *dev, t_vq *q);
int  vq_waits(t_vq *q);
/* A bell answered: all that waits, a chain after the other given to one, that
   says the bytes it wrote for the guest. */
typedef uint32_t t_serve(t_vdev *dev, t_seg *s, int nb);
void vq_serve(t_vdev *dev, t_vq *q, t_serve *one);

/* the devices */
void blk_add(t_image *img, int ro, char *serial);
void net_add(int num, char *tap, uint8_t *mac, int plain);
/* the cable of an eth: 0, or -1 and errno */
int  net_link(int num, int up);
void net_stop_all(void);
void port_add(char *name, char *path);
void ports_init(void);
void ports_keep(void);
void rng_add(void);
/* the screen, its page of vnc on path; its keyboard, its mouse */
void screen_add(char *path);
void input_add(void);
void input_key(int scan, int down);
void input_mouse(int buttons, int x, int y, int wide, int high);
/* a unix socket for calls, the same one over the resets */
int  listen_at(char *path, const char *key);
/* the loop of what is slow: a callback for an fd that can be read */
void loop_add(int fd, void (*fn)(void *arg), void *arg);
void loop_del(int fd);
/* 1: what comes and its end; 0: its end only; -1: neither */
void loop_in(int fd, int on);
void loop_out(int fd, int on);
void loop_run(void) __attribute__((noreturn));

/* image.c: a disk, qcow2 or raw */
/* fd: path opened already, -1 when not; keep: flushed */
t_image *image_open(char *path, int fd, int rw, int keep, char *why, int len);
uint64_t image_size(t_image *img);
/* a cluster, what is given back at a time */
uint32_t image_grain(t_image *img);
int  image_read(t_image *img, uint64_t off, void *buf, uint32_t len);
/* the buffers of one request, that this empties */
struct iovec;
int  image_io(t_image *img, int out, uint64_t off, struct iovec *v, int nb);
/* len bytes of no use any more, their place given back to the host; must:
   they are read as zeros from there */
int  image_zero(t_image *img, uint64_t off, uint64_t len, int must);
int  image_flush(t_image *img);
/* a whole copy, as the disk is now, the guest goes on; 0 or -1 and why */
int  image_save(t_image *img, char *path, char *why, int len);

/* inflate.c: len bytes out of a deflate of in_len bytes at most, 0 or -1 */
int  inflated(const uint8_t *in, uint32_t in_len, uint8_t *out, uint32_t len);

/* the words of a file-system, the low byte first */
static inline uint32_t g16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static inline uint32_t g32(const uint8_t *p)
{
  return g16(p) | (g16(p + 2) << 16);
}

/* no file larger than the memory is read at a start */
#define FILE_MAX (g_ram_len < (1ULL << 30) ? g_ram_len : (1ULL << 30))

/* ext4.c: the files of an ext2, 3 or 4 at off */
typedef struct t_ext4 t_ext4;
t_ext4 *ext4_open(t_image *img, uint64_t off);
/* The whole file and its length, a zero after it; NULL when it is not there.
   With room, that says where len bytes go: no zero after it, its length known
   even when room says nowhere. */
typedef uint8_t *t_room(uint64_t len);
uint8_t *ext4_file(t_ext4 *fs, const char *path, uint64_t *len, t_room *room);
/* ls called with each name of a directory */
void ext4_list(t_ext4 *fs, const char *path,
               void (*ls)(void *arg, const char *name), void *arg);
void ext4_close(t_ext4 *fs);

/* vfat.c: the same of a vfat */
typedef struct t_vfat t_vfat;
t_vfat *vfat_open(t_image *img, uint64_t off);
uint8_t *vfat_file(t_vfat *fs, const char *path, uint64_t *len, t_room *room);
void vfat_list(t_vfat *fs, const char *path,
               void (*ls)(void *arg, const char *name), void *arg);
void vfat_close(t_vfat *fs);

/* order.c: the socket of the orders */
void order_init(char *path, t_image *root);
void order_event(const char *what);
void order_save_wait(void);
void order_keep(void);
#endif
