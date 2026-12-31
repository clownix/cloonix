/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A c2c datagram: C2C_HDR bytes, then a chunk of one frame. A frame larger
   than a datagram carries on the path goes in chunks sent in a row, never
   as ip fragments. Header: magic, kind, chunk index, chunk count, frame
   sequence (32 bits), frame length, chunk offset, big endian. */
#define C2C_MAGIC       0xC2
#define C2C_HDR         12
#define C2C_IP_UDP      28
#define C2C_KIND_DATA   1
#define C2C_KIND_PROBE  2
#define C2C_MAX_CHUNKS  8
/* a jumbo frame, JUMBO_FRAME_MAX of intf_flags.h; until 149 it was 2048 */
#define C2C_FRAME_MAX   (9216 + 14 + 8)
#define C2C_PAYLOAD_MIN 128

enum
{
  c2c_rx_none = 0,
  c2c_rx_frame,
  c2c_rx_probe,
  c2c_rx_bad,
};

/* of the thread from the peer: in no line of the cache of the other one */
typedef struct t_c2c_rx
{
  int started;
  uint32_t last;
  int asm_on;
  uint32_t asm_seq;
  int asm_total;
  int asm_count;
  int asm_bytes;
  unsigned int asm_mask;
  /* before the frame, the header of its write (tap_big.h) */
  uint8_t asm_head[16];
  uint8_t asm_buf[C2C_FRAME_MAX];
  unsigned long frames;
  unsigned long gaps;
  unsigned long missing;
  unsigned long broken;
  unsigned long late;
  unsigned long win_frames;
  unsigned long win_missing;
  int win_max_gap;
  int win_max_len;
} __attribute__((aligned(64))) t_c2c_rx;

typedef void (*t_c2c_out)(uint8_t *dgram, int len);

/* The header of a frame that goes in one datagram. */
void c2c_wire_head(uint8_t *dgram, uint32_t seq, int len);

/* Chunks given to out, -1 a frame the path cannot carry. */
int c2c_wire_split(uint8_t kind, uint32_t seq, uint8_t *frame, int len,
                   int payload_max, t_c2c_out out);

/* A datagram back in its frame: the frame length at its last chunk. */
int c2c_wire_join(uint8_t *dgram, int len, uint8_t *frame, uint32_t *seq);

/* One datagram: c2c_rx_frame with the frame, c2c_rx_probe with its text,
   *missing the frames found lost by this datagram. */
int c2c_wire_rx(t_c2c_rx *rx, uint8_t *dgram, int len,
                uint8_t **frame, int *flen, int *missing);
