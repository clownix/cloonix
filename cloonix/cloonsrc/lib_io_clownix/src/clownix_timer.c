/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include "io_clownix.h"
#include "points.h"

#define MAX_TIMEOUT_BEATS 0x3FFFF
#define MIN_TIMEOUT_BEATS 1
/* a timer in the slot of its beat, those of the turns to come beside it */
#define SLOTS 1024
typedef struct t_timeout_elem
{
  int inhibited;
  long long abs_beat;
  t_fct_timeout cb;
  const char *name;
  void *data;
  int ref;
  struct t_timeout_elem *prev;
  struct t_timeout_elem *next;
} t_timeout_elem; 

static t_timeout_elem *grape[SLOTS];
static int current_ref;
static long long current_beat;
static int plugged_elem;

static int plug_elem(t_timeout_elem **head, long long abs_beat,
                     t_fct_timeout cb, void *data, const char *name)
{
  int result = 0;
  t_timeout_elem *cur = *head;
  t_timeout_elem *last = *head;
  current_ref++;
  if (current_ref == 0xFFFFFFFF)
    current_ref = 1;
  result = current_ref;
  while(cur)
    {
    last = cur;
    cur = cur->next;
    }
  cur = (t_timeout_elem *) clownix_malloc(sizeof(t_timeout_elem), 1);
  memset(cur, 0, sizeof(t_timeout_elem));
  cur->prev = last;
  if (last) 
    last->next = cur;
  else
    *head = cur;
  plugged_elem++;
  cur->abs_beat = abs_beat;
  cur->cb = cb;
  cur->name = name;
  cur->data = data;
  cur->ref = result;
  return result;
}

static int unplug_elem(t_timeout_elem **head, t_timeout_elem *elem)
{
  int result = 0;
  if (elem->prev)
    elem->prev->next = elem->next;
  if (elem->next)
    elem->next->prev = elem->prev;
  if (*head == elem)
    *head = elem->next;
  plugged_elem--;
  if (plugged_elem < 0)
    KOUT("ERROR a timer unplugged from no beat");
  clownix_free(elem, __FUNCTION__);
  return result;
}

/* Top callbacks by pending count; walked at most every ten minutes. */
void clownix_timer_report_top(char *txt, int txt_len)
{
  #define NB_TALLY 12
  void *cb[NB_TALLY];
  const char *nm[NB_TALLY];
  int nb[NB_TALLY];
  int i, j, k, used = 0, len = 0, total = 0;
  t_timeout_elem *cur;

  memset(cb, 0, sizeof(cb));
  memset(nm, 0, sizeof(nm));
  memset(nb, 0, sizeof(nb));
  if ((!txt) || (txt_len < 32))
    return;
  txt[0] = 0;
  for (i = 0; i < SLOTS; i++)
    {
    for (cur = grape[i]; cur; cur = cur->next)
      {
      total += 1;
      for (j = 0; j < used; j++)
        {
        if (cb[j] == (void *) cur->cb)
          { nb[j] += 1; break; }
        }
      if (j == used)
        {
        if (used < NB_TALLY)
          { cb[used] = (void *) cur->cb; nm[used] = cur->name;
            nb[used] = 1; used += 1; }
        }
      }
    }
  /* Biggest first: only the head of this list is worth reading. */
  for (i = 0; i < used; i++)
    {
    for (j = i+1; j < used; j++)
      {
      if (nb[j] > nb[i])
        {
        k = nb[i]; nb[i] = nb[j]; nb[j] = k;
        { void *t = cb[i]; cb[i] = cb[j]; cb[j] = t; }
        { const char *t = nm[i]; nm[i] = nm[j]; nm[j] = t; }
        }
      }
    }
  len += snprintf(txt+len, txt_len-len, "%d pending timers, by callback: ",
                  total);
  for (i = 0; (i < used) && (i < 5) && (len < txt_len - 32); i++)
    len += snprintf(txt+len, txt_len-len, "%s:%d ", nm[i], nb[i]);
  if (used >= NB_TALLY)
    snprintf(txt+len, txt_len-len, "(more than %d distinct callbacks)",
             NB_TALLY);
}

