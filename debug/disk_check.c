/* What cloonix-kvm does of a disk, with no kvm: image.c, ext4.c and boot.c.
   Built and run by check_disk.py:
     disk_check full <raw> <new>   the host has no room left for the next
                                   block of refcounts
     disk_check cut <raw> <new>    the host stopped: an entry of the tables
                                   kept, the end of the file lost
     disk_check order <raw> <new>  a cluster copied from the disk under, in
                                   the file before the entry that names it
     disk_check save <raw> <new>   copies of a disk that threads write, each
                                   the disk of one instant
     disk_check zero <raw> <new>   what a guest gives back, over a disk under
     disk_check room <raw> <new>   a write of a guest that waits for room
     disk_check held <raw> <new>   a disk in use, opened once more
     disk_check packed <raw> <image>  compressed clusters, read by threads
     disk_check open <image>       is it opened, with what it names under it
     disk_check menu <image>       the kernel line, the initrd it starts with */
#define _GNU_SOURCE
#include <libgen.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/mount.h>
#include <sys/resource.h>
static int synced(int fd);
#define fdatasync synced
#include "image.c"
#include "boot.c"
static void room_made(void);
#define sleep(s) room_made()
#include "v_blk.c"

#define PIECE 65536
#define MEM (64 << 20)

char *g_name = "disk_check";
uint8_t *g_ram;
uint64_t g_ram_len = MEM, g_low = MEM, g_high;
int g_cpus = 1;
static char g_why[2 * PATH_MAX];
static uint8_t g_piece[PIECE];

void kvm_say(const char *file, const char *fct, int line, const char *fmt, ...)
{
  va_list ap;
  (void) file;
  (void) fct;
  (void) line;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  printf("\n");
}

void kvm_exit(int status)
{
  fflush(stdout);
  _exit(status);
}

int fd_kept(const char *key)
{
  (void) key;
  return -1;
}

void fd_keep(const char *key, int fd)
{
  (void) key;
  (void) fd;
}

void *ram(uint64_t gpa, uint64_t len)
{
  return ((gpa < MEM) && (len <= MEM - gpa)) ? g_ram + gpa : NULL;
}

uint64_t acpi_tables(void)
{
  return ACPI_AT;
}

void cpus_go(uint64_t entry, uint64_t params, uint64_t cr3)
{
  struct boot_params *bp = ram(params, sizeof(*bp));
  uint8_t *p = ram(bp->hdr.ramdisk_image, bp->hdr.ramdisk_size);
  uint32_t i;
  (void) entry;
  (void) cr3;
  printf("%s|", (char *) ram(bp->hdr.cmd_line_ptr, 1));
  for (i = 0; i < bp->hdr.ramdisk_size; i++)
    putchar(p[i] ? p[i] : '.');
  printf("\n");
}

static t_image *opened(char *path, int rw)
{
  t_image *img = image_open(path, -1, rw, rw, g_why, sizeof(g_why));
  if (!img)
    printf("%s\n", g_why);
  return img;
}

/* an empty qcow2 of the size of raw, open */
static t_image *new_disk(char *raw, char *path)
{
  t_image *from = opened(raw, 0), *img;
  if ((!from) || image_save(from, path, g_why, sizeof(g_why)) ||
      (!(img = opened(path, 1))))
    {
    printf("%s\n", g_why);
    exit(1);
    }
  return img;
}

static int put(t_image *img, int at, int c)
{
  memset(g_piece, c, PIECE);
  return image_write(img, (uint64_t) at * PIECE, g_piece, PIECE);
}

static int got(t_image *img, int at)
{
  if (image_read(img, (uint64_t) at * PIECE, g_piece, PIECE))
    return -1;
  return g_piece[PIECE / 2];
}

/* what a sync finds in the file: the last cluster, the entry of the first */
static int synced(int fd)
{
  struct stat st;
  uint64_t l1, l2 = 0;
  uint8_t c = 0;
  if (fstat(fd, &st) || whole_read(fd, &l1, 8, 3 * PIECE) ||
      whole_read(fd, &l2, 8, be64toh(l1) & WHERE) ||
      whole_read(fd, &c, 1, st.st_size - PIECE + 100))
    return -1;
  printf("synced with %d in the file, %s entry, ", c, l2 ? "an" : "no");
  return 0;
}

