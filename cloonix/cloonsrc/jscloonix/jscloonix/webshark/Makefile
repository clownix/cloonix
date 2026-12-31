# Makefile for webshark — Wireshark engine with browser frontend
# Pure C, no CMake, no C++, no Qt.
#
# Usage:
#   make              build ./build/bin/cloonix-webshark
#   make clean
#   make info         show compiler config
#
# Runtime (from any directory):
#   /path/to/cloonix_gui_server /var/lib/cloonix/nemo/snf 4444
#   then open http://localhost:4444/
#
# SPDX-License-Identifier: GPL-2.0-or-later

# ── Toolchain ─────────────────────────────────────────────────────────────────
CC := gcc

# ── Build directories ──────────────────────────────────────────────────────────
B := build
BINDIR := $(B)/bin

# ── Compiler flags ─────────────────────────────────────────────────────────────
CFLAGS += \
	-std=c11 -O2 -g \
	-Wall -Wextra \
	-Wno-unused-parameter \
	-Wno-format-nonliteral \
	-Wno-format-truncation \
	-Wno-pointer-sign \
	-Wno-unused-function \
	-Wno-unused-variable \
	-Wno-unused-but-set-variable \
	-Wno-unused-const-variable \
	-Wno-unused-label \
	-Wno-sign-compare \
	-fPIC \
	-fno-asynchronous-unwind-tables \
	-D_GNU_SOURCE \
	-DHAVE_CONFIG_H \
	-I. \
	-Iinclude \
	-I$(B) \
	-Iwsutil \
	-Iwiretap

LIBS := -lpthread -ldl -lcrypto

# ── Source lists ───────────────────────────────────────────────────────────────

WSUTIL_C := \
	wsutil/wmem/wmem_array.c \
	wsutil/wmem/wmem_core.c \
	wsutil/wmem/wmem_allocator_block.c \
	wsutil/wmem/wmem_allocator_block_fast.c \
	wsutil/wmem/wmem_allocator_simple.c \
	wsutil/wmem/wmem_list.c \
	wsutil/wmem/wmem_map.c \
	wsutil/wmem/wmem_stack.c \
	wsutil/wmem/wmem_miscutl.c \
	wsutil/wmem/wmem_strbuf.c \
	wsutil/wmem/wmem_strutl.c \
	wsutil/wmem/wmem_tree.c \
	wsutil/wmem/wmem_user_cb.c \
	wsutil/buffer.c \
	wsutil/crash_info.c \
	wsutil/glib_min.c \
	wsutil/inet_addr.c \
	wsutil/inet_cidr.c \
	wsutil/jsmn.c \
	wsutil/nstime.c \
	wsutil/privileges.c \
	wsutil/regex.c \
	wsutil/str_util.c \
	wsutil/strtoi.c \
	wsutil/time_util.c \
	wsutil/to_str.c \
	wsutil/unicode-utils.c \
	wsutil/ws_mempbrk.c \
	wsutil/wsjson.c \
	wsutil/ws_strptime.c

WIRETAP_C := \
	wiretap/wtap.c

