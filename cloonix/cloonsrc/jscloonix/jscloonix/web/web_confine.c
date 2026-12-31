/* web_confine.c — a webshark reads what guests send, with the dissectors of
 * wireshark: landlock and no_new_privs bound what one gone wrong could do.
 * Part of the GUI server TU; see web_common.h. */

#include "web_common.h"
#include <link.h>
#include <linux/landlock.h>
#include <sys/prctl.h>
#include <sys/syscall.h>

#define LL_READ (LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR)
#define LL_SOCK (LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_REMOVE_FILE)

/* a path this linux has not is no fault */
static int landlock_allow(int rules, const char *path, unsigned long long to)
{
    struct landlock_path_beneath_attr a;
    struct stat st;
    int ko;
    a.parent_fd = open(path, O_PATH | O_CLOEXEC);
    if (a.parent_fd < 0)
        return 0;
    if (!fstat(a.parent_fd, &st) && !S_ISDIR(st.st_mode))
        to &= ~LANDLOCK_ACCESS_FS_READ_DIR;
    a.allowed_access = to;
    ko = (int) syscall(SYS_landlock_add_rule, rules, LANDLOCK_RULE_PATH_BENEATH,
                       &a, 0);
    close(a.parent_fd);
    return ko;
}

/* The directories of the loader and of the libraries of this process, which
   are those of webshark, compiled and installed with it: in cloonfs, in the
   root of a toy, or those of a distro. */
#define LIB_DIRS 6
static char g_lib_dir[LIB_DIRS][512];

static int lib_dir(struct dl_phdr_info *info, size_t size, void *nb)
{
    const char *name = info->dlpi_name, *end = name ? strrchr(name, '/') : NULL;
    size_t len = end ? (size_t) (end - name) : 0;
    int i;
    (void) size;
    if ((!len) || (name[0] != '/') || (len >= sizeof(g_lib_dir[0])))
        return 0;
    for (i = 0; i < *(int *) nb; i++)
        if (!strncmp(g_lib_dir[i], name, len) && !g_lib_dir[i][len])
            return 0;
    if (i == LIB_DIRS)
        return 0;
    memcpy(g_lib_dir[i], name, len);
    g_lib_dir[i][len] = 0;
    *(int *) nb = i + 1;
    return 0;
}

/* before the fork: it takes the lock of the loader */
static void webshark_libs(void)
{
    static pthread_mutex_t once = PTHREAD_MUTEX_INITIALIZER;
    static int nb;
    pthread_mutex_lock(&once);
    if (!nb)
        dl_iterate_phdr(lib_dir, &nb);
    pthread_mutex_unlock(&once);
}

/* In the child before its exec, async-signal-safe calls only: it reads its
   programs and the captures of the net, no other file of the user; it makes
   and removes its socket beside them and writes no file, web_save.c does; it
   starts no program of the host, no suid, no tcp, no abstract socket, and
   signals nobody. 0, also with a kernel before 5.13, which has no landlock,
   or the errno of what failed. */
static int webshark_confine(void)
{
    static const char *read_too[] = {"/dev/null", "/dev/urandom",
        "/etc/localtime", "/usr/share/zoneinfo", "/proc/sys/fs"};
    /* the rights on files of each version of landlock, 1 to 5 */
    static const int bits[] = {13, 14, 15, 15, 16};
    struct { unsigned long long fs, net, scoped; } what = { 0, 3, 3 };
    unsigned long long run = LL_READ | LANDLOCK_ACCESS_FS_EXECUTE;
    size_t i;
    int rules, abi, ko;
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
        return errno;
    abi = (int) syscall(SYS_landlock_create_ruleset, NULL, 0,
                        LANDLOCK_CREATE_RULESET_VERSION);
    if (abi < 1)
        return 0;
    what.fs = (1ULL << bits[(abi < 5) ? abi - 1 : 4]) - 1;
    rules = (int) syscall(SYS_landlock_create_ruleset, &what,
                          (abi < 4) ? 8 : (abi < 6) ? 16 : 24, 0);
    if (rules < 0)
        return errno;
    ko = landlock_allow(rules, g_www_dir, run) ||
         landlock_allow(rules, g_snf_dir, LL_READ | LL_SOCK);
    for (i = 0; (!ko) && (i < LIB_DIRS) && g_lib_dir[i][0]; i++)
        ko = landlock_allow(rules, g_lib_dir[i], run);
    for (i = 0; (!ko) && (i < sizeof(read_too) / sizeof(read_too[0])); i++)
        ko = landlock_allow(rules, read_too[i], LL_READ);
    if ((!ko) && (!syscall(SYS_landlock_restrict_self, rules, 0)))
        errno = 0;
    ko = errno;
    close(rules);
    return ko;
}
