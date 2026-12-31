/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Generic netlink for the wifi media, of the host (vwifi.c) and of the kvm
   guests (wifi.c of the agent), and the numbers of mac80211_hwsim. */
#ifndef HWSIM_NL_H
#define HWSIM_NL_H
#include <stdint.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <linux/genetlink.h>

enum {
  HWSIM_CMD_UNSPEC, HWSIM_CMD_REGISTER, HWSIM_CMD_FRAME,
  HWSIM_CMD_TX_INFO_FRAME, HWSIM_CMD_NEW_RADIO, HWSIM_CMD_DEL_RADIO,
  HWSIM_CMD_GET_RADIO, HWSIM_CMD_ADD_MAC_ADDR, HWSIM_CMD_DEL_MAC_ADDR,
};
enum {
  HWSIM_ATTR_UNSPEC, HWSIM_ATTR_ADDR_RECEIVER, HWSIM_ATTR_ADDR_TRANSMITTER,
  HWSIM_ATTR_FRAME, HWSIM_ATTR_FLAGS, HWSIM_ATTR_RX_RATE, HWSIM_ATTR_SIGNAL,
  HWSIM_ATTR_TX_INFO, HWSIM_ATTR_COOKIE, HWSIM_ATTR_CHANNELS,
  HWSIM_ATTR_RADIO_ID, HWSIM_ATTR_REG_HINT_ALPHA2, HWSIM_ATTR_REG_CUSTOM_REG,
  HWSIM_ATTR_REG_STRICT_REG, HWSIM_ATTR_SUPPORT_P2P_DEVICE,
  HWSIM_ATTR_USE_CHANCTX, HWSIM_ATTR_DESTROY_RADIO_ON_CLOSE,
  HWSIM_ATTR_RADIO_NAME, HWSIM_ATTR_NO_VIF, HWSIM_ATTR_FREQ, HWSIM_ATTR_PAD,
  HWSIM_ATTR_TX_INFO_FLAGS, HWSIM_ATTR_PERM_ADDR, HWSIM_ATTR_MAX_USED,
};
#define HWSIM_TX_CTL_NO_ACK 2
#define HWSIM_TX_STAT_ACK   4

#define GENL_RX_LEN 65536

/* a socket in the namespace the caller is in, that it keeps: -1 and errno */
int genl_sock(void);
/* a message begun in m: its sequence number */
uint32_t genl_begin(char *m, int type, int flags, int cmd);
/* an attribute added, data NULL for a flag: -1 past max bytes */
int genl_put(char *m, int max, int type, const void *data, int len);
int genl_u32(char *m, int max, int type, uint32_t v);
int genl_len(char *m);
/* the attributes of a message received, by type */
void genl_attrs(struct nlmsghdr *nh, struct nlattr **tb, int max);
#define ADATA(a) ((void *) ((char *) (a) + NLA_HDRLEN))
#define ALEN(a)  ((int) ((a)->nla_len - NLA_HDRLEN))
#define AU32(a)  (*((uint32_t *) ADATA(a)))
/* sent, its answer awaited 2 s: 0 or -errno; each, or NULL, called for each
   message answered */
typedef void (*t_genl_each)(struct nlmsghdr *nh, void *d);
int genl_request(int fd, char *m, t_genl_each each, void *d);
/* Hwsim gives a frame to its medium, then puts it where its tx status is
   looked for: a status that comes first is refused, and the frame would never
   have one. It goes again, at once, then after 10 us, 20 us and so on for
   2.5 ms. These waits take an eighth of the time at most, that the frames
   behind do not wait for the gone. Refused then, the cpu of hwsim may be
   taken by another machine: it is kept, 5 ms, 10 ms and so on, and goes with
   the turn that comes after, for 1.3 s; its frame is gone, its radio down.
   One with STATUS_OLD frames of its radio seen after it is left at once: hwsim
   keeps 100 frames with no status, a tcp sends more.
   nh an error: 0 not that of a status, 1 sent again, 2 left */
struct t_nl_batch;
/* a, a frame of a radio */
void hwsim_frame_seen(struct nlattr **a);
int hwsim_status_again(struct t_nl_batch *b, int fd, struct nlmsghdr *nh);
/* at each turn: those kept that are due */
void hwsim_status_due(struct t_nl_batch *b, int fd);
/* the id of a family, -1 when the kernel has none of that name */
int genl_family(int fd, const char *name);

#endif