EPAN_C := \
	epan/address_types.c \
	epan/afn.c \
	epan/charsets.c \
	epan/column-utils.c \
	epan/column.c \
	epan/conversation.c \
	epan/epan.c \
	epan/except.c \
	epan/expert.c \
	epan/frame_data.c \
	epan/frame_data_sequence.c \
	epan/grammar.c \
	epan/guid-utils.c \
	epan/iana-ip.c \
	epan/in_cksum.c \
	epan/ipproto.c \
	epan/oids.c \
	epan/osi-utils.c \
	epan/packet.c \
	epan/proto.c \
	epan/proto_data.c \
	epan/range.c \
	epan/reassemble.c \
	epan/register.c \
	epan/req_resp_hdrs.c \
	epan/scanner.c \
	epan/show_exception.c \
	epan/strutil.c \
	epan/sctpppids.c \
	epan/tfs.c \
	epan/to_str.c \
	epan/tvbuff.c \
	epan/tvbuff_base64.c \
	epan/tvbuff_composite.c \
	epan/tvbuff_real.c \
	epan/tvbuff_subset.c \
	epan/tvbparse.c \
	epan/unit_strings.c \
	epan/value_string.c \
	epan/wmem_scopes.c \
	epan/xdlc.c \
	epan/dfilter/dfilter.c \
	epan/dfilter/dfunctions.c \
	epan/dfilter/dfvm.c \
	epan/dfilter/drange.c \
	epan/dfilter/gencode.c \
	epan/dfilter/semcheck.c \
	epan/dfilter/sttype-field.c \
	epan/dfilter/sttype-function.c \
	epan/dfilter/sttype-number.c \
	epan/dfilter/sttype-op.c \
	epan/dfilter/sttype-pointer.c \
	epan/dfilter/sttype-set.c \
	epan/dfilter/sttype-slice.c \
	epan/dfilter/sttype-string.c \
	epan/dfilter/syntax-tree.c \
	epan/ftypes/ftype-bytes.c \
	epan/ftypes/ftype-double.c \
	epan/ftypes/ftype-guid.c \
	epan/ftypes/ftype-integer.c \
	epan/ftypes/ftype-ipv4.c \
	epan/ftypes/ftype-ipv6.c \
	epan/ftypes/ftype-none.c \
	epan/ftypes/ftype-protocol.c \
	epan/ftypes/ftype-string.c \
	epan/ftypes/ftype-time.c \
	epan/ftypes/ftypes.c \
	epan/dissectors/dissectors.c \
	epan/dissectors/packet-arp.c \
	epan/dissectors/packet-babel.c \
	epan/dissectors/packet-bfd.c \
	epan/dissectors/packet-bgp.c \
	epan/dissectors/packet-btle.c \
	epan/dissectors/packet-bpdu.c \
	epan/dissectors/packet-data.c \
	epan/dissectors/packet-dhcp.c \
	epan/dissectors/packet-diffserv-mpls-common.c \
	epan/dissectors/packet-dns.c \
	epan/dissectors/packet-eigrp.c \
	epan/dissectors/packet-eth.c \
	epan/dissectors/packet-ethertype.c \
	epan/dissectors/packet-frame.c \
	epan/dissectors/packet-gre.c \
	epan/dissectors/packet-http.c \
	epan/dissectors/packet-iax2.c \
	epan/dissectors/packet-icmp.c \
	epan/dissectors/packet-icmpv6.c \
	epan/dissectors/packet-ieee8023.c \
	epan/dissectors/packet-igmp.c \
	epan/dissectors/packet-ip.c \
	epan/dissectors/packet-ipsec-udp.c \
	epan/dissectors/packet-ipsec.c \
	epan/dissectors/packet-ipv6.c \
	epan/dissectors/packet-isakmp.c \
	epan/dissectors/packet-isis-clv.c \
	epan/dissectors/packet-isis-hello.c \
	epan/dissectors/packet-isis-lsp.c \
	epan/dissectors/packet-isis-snp.c \
	epan/dissectors/packet-isis.c \
	epan/dissectors/packet-json.c \
	epan/dissectors/packet-lacp.c \
	epan/dissectors/packet-lldp.c \
	epan/dissectors/packet-ptp.c \
	epan/dissectors/packet-sctp.c \
	epan/dissectors/packet-ldp.c \
	epan/dissectors/packet-geonw.c \
	epan/dissectors/packet-llc.c \
	epan/dissectors/packet-lte.c \
	epan/dissectors/packet-nr.c \
	epan/dissectors/packet-media-type.c \
	epan/dissectors/packet-media.c \
	epan/dissectors/packet-mpls.c \
	epan/dissectors/packet-nhrp.c \
	epan/dissectors/packet-openflow.c \
	epan/dissectors/packet-openflow_v1.c \
	epan/dissectors/packet-openflow_v4.c \
	epan/dissectors/packet-osi.c \
	epan/dissectors/packet-ospf.c \
	epan/dissectors/packet-pcep.c \
	epan/dissectors/packet-pim.c \
	epan/dissectors/packet-pw-common.c \
	epan/dissectors/packet-quic.c \
	epan/dissectors/packet-rip.c \
	epan/dissectors/packet-ripng.c \
	epan/dissectors/packet-rpki-rtr.c \
	epan/dissectors/packet-rtcp.c \
	epan/dissectors/packet-rtp-events.c \
	epan/dissectors/packet-rtp.c \
	epan/dissectors/packet-sat.c \
	epan/dissectors/packet-sdp.c \
	epan/dissectors/packet-sip.c \
	epan/dissectors/packet-slowprotocols.c \
	epan/dissectors/packet-smtp.c \
	epan/dissectors/packet-stun.c \
	epan/dissectors/packet-tcp.c \
	epan/dissectors/packet-text-media.c \
	epan/dissectors/packet-udp.c \
	epan/dissectors/packet-vlan.c \
	epan/dissectors/packet-vrrp.c \
	epan/dissectors/packet-vxlan.c \
	epan/dissectors/packet-wlan.c \