static void order(t_image *img, char *raw)
{
  img->under = opened(raw, 0);
  memset(g_piece, 5, PIECE);
  if ((!img->under) || pwrite(open(raw, O_WRONLY), g_piece, PIECE, 0) < 0 ||
      image_write(img, 4096, "x", 1))
    return;
  printf("then %d around the byte\n", got(img, 0));
}

/* what v_blk.c asks of the rest of the machine */
void virtio_add(t_vdev *d, uint32_t c, int u) { (void) d; (void) c; (void) u; }
void vq_give(t_vq *q, int h, uint32_t l) { (void) q; (void) h; (void) l; }
void vq_irq(t_vdev *d, t_vq *q) { (void) d; (void) q; }
int vq_waits(t_vq *q) { (void) q; return 0; }
uint64_t vq_rung(t_vq *q) { (void) q; return 0; }
uint64_t now_us(void) { return 0; }
void stats_step(int step) { (void) step; }
int vq_take(t_vq *q, t_seg *s, int *n) { (void) q; (void) s; (void) n; return -1; }
void thread_go(const char *n, void *(*f)(void *), void *a)
{
  (void) n;
  (void) f;
  (void) a;
}

/* the file-system of the test, <new> on a tmpfs of its own, grows at the third
   try; or the driver is reset */
static char *g_grows;
static int g_tries;
static t_vq g_queue = { .on = 1, .last = 7 };

static void room_made(void)
{
  if (++g_tries < 3)
    return;
  if (!g_grows)
    g_queue.last = 0;
  else if (mount(NULL, g_grows, NULL, MS_REMOUNT, "size=8m"))
    printf("the tmpfs does not grow: %s\n", strerror(errno));
}

static int guest_writes(t_blk *b, int at, int c)
{
  struct virtio_blk_outhdr h = { .type = VIRTIO_BLK_T_OUT,
                                 .sector = (uint64_t) at * PIECE / SECTOR };
  uint8_t status = 77;
  t_seg s[4] = { { (uint8_t *) &h, sizeof(h), 0 }, { g_piece, 4096, 0 },
                 { g_piece + 4096, PIECE - 4096, 0 }, { &status, 1, 1 } };
  memset(g_piece, c, PIECE);
  return request(b, &g_queue, s, 4) ? status : -1;
}

static void room(t_image *img, char *path)
{
  t_blk b = { .img = img, .serial = "disk0" };
  int i, bad = 0, right = 0;
  g_grows = dirname(strdup(path));
  for (i = 0; i < 40; i++)
    bad += (guest_writes(&b, i, i + 1) != VIRTIO_BLK_S_OK);
  for (i = 0; i < 40; i++)
    right += (got(img, i) == i + 1);
  printf("%d tries, %d refused, %d right\n", g_tries, bad, right);
  g_grows = NULL;
  g_tries = 0;
  for (i = 40; (i < 256) && (guest_writes(&b, i, 9) == VIRTIO_BLK_S_OK); i++)
    ;
  printf("a reset while it waits: %d tries, %d held\n", g_tries, b.held);
}

/* The copies of a save. Four writers, each alone on its blocks, each step begun
   when the one before is over: 0 writes runs as a journal does, or zeros; 1
   and 2 scatter blocks in the clusters of each other; 3 writes clusters and
   gives them back. A block written holds the number of its step. */
#define BLOCK 4096
#define PER (PIECE / BLOCK)
/* the first block of the writer 3 */
#define LAST ((3 * g_part / PER + 1) * PER)
#define WRITERS 4
#define STEPS 40000
#define COPIES 8
typedef struct t_step { uint32_t at, len, val; uint64_t start, end; } t_step;
static t_step g_step[WRITERS][STEPS + 2];
static uint32_t g_done[WRITERS], g_part, *g_was;
static uint64_t g_tick;
static int g_stop;
static t_image *g_img;

