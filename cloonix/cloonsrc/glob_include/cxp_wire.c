/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cxp_wire.c - see cxp_wire.h. */
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

#include "cxp_wire.h"

int write_all(int fd, const void *buf, int len)
{
  const char *p = (const char *) buf;
  int done = 0, n;
  while (done < len)
    {
    n = write(fd, p + done, len - done);
    if (n <= 0)
      {
      if ((n < 0) && (errno == EINTR))
        continue;
      return -1;
      }
    done += n;
    }
  return 0;
}

/* the four digits of a \u, or -1 */
static int hex4(const char *p)
{
  int k, cp = 0;
  for (k = 0; k < 4; k++, p++)
    {
    if (!isxdigit((unsigned char) *p))
      return -1;
    cp = (cp << 4) + ((*p <= '9') ? *p - '0' : (*p | 0x20) - 'a' + 10);
    }
  return cp;
}

void cxp_json_str(const char *body, const char *key, char *out, int outsz)
{
  char pattern[64];
  const char *p;
  int cp, lo, i = 0;
  out[0] = 0;
  if (!body)
    return;
  snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  p = strstr(body, pattern);
  if (!p)
    return;
  p = strchr(p + strlen(pattern), ':');
  if (!p)
    return;
  p++;
  while ((*p == ' ') || (*p == '\t'))
    p++;
  if (*p != '"')
    return;
  p++;
  while (*p && (*p != '"') && (i < outsz - 1))
    {
    if (*p != '\\')
      {
      out[i++] = *p++;
      continue;
      }
    p++;
    if (!*p)
      break;
    switch (*p)
      {
      case 'n':  out[i++] = '\n'; p++; break;
      case 't':  out[i++] = '\t'; p++; break;
      case 'r':  out[i++] = '\r'; p++; break;
      case 'b':  out[i++] = '\b'; p++; break;
      case 'f':  out[i++] = '\f'; p++; break;
      case '/':  out[i++] = '/';  p++; break;
      case '"':  out[i++] = '"';  p++; break;
      case '\\': out[i++] = '\\'; p++; break;
      case 'u':
        cp = hex4(p + 1);
        if (cp < 0)
          { out[i++] = *p++; break; }
        p += 5;
        /* past the first 65536, two of them */
        lo = (((cp >> 10) == 0x36) && (p[0] == '\\') && (p[1] == 'u')) ?
             hex4(p + 2) : -1;
        if ((lo >> 10) == 0x37)
          {
          cp = 0x10000 + ((cp & 0x3FF) << 10) + (lo & 0x3FF);
          p += 6;
          }
        if (i + 4 >= outsz)
          { i = outsz - 1; break; }
        /* the second: a byte that is no utf-8, as python writes it */
        if ((cp < 0x80) || ((cp >= 0xDC80) && (cp <= 0xDCFF)))
          { out[i++] = (char) cp; break; }
        if (cp < 0x800)
          out[i++] = (char)(0xC0 | (cp >> 6));
        else
          {
          if (cp < 0x10000)
            out[i++] = (char)(0xE0 | (cp >> 12));
          else
            {
            out[i++] = (char)(0xF0 | (cp >> 18));
            out[i++] = (char)(0x80 | ((cp >> 12) & 0x3F));
            }
          out[i++] = (char)(0x80 | ((cp >> 6) & 0x3F));
          }
        out[i++] = (char)(0x80 | (cp & 0x3F));
        break;
      default: out[i++] = *p++; break;
      }
    }
  out[i] = 0;
}

int cxp_json_int(const char *body, const char *key, int dflt)
{
  char pattern[64];
  const char *p;
  char *end;
  int val;
  if (!body)
    return dflt;
  snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  p = strstr(body, pattern);
  if (!p)
    return dflt;
  p = strchr(p + strlen(pattern), ':');
  if (!p)
    return dflt;
  val = strtol(p + 1, &end, 10);
  return (end == p + 1) ? dflt : val;
}

void cxp_json_escape(const char *in, char *out, int outsz)
{
  int i = 0;
  out[0] = 0;
  if (!in)
    return;
  while ((*in) && (i < outsz - 7))
    {
    unsigned char c = (unsigned char) *in;
    if ((c == '"') || (c == '\\'))
      { out[i++] = '\\'; out[i++] = *in++; }
    else if (c == '\n')
      { out[i++] = '\\'; out[i++] = 'n'; in++; }
    else if (c == '\r')
      { out[i++] = '\\'; out[i++] = 'r'; in++; }
    else if (c == '\t')
      { out[i++] = '\\'; out[i++] = 't'; in++; }
    else if (c < 0x20)
      { i += snprintf(out + i, outsz - i, "\\u%04x", c); in++; }
    else
      out[i++] = *in++;
    }
  out[i] = 0;
}

int cxp_safe_rel_path(const char *name)
{
  const char *p = name;
  const char *slash;
  int len;
  if ((!name) || (!name[0]) || (name[0] == '/'))
    return -1;
  while (*p)
    {
    slash = strchr(p, '/');
    len = slash ? (int) (slash - p) : (int) strlen(p);
    if (len == 0)
      return -1;
    if ((len == 2) && (!strncmp(p, "..", 2)))
      return -1;
    if (!slash)
      break;
    p = slash + 1;
    }
  return 0;
}