MAIN_C := \
	webshark.c

ALL_C := $(WSUTIL_C) $(WIRETAP_C) $(EPAN_C) $(MAIN_C)

# ── Object file derivation ─────────────────────────────────────────────────────
# Keep directory structure inside build/: foo/bar.c -> build/foo/bar.o
# This avoids name collisions (epan/to_str.c vs wsutil/to_str.c).

OBJS := $(addprefix $(B)/,$(ALL_C:.c=.o))

# ── Default target (must come first) ──────────────────────────────────────────
.PHONY: all clean info

all: $(BINDIR)/webshark

# ── Build targets ──────────────────────────────────────────────────────────────

$(BINDIR)/webshark: $(OBJS) | $(BINDIR)
	@echo "  LINK  $@"
	@$(CC) -o $@ $(OBJS) $(LIBS) $(LDFLAGS)
	@echo ""
	@echo "Built: $@"
	@echo "Launch (from bin/): ./cloonix_gui_server /var/lib/cloonix/nemo/snf 4444"

# ── Compilation rules ──────────────────────────────────────────────────────────
# One pattern per source subtree, each with its own -I flags.
# Directory creation is handled by the | order-only prerequisite.

# wsutil (needs -Iwsutil/wmem implicitly via -Iwsutil)
$(B)/wsutil/%.o: wsutil/%.c | $(B)/wsutil $(B)/wsutil/wmem
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -DWS_BUILD_DLL -DBUILD_WSUTIL -Iwsutil/wmem -c -o $@ $<

# wiretap
$(B)/wiretap/%.o: wiretap/%.c | $(B)/wiretap
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c -o $@ $<

# epan top-level
$(B)/epan/%.o: epan/%.c | $(B)/epan
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -Iepan -c -o $@ $<

# epan/dfilter
$(B)/epan/dfilter/%.o: epan/dfilter/%.c | $(B)/epan/dfilter
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -Iepan -Iepan/dfilter -c -o $@ $<

# epan/ftypes
$(B)/epan/ftypes/%.o: epan/ftypes/%.c | $(B)/epan/ftypes
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -Iepan -Iepan/ftypes -c -o $@ $<

# epan/dissectors
$(B)/epan/dissectors/%.o: epan/dissectors/%.c | $(B)/epan/dissectors
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -Iepan -Iepan/dissectors -c -o $@ $<

# top-level .c files (webshark.c, cfile.c, file.c, ...)
$(B)/%.o: %.c | $(B)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c -o $@ $<

# ── Directory creation ─────────────────────────────────────────────────────────
BUILDDIRS := \
	$(B) \
	$(B)/wsutil \
	$(B)/wsutil/wmem \
	$(B)/wiretap \
	$(B)/epan \
	$(B)/epan/dfilter \
	$(B)/epan/ftypes \
	$(B)/epan/dissectors \
	$(BINDIR)

$(BUILDDIRS):
	@mkdir -p $@

# ── Housekeeping ───────────────────────────────────────────────────────────────
clean:
	rm -rf $(B)

info:
	@echo "CC:          $(CC)"
	@echo "CFLAGS:      $(CFLAGS)"
	@echo "LIBS:        $(LIBS)"
	@echo "Source files: $(words $(ALL_C))"
	@echo "Object files: $(words $(OBJS))"