static uint64_t tick(void)
{
  return __atomic_add_fetch(&g_tick, 1, __ATOMIC_SEQ_CST);
}

static void *writer(void *arg)
{
  static uint8_t mine[STEPS];
  int id = (int) (intptr_t) arg, bad;
  uint32_t b[64 * BLOCK / 4], s, i, r, at = 0;
  unsigned seed = id + 1;
  for (s = 1; (s <= STEPS) && (!__atomic_load_n(&g_stop, __ATOMIC_SEQ_CST)); s++)
    {
    t_step *h = &g_step[id][s];
    struct iovec v[2] = { { b, 512 }, { (uint8_t *) b + 512, 0 } };
    r = rand_r(&seed);
    h->len = (id == 0) ? 1 + r % 64 : (id == 3) ? PER : 1;
    if ((id == 0) && (at + h->len > g_part))
      at = 0;
    h->at = (id == 0) ? at : (id == 3) ? LAST + r % 40 * PER :
                                        g_part + r % g_part * 2 + id - 1;
    at += h->len;
    r = rand_r(&seed) % 4;
    h->val = ((!r) && ((id == 0) || ((id == 3) && mine[h->at / PER]))) ? 0 : s;
    if (id == 3)
      mine[h->at / PER] = 1;
    for (i = 0; i < h->len * BLOCK / 4; i++)
      b[i] = s;
    v[1].iov_len = h->len * BLOCK - 512;
    h->start = tick();
    bad = h->val ? image_io(g_img, 1, (uint64_t) h->at * BLOCK, v, 2) :
                   image_zero(g_img, (uint64_t) h->at * BLOCK,
                              (uint64_t) h->len * BLOCK, id == 0);
    if (bad || ((s % 7 == 0) && image_flush(g_img)))
      printf("a write refused: %s\n", strerror(errno));
    __atomic_store_n(&h->end, tick(), __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_done[id], s, __ATOMIC_SEQ_CST);
    }
  return NULL;
}

/* the first number of each block, -1 for one that is not whole */
static uint32_t *blocks_of(t_image *img, uint32_t nb)
{
  uint32_t b[BLOCK / 4], *is = malloc(nb * 4), i, k;
  for (i = 0; i < nb; i++)
    {
    if (image_read(img, (uint64_t) i * BLOCK, b, BLOCK))
      b[0] = -1;
    is[i] = b[0];
    for (k = 1; k < BLOCK / 4; k++)
      if (b[k] != b[0])
        is[i] = -1;
    }
  return is;
}

/* The copy is, for each writer, the disk after one of its steps, no earlier
   than those over before the save; and one instant exists for the four. */
static int one_instant(char *path, uint32_t *before, uint32_t nb)
{
  t_image *img = opened(path, 0);
  uint32_t *is, *want = malloc(nb * 4), s, i, done, first, last, wrong;
  uint64_t from = 0, to = -1;
  int id, right = 1;
  if (!img)
    return 0;
  is = blocks_of(img, nb);
  close(img->fd);
  memcpy(want, g_was, nb * 4);
  for (id = 0; id < WRITERS; id++)
    {
    done = __atomic_load_n(&g_done[id], __ATOMIC_SEQ_CST);
    first = last = wrong = 0;
    for (i = 0; i < nb; i++)
      if ((id == 0) ? (i < g_part) : (id == 3) ? (i >= LAST) :
          ((i >= g_part) && (i < 3 * g_part) && ((i - g_part) % 2 == id - 1u)))
        wrong += (want[i] != is[i]);
    for (s = 1; s <= done; s++)
      {
      t_step *h = &g_step[id][s];
      for (i = h->at; i < h->at + h->len; i++)
        {
        wrong -= (want[i] != is[i]);
        want[i] = h->val;
        wrong += (want[i] != is[i]);
        }
      if ((s >= before[id]) && (!wrong))
        {
        first = first ? first : s;
        last = s;
        }
      }
    right &= (first > 0);
    if (g_step[id][first].start > from)
      from = g_step[id][first].start;
    if ((last < done) && (g_step[id][last + 1].end < to))
      to = g_step[id][last + 1].end;
    }
  free(is);
  free(want);
  return right && (from < to);
}