/* the slowest callback since the last take, for the late loop warning */
static const char *g_slow_name;
static int g_slow_ms;

void clownix_timer_note(const char *name, int ms)
{
  if (ms > g_slow_ms)
    {
    g_slow_ms = ms;
    g_slow_name = name;
    }
}

const char *clownix_timer_slowest(int *ms)
{
  const char *name = g_slow_name;
  *ms = g_slow_ms;
  g_slow_ms = 0;
  g_slow_name = NULL;
  return name;
}

static void process_all_current_grape_idx(t_timeout_elem **head)
{
  t_timeout_elem *cur = *head;
  t_timeout_elem *next;
  const char *name;
  uint64_t t0;
  while(cur)
    {
    next = cur->next;
    if (cur->abs_beat != current_beat)
      {
      cur = next;
      continue;
      }
    if (!cur->inhibited)
      {
      name = cur->name;
      t0 = point_now();
      cur->cb(cur->data);
      t0 = point_now() - t0;
      point_note("timer", name, t0);
      clownix_timer_note(name, (int) (t0 / 1000));
      }
    unplug_elem(head, cur);
    cur = next;
    }
}

 
void clownix_timeout_add_named(int nb_beats, t_fct_timeout cb, void *data,
                               long long *abs_beat, int *ref,
                               const char *name)
{
  long long abs;
  int ref2;
  if ((nb_beats < MIN_TIMEOUT_BEATS) || 
      (nb_beats >= MAX_TIMEOUT_BEATS))
    KOUT("ERROR a timer of %d beats, %d at most", nb_beats,
         MAX_TIMEOUT_BEATS - 1);
  abs = current_beat + nb_beats;
  ref2 = plug_elem(&(grape[abs % SLOTS]), abs, cb, data, name);
  if (ref)
    *ref = ref2;
  if (abs_beat)
    *abs_beat = abs;
}

void *clownix_timeout_del(long long abs_beat, int ref, 
                          const char *file, int line)
{
  int result = -1;
  void *data = NULL;
  int ref1, ref2;
  t_timeout_elem *cur;
  ref1 = (int) (abs_beat % SLOTS);
  ref2 = ref;
  cur = grape[ref1];
  while(cur)
    {
    if (cur->ref == ref2)
      {
      data = cur->data;
      break;
      }
    cur = cur->next;
    }
  if (cur)
    {
    cur->inhibited = 1;
    result = 0;
    }
  if (abs_beat && result) 
    KOUT("ERROR %s line:%d: the timer of beat %lld (now %lld) refs %d %d is "
         "not there", file, line, abs_beat, current_beat, ref1, ref2);
  return data;
}

void clownix_timeout_del_all(void)
{
  int i;
  t_timeout_elem *cur;
  for (i=0; i<SLOTS; i++)
    {
    cur = grape[i];
    while(cur)
      {
      cur->inhibited = 1;
      cur = cur->next;
      }
    }
}

void clownix_timer_beat(void)
{
  current_beat++;
  process_all_current_grape_idx(&(grape[current_beat % SLOTS]));
}

int clownix_timer_to_multiple(int nb_beats)
{
  return nb_beats - (int) (current_beat % nb_beats);
}

/* the beats before the next timer due, max with none before */
int clownix_timer_next(int max)
{
  t_timeout_elem *cur;
  int i;
  for (i = 1; i < max; i++)
    for (cur = grape[(current_beat + i) % SLOTS]; cur; cur = cur->next)
      if ((cur->abs_beat == current_beat + i) && (!cur->inhibited))
        return i;
  return max;
}

void clownix_timer_init(void)
{
  memset(grape, 0, SLOTS * sizeof(t_timeout_elem *));
  current_ref = 0;
  current_beat = 0;
  plugged_elem = 0;
}

