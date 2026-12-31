/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/un.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <dirent.h>
#include <linux/loop.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <termios.h>
#include <pty.h>
#include <sys/mman.h>

#include "io_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "system_callers.h"
#include "utils_cmd_line_maker.h"
#include "file_read_write.h"


int my_mkdir(char *dst_dir, int wr_all)
{
  int result;
  struct stat stat_file;
  if (wr_all)
    result = mkdir(dst_dir, 0777);
  else
    result = mkdir(dst_dir, 0700);
  if (result)
    {
    if (errno != EEXIST)
      KERR("ERROR mkdir %s: %s", dst_dir, strerror(errno));
    else
      {
      if (stat(dst_dir, &stat_file))
        KERR("ERROR stat %s: %s", dst_dir, strerror(errno));
      else if (!S_ISDIR(stat_file.st_mode))
        {
        KERR("WARNING %s is not a directory, replaced", dst_dir);
        unlink(dst_dir);
        result = mkdir(dst_dir, 0777);
        if (result)
          KERR("ERROR mkdir %s: %s", dst_dir, strerror(errno));
        }
      else
        result = 0;
      }
    }
  return result;
}

void mk_cnt_dir(void)
{
  my_mkdir(utils_get_cnt_dir(), 1);
}

/* MEM_DIRS emptied in mem, linked from the work dir */
void mk_mem_dirs(char *mem)
{
  static const char *dirs[] = MEM_DIRS;
  char err[MAX_PATH_LEN];
  char dir[MAX_PATH_LEN+MAX_NAME_LEN];
  char lnk[MAX_PATH_LEN+MAX_NAME_LEN];
  int i;
  for (i = 0; dirs[i]; i++)
    {
    snprintf(dir, sizeof(dir), "%s/%s", mem, dirs[i]);
    snprintf(lnk, sizeof(lnk), "%s/%s", cfg_get_root_work(), dirs[i]);
    if (rm_tree(dir, err))
      KERR("ERROR %s", err);
    my_mkdir(dir, strcmp(dirs[i], SOCK_DIR) != 0);
    if (symlink(dir, lnk))
      {
      printf("\nERROR symlink %s to %s: %s\n\n", lnk, dir, strerror(errno));
      KOUT("ERROR symlink %s to %s: %s", lnk, dir, strerror(errno));
      }
    }
}

int mk_machine_dirs(char *name, int vm_id)
{
  char err[MAX_PRINT_LEN];
  char conf[MAX_PATH_LEN], umid[MAX_PATH_LEN], path[MAX_PATH_LEN];
  snprintf(conf, sizeof(conf), "%s/%s", cfg_get_work_vm(vm_id), DIR_CONF);
  snprintf(umid, sizeof(umid), "%s/%s", cfg_get_work_vm(vm_id), DIR_UMID);
  if (my_mkdir(cfg_get_work_vm(vm_id), 0) || my_mkdir(conf, 0) ||
      my_mkdir(utils_dir_conf_tmp(vm_id), 0) ||
      my_mkdir(utils_get_disks_path_name(vm_id), 0) || my_mkdir(umid, 0))
    return -1;
  snprintf(path, sizeof(path), "%s/%s", cfg_get_work_vm(vm_id),
           CLOONIX_FILE_NAME);
  if (write_whole_file(path, name, strlen(name) + 1, err))
    KERR("%s", err);
  return 0;
}

void rm_work_dir(char *dir)
{
  char err[MAX_PATH_LEN];
  if (rm_tree(dir, err))
    KERR("WARNING %s could not be erased: %s", dir, err);
}

int rm_machine_dirs(int vm_id, char *err)
{
  int i, result = 0;
  char dir[MAX_PATH_LEN];
  char pth[MAX_PATH_LEN+MAX_NAME_LEN];
  char *sock[4];
  DIR *dirptr;
  struct dirent *ent;
  int maxlenpth = MAX_PATH_LEN+MAX_NAME_LEN;
  strcpy(err, "NO_ERROR\n");
  sock[0] = utils_get_order_path(vm_id);
  sock[1] = utils_get_qga_path(vm_id);
  sock[2] = utils_get_qbackdoor_path(vm_id);
  sock[3] = utils_get_vnc_path(vm_id);
  for (i = 0; i < 4; i++)
    if (unlink(sock[i]) && (errno != ENOENT))
      KERR("WARNING the socket %s of a removed kvm stays: %s", sock[i],
           strerror(errno));
  snprintf(dir, sizeof(dir),"%s", cfg_get_work_vm(vm_id));
  dirptr = opendir(dir);
  if (dirptr)
    {
    while ((result == 0) && ((ent = readdir(dirptr)) != NULL))
      {
      if (!strcmp(ent->d_name, "."))
        continue;
      if (!strcmp(ent->d_name, ".."))
        continue;
      if (!strcmp(DIR_CONF, ent->d_name))
        {
        result = rm_tree(utils_dir_conf_tmp(vm_id), err);
        if (!result)
          {
          snprintf(pth, maxlenpth, "%s/%s", cfg_get_work_vm(vm_id), DIR_CONF);
          pth[maxlenpth-1] = 0;
          result = rm_tree(pth, err);
          }
        }
      else if (!strncmp(FILE_COW, ent->d_name, strlen(FILE_COW)))
        {
        snprintf(pth, maxlenpth, "%s/%s", cfg_get_work_vm(vm_id), ent->d_name);
        pth[maxlenpth-1] = 0;
        if (unlink(pth))
          {
          snprintf(err, MAX_PATH_LEN, "File: %s could not be deleted\n", pth);
          result = -1;
          }
        }
      else if (!strcmp(DIR_CLOONIX_DISKS, ent->d_name))
        {
        snprintf(pth, maxlenpth, "%s", utils_get_disks_path_name(vm_id));
        pth[maxlenpth-1] = 0;
        result = rm_tree(pth, err);
        }
      else if (!strcmp(DIR_UMID, ent->d_name))
        {
        snprintf(pth, maxlenpth, "%s/%s", cfg_get_work_vm(vm_id), DIR_UMID);
        pth[maxlenpth-1] = 0;
        result = rm_tree(pth, err);
        }
      else if (!strcmp(CLOONIX_FILE_NAME, ent->d_name))
        {
        snprintf(pth, maxlenpth, "%s/%s", cfg_get_work_vm(vm_id),  CLOONIX_FILE_NAME);
        pth[maxlenpth-1] = 0;
        unlink(pth);
        }
      else
        {
        snprintf(err, MAX_PATH_LEN, "UNEXPECTED: %s found\n", ent->d_name);
        result = -1;
        }
      }
    if (closedir(dirptr))
      KOUT("ERROR closedir of %s: %s", dir, strerror(errno));
    if (result == 0)
      {
      if (rmdir(dir))
        {
        snprintf(err, MAX_PATH_LEN, "Dir %s could not be deleted\n", dir);
        result = -1;
        }
      }
    }
  return result;
}