static void save(t_image *img, char *raw, char *path)
{
  uint32_t nb = image_size(img) / BLOCK, before[WRITERS];
  char copy[PATH_MAX];
  pthread_t t[WRITERS];
  int i, id, fd = open(raw, O_WRONLY), right = 0;
  uint32_t b[BLOCK / 4];
  /* the disk under: a block in five of zeros, a number in the others */
  for (i = 0; i < (int) nb; i++)
    {
    for (id = 0; id < BLOCK / 4; id++)
      b[id] = (i % 5) ? STEPS + i : 0;
    if (pwrite(fd, b, BLOCK, (off_t) i * BLOCK) != BLOCK)
      return;
    }
  close(fd);
  g_img = img;
  g_part = nb / 5;
  img->under = opened(raw, 0);
  img->keep = 0;
  g_was = blocks_of(img, nb);
  for (id = 0; id < WRITERS; id++)
    pthread_create(&t[id], NULL, writer, (void *) (intptr_t) id);
  for (i = 0; i <= COPIES; i++)
    {
    usleep(50000);
    /* the last one of a disk at rest */
    __atomic_store_n(&g_stop, i == COPIES, __ATOMIC_SEQ_CST);
    for (id = 0; (i == COPIES) && (id < WRITERS); id++)
      pthread_join(t[id], NULL);
    for (id = 0; id < WRITERS; id++)
      before[id] = __atomic_load_n(&g_done[id], __ATOMIC_SEQ_CST);
    snprintf(copy, sizeof(copy), "%s.%d", path, i);
    if (image_save(img, copy, g_why, sizeof(g_why)))
      printf("%s\n", g_why);
    usleep(20000);
    right += one_instant(copy, before, nb);
    unlink(copy);
    }
  printf("%d of %d, %s\n", right, COPIES + 1,
         (g_done[1] > 1000) ? "written meanwhile" : "too few writes");
}

static long kept(int fd)
{
  struct stat st;
  return fstat(fd, &st) ? 0 : st.st_blocks * 512 / PIECE;
}

static void zero(t_image *img, char *raw)
{
  uint64_t e = 0;
  long was, is, under;
  int i, fd = open(raw, O_RDWR);
  img->keep = 0;
  memset(g_piece, 5, PIECE);
  for (i = 0; i < 8; i++)
    if (pwrite(fd, g_piece, PIECE, i * PIECE) != PIECE)
      return;
  img->under = opened(raw, 0);
  for (i = 0; i < 5; i++)
    put(img, i, i + 11);
  was = kept(img->fd);
  under = kept(fd);
  /* from the middle of the first to the fourth, then two of the disk under */
  image_zero(img, 4096, 4 * PIECE - 4096, 0);
  is = kept(img->fd);
  image_zero(img, 5 * PIECE, PIECE, 0);
  image_zero(img, 6 * PIECE, PIECE, 1);
  for (i = 0; i < 8; i++)
    printf("%d ", got(img, i));
  printf("%ld back, ", was - is);
  /* one that a copy reads yet */
  entry_get(img, 4 * PIECE, &e);
  img->frozen = img->end;
  image_zero(img, 4 * PIECE, PIECE, 0);
  if (pread(img->fd, g_piece, PIECE, e & WHERE) != PIECE)
    return;
  printf("%d for the copy, ", g_piece[0]);
  printf("%d for the guest, ", got(img, 4));
  img->frozen = 0;
  /* a part of one, zeros asked */
  image_zero(img, 4096, 4096, 1);
  image_read(img, 0, g_piece, PIECE);
  printf("%d %d %d, ", g_piece[4095], g_piece[4096], g_piece[8192]);
  for (i = is = 0; i < 8; i++)
    is += (pread(fd, g_piece, PIECE, i * PIECE) == PIECE) && (g_piece[9] == 5);
  printf("%ld under, %s\n", is, (kept(fd) == under) ? "whole" : "with holes");
}

static void full(t_image *img, char *path)
{
  /* what one block of refcounts counts */
  struct rlimit lim = { 32768ULL * PIECE, 32768ULL * PIECE };
  int i, done = 0, right = 0;
  img->end = lim.rlim_cur - 4 * PIECE;
  signal(SIGXFSZ, SIG_IGN);
  setrlimit(RLIMIT_FSIZE, &lim);
  for (i = 0; i < 12; i++)
    done += !put(img, i, i + 1);
  close(img->fd);
  img = opened(path, 1);
  for (i = 0; img && (i < done); i++)
    right += (got(img, i) == i + 1);
  printf("%d written, %d read again\n", done, right);
}

static void cut(t_image *img, char *path)
{
  uint64_t end;
  put(img, 0, 1);
  put(img, 1, 2);
  end = img->end;
  close(img->fd);
  if (truncate(path, end - PIECE) || (!(img = opened(path, 1))))
    return;
  put(img, 2, 3);
  put(img, 1, 4);
  printf("%d %d %d\n", got(img, 0), got(img, 1), got(img, 2));
}

static void held(t_image *img, char *raw, char *path)
{
  int i;
  for (i = 0; i < 2; i++)
    printf("%s, ", opened(path, i) ? "opened" : "refused");
  close(img->fd);
  printf("%s, ", opened(path, 0) ? "opened" : "refused");
  printf("%s, ", opened(path, 0) ? "opened" : "refused");
  printf("%s\n", opened(raw, 0) ? "opened" : "refused");
}

/* odd pieces of a disk of compressed clusters, against its raw */
static t_image *g_packed;
static int g_packed_raw, g_packed_nb, g_packed_bad;

static void *packed_read_all(void *arg)
{
  static const uint32_t step[3] = { 131072, 4096, 70001 };
  uint32_t len = step[(intptr_t) arg];
  uint8_t *is = malloc(len), *want = malloc(len);
  uint64_t off;
  if ((!is) || (!want))
    exit(1);
  for (off = 0; off + len <= g_packed->size; off += len)
    {
    __atomic_add_fetch(&g_packed_nb, 1, __ATOMIC_SEQ_CST);
    if (whole_read(g_packed_raw, want, len, off) ||
        image_read(g_packed, off, is, len) || memcmp(is, want, len))
      __atomic_add_fetch(&g_packed_bad, 1, __ATOMIC_SEQ_CST);
    }
  free(is);
  free(want);
  return NULL;
}

static void packed(char *raw, char *path)
{
  pthread_t t[3];
  intptr_t i;
  g_packed = opened(path, 0);
  g_packed_raw = open(raw, O_RDONLY);
  if ((!g_packed) || (g_packed_raw < 0))
    return;
  for (i = 0; i < 3; i++)
    pthread_create(&t[i], NULL, packed_read_all, (void *) i);
  for (i = 0; i < 3; i++)
    pthread_join(t[i], NULL);
  printf("%d read, %d not right\n", g_packed_nb, g_packed_bad);
}

int main(int argc, char **argv)
{
  t_image *img;
  if ((argc == 3) && (!strcmp(argv[1], "menu")))
    {
    g_ram = calloc(1, MEM);
    img = opened(argv[2], 0);
    if (g_ram && img)
      boot_linux(img);
    return 0;
    }
  if ((argc == 3) && (!strcmp(argv[1], "open")))
    {
    if (opened(argv[2], 0))
      printf("opened\n");
    return 0;
    }
  if (argc != 4)
    return 1;
  if (!strcmp(argv[1], "packed"))
    {
    packed(argv[2], argv[3]);
    return 0;
    }
  img = new_disk(argv[2], argv[3]);
  if (!strcmp(argv[1], "full"))
    full(img, argv[3]);
  else if (!strcmp(argv[1], "cut"))
    cut(img, argv[3]);
  else if (!strcmp(argv[1], "order"))
    order(img, argv[2]);
  else if (!strcmp(argv[1], "zero"))
    zero(img, argv[2]);
  else if (!strcmp(argv[1], "save"))
    save(img, argv[2], argv[3]);
  else if (!strcmp(argv[1], "room"))
    room(img, argv[3]);
  else
    held(img, argv[2], argv[3]);
  return 0;
}
