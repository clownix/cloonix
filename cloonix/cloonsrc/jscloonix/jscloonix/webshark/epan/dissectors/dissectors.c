/*
 * Do not modify this file. Changes will be overwritten.
 *
 * Generated automatically using "make-regs.py", then trimmed by hand:
 * make-regs.py is not shipped with this tree, so a dissector removed from
 * the Makefile has to be removed here as well: its declaration and its
 * table entry.
 *
 * The two counts are an upper bound. register.c walks each table to its
 * NULL terminator and replaces the count with what it found, so a count
 * larger than the table is harmless and a count SMALLER than it silently
 * drops the dissectors past it. They are set to the real figures here.
 *
 * The file arrived saying 37 and 33 for tables of 32 and 28, which was
 * harmless, and register.c arrived with an off-by-one that dropped the last
 * entry of each table whatever the counts said. Both are fixed. If a
 * dissector is ever missing at run time with no error anywhere, those two
 * loops are the first place to look.
 */

#include "dissectors.h"


void proto_register_arp(void);
void proto_register_babel(void);
void proto_register_basicxid(void);
void proto_register_bfd(void);
void proto_register_bgp(void);
void proto_register_btle(void);
void proto_register_bpdu(void);
void proto_register_data(void);
void proto_register_dhcp(void);
void proto_register_dns(void);
void proto_register_eigrp(void);
void proto_register_eth(void);
void proto_register_ethertype(void);
void proto_register_frame(void);
void proto_register_geonw(void);
void proto_register_gre(void);
void proto_register_http(void);
void proto_register_iax2(void);
void proto_register_icmp(void);
void proto_register_icmpv6(void);
void proto_register_igmp(void);
void proto_register_ip(void);
void proto_register_ipsec(void);
void proto_register_ipv6(void);
void proto_register_isakmp(void);
void proto_register_isis(void);
void proto_register_isis_csnp(void);
void proto_register_isis_hello(void);
void proto_register_isis_lsp(void);
void proto_register_isis_psnp(void);
void proto_register_json(void);
void proto_register_lacp(void);
void proto_register_lldp(void);
void proto_register_ptp(void);
void proto_register_sctp(void);
void proto_register_ldp(void);
void proto_register_llc(void);
void proto_register_lte(void);
void proto_register_media(void);
void proto_register_media_type(void);
void proto_register_message_http(void);
void proto_register_mpls(void);
void proto_register_nhrp(void);
void proto_register_nr(void);
void proto_register_openflow(void);
void proto_register_openflow_v1(void);
void proto_register_openflow_v4(void);
void proto_register_osi(void);
void proto_register_ospf(void);
void proto_register_pcep(void);
void proto_register_pim(void);
void proto_register_pw_padding(void);
void proto_register_quic(void);
void proto_register_rip(void);
void proto_register_ripng(void);
void proto_register_rpkirtr(void);
void proto_register_rtcp(void);
void proto_register_rtp(void);
void proto_register_rtp_events(void);
void proto_register_sat(void);
void proto_register_sdp(void);
void proto_register_sip(void);
void proto_register_slow_protocols(void);
void proto_register_smtp(void);
void proto_register_stun(void);
void proto_register_tcp(void);
void proto_register_text_lines(void);
void proto_register_udp(void);
void proto_register_udpencap(void);
void proto_register_vlan(void);
void proto_register_vrrp(void);
void proto_register_vxlan(void);
void proto_register_wlan(void);

dissector_reg_t const dissector_reg_proto[] = {
    { "proto_register_arp", proto_register_arp },
    { "proto_register_babel", proto_register_babel },
    { "proto_register_basicxid", proto_register_basicxid },
    { "proto_register_bfd", proto_register_bfd },
    { "proto_register_bgp", proto_register_bgp },
    { "proto_register_btle", proto_register_btle },
    { "proto_register_bpdu", proto_register_bpdu },
    { "proto_register_data", proto_register_data },
    { "proto_register_dhcp", proto_register_dhcp },
    { "proto_register_dns", proto_register_dns },
    { "proto_register_eigrp", proto_register_eigrp },
    { "proto_register_eth", proto_register_eth },
    { "proto_register_ethertype", proto_register_ethertype },
    { "proto_register_frame", proto_register_frame },
    { "proto_register_geonw", proto_register_geonw },
    { "proto_register_gre", proto_register_gre },
    { "proto_register_http", proto_register_http },
    { "proto_register_iax2", proto_register_iax2 },
    { "proto_register_icmp", proto_register_icmp },
    { "proto_register_icmpv6", proto_register_icmpv6 },
    { "proto_register_igmp", proto_register_igmp },
    { "proto_register_ip", proto_register_ip },
    { "proto_register_ipsec", proto_register_ipsec },
    { "proto_register_ipv6", proto_register_ipv6 },
    { "proto_register_isakmp", proto_register_isakmp },
    { "proto_register_isis", proto_register_isis },
    { "proto_register_isis_csnp", proto_register_isis_csnp },
    { "proto_register_isis_hello", proto_register_isis_hello },
    { "proto_register_isis_lsp", proto_register_isis_lsp },
    { "proto_register_isis_psnp", proto_register_isis_psnp },
    { "proto_register_json", proto_register_json },
    { "proto_register_lacp", proto_register_lacp },
    { "proto_register_lldp", proto_register_lldp },
    { "proto_register_ptp", proto_register_ptp },
    { "proto_register_sctp", proto_register_sctp },
    { "proto_register_ldp", proto_register_ldp },
    { "proto_register_llc", proto_register_llc },
    { "proto_register_lte", proto_register_lte },
    { "proto_register_media", proto_register_media },
    { "proto_register_media_type", proto_register_media_type },
    { "proto_register_message_http", proto_register_message_http },
    { "proto_register_mpls", proto_register_mpls },
    { "proto_register_nhrp", proto_register_nhrp },
    { "proto_register_nr", proto_register_nr },
    { "proto_register_openflow", proto_register_openflow },
    { "proto_register_openflow_v1", proto_register_openflow_v1 },
    { "proto_register_openflow_v4", proto_register_openflow_v4 },
    { "proto_register_osi", proto_register_osi },
    { "proto_register_ospf", proto_register_ospf },
    { "proto_register_pcep", proto_register_pcep },
    { "proto_register_pim", proto_register_pim },
    { "proto_register_pw_padding", proto_register_pw_padding },
    { "proto_register_quic", proto_register_quic },
    { "proto_register_rip", proto_register_rip },
    { "proto_register_ripng", proto_register_ripng },
    { "proto_register_rpkirtr", proto_register_rpkirtr },
    { "proto_register_rtcp", proto_register_rtcp },
    { "proto_register_rtp", proto_register_rtp },
    { "proto_register_rtp_events", proto_register_rtp_events },
    { "proto_register_sat", proto_register_sat },
    { "proto_register_sdp", proto_register_sdp },
    { "proto_register_sip", proto_register_sip },
    { "proto_register_slow_protocols", proto_register_slow_protocols },
    { "proto_register_smtp", proto_register_smtp },
    { "proto_register_stun", proto_register_stun },
    { "proto_register_tcp", proto_register_tcp },
    { "proto_register_text_lines", proto_register_text_lines },
    { "proto_register_udp", proto_register_udp },
    { "proto_register_udpencap", proto_register_udpencap },
    { "proto_register_vlan", proto_register_vlan },
    { "proto_register_vrrp", proto_register_vrrp },
    { "proto_register_vxlan", proto_register_vxlan },
    { "proto_register_wlan", proto_register_wlan },
    { NULL, NULL }
};

void proto_reg_handoff_arp(void);
void proto_reg_handoff_babel(void);
void proto_reg_handoff_bfd(void);
void proto_reg_handoff_bgp(void);
void proto_reg_handoff_btle(void);
void proto_reg_handoff_bpdu(void);
void proto_reg_handoff_data(void);
void proto_reg_handoff_dhcp(void);
void proto_reg_handoff_dns(void);
void proto_reg_handoff_eigrp(void);
void proto_reg_handoff_eth(void);
void proto_reg_handoff_frame(void);
void proto_reg_handoff_gre(void);
void proto_reg_handoff_http(void);
void proto_reg_handoff_iax2(void);
void proto_reg_handoff_icmp(void);
void proto_reg_handoff_icmpv6(void);
void proto_reg_handoff_ieee802_3(void);
void proto_reg_handoff_igmp(void);
void proto_reg_handoff_ip(void);
void proto_reg_handoff_ipsec(void);
void proto_reg_handoff_ipv6(void);
void proto_reg_handoff_isakmp(void);
void proto_reg_handoff_isis(void);
void proto_reg_handoff_isis_csnp(void);
void proto_reg_handoff_isis_hello(void);
void proto_reg_handoff_isis_lsp(void);
void proto_reg_handoff_isis_psnp(void);
void proto_reg_handoff_json(void);
void proto_reg_handoff_lacp(void);
void proto_reg_handoff_lldp(void);
void proto_reg_handoff_ptp(void);
void proto_reg_handoff_sctp(void);
void proto_reg_handoff_ldp(void);
void proto_reg_handoff_geonw(void);
void proto_reg_handoff_llc(void);
void proto_reg_handoff_lte(void);
void proto_reg_handoff_message_http(void);
void proto_reg_handoff_mpls(void);
void proto_reg_handoff_nhrp(void);
void proto_reg_handoff_nr(void);
void proto_reg_handoff_openflow(void);
void proto_reg_handoff_openflow_v1(void);
void proto_reg_handoff_openflow_v4(void);
void proto_reg_handoff_osi(void);
void proto_reg_handoff_ospf(void);
void proto_reg_handoff_pcep(void);
void proto_reg_handoff_pim(void);
void proto_reg_handoff_quic(void);
void proto_reg_handoff_rip(void);
void proto_reg_handoff_ripng(void);
void proto_reg_handoff_rpkirtr(void);
void proto_reg_handoff_rtcp(void);
void proto_reg_handoff_rtp(void);
void proto_reg_handoff_sat(void);
void proto_reg_handoff_sdp(void);
void proto_reg_handoff_sip(void);
void proto_reg_handoff_slow_protocols(void);
void proto_reg_handoff_smtp(void);
void proto_reg_handoff_stun(void);
void proto_reg_handoff_tcp(void);
void proto_reg_handoff_text_lines(void);
void proto_reg_handoff_udp(void);
void proto_reg_handoff_udpencap(void);
void proto_reg_handoff_vlan(void);
void proto_reg_handoff_vrrp(void);
void proto_reg_handoff_vxlan(void);
void proto_reg_handoff_wlan(void);


dissector_reg_t const dissector_reg_handoff[] = {
    { "proto_reg_handoff_arp", proto_reg_handoff_arp },
    { "proto_reg_handoff_babel", proto_reg_handoff_babel },
    { "proto_reg_handoff_bfd", proto_reg_handoff_bfd },
    { "proto_reg_handoff_bgp", proto_reg_handoff_bgp },
    { "proto_reg_handoff_btle", proto_reg_handoff_btle },
    { "proto_reg_handoff_bpdu", proto_reg_handoff_bpdu },
    { "proto_reg_handoff_data", proto_reg_handoff_data },
    { "proto_reg_handoff_dhcp", proto_reg_handoff_dhcp },
    { "proto_reg_handoff_dns", proto_reg_handoff_dns },
    { "proto_reg_handoff_eigrp", proto_reg_handoff_eigrp },
    { "proto_reg_handoff_eth", proto_reg_handoff_eth },
    { "proto_reg_handoff_frame", proto_reg_handoff_frame },
    { "proto_reg_handoff_gre", proto_reg_handoff_gre },
    { "proto_reg_handoff_http", proto_reg_handoff_http },
    { "proto_reg_handoff_iax2", proto_reg_handoff_iax2 },
    { "proto_reg_handoff_icmp", proto_reg_handoff_icmp },
    { "proto_reg_handoff_icmpv6", proto_reg_handoff_icmpv6 },
    { "proto_reg_handoff_ieee802_3", proto_reg_handoff_ieee802_3 },
    { "proto_reg_handoff_igmp", proto_reg_handoff_igmp },
    { "proto_reg_handoff_ip", proto_reg_handoff_ip },
    { "proto_reg_handoff_ipsec", proto_reg_handoff_ipsec },
    { "proto_reg_handoff_ipv6", proto_reg_handoff_ipv6 },
    { "proto_reg_handoff_isakmp", proto_reg_handoff_isakmp },
    { "proto_reg_handoff_isis", proto_reg_handoff_isis },
    { "proto_reg_handoff_isis_csnp", proto_reg_handoff_isis_csnp },
    { "proto_reg_handoff_isis_hello", proto_reg_handoff_isis_hello },
    { "proto_reg_handoff_isis_lsp", proto_reg_handoff_isis_lsp },
    { "proto_reg_handoff_isis_psnp", proto_reg_handoff_isis_psnp },
    { "proto_reg_handoff_json", proto_reg_handoff_json },
    { "proto_reg_handoff_lacp", proto_reg_handoff_lacp },
    { "proto_reg_handoff_lldp", proto_reg_handoff_lldp },
    { "proto_reg_handoff_ptp", proto_reg_handoff_ptp },
    { "proto_reg_handoff_sctp", proto_reg_handoff_sctp },
    { "proto_reg_handoff_ldp", proto_reg_handoff_ldp },
    { "proto_reg_handoff_geonw", proto_reg_handoff_geonw },
    { "proto_reg_handoff_llc", proto_reg_handoff_llc },
    { "proto_reg_handoff_lte", proto_reg_handoff_lte },
    { "proto_reg_handoff_message_http", proto_reg_handoff_message_http },
    { "proto_reg_handoff_mpls", proto_reg_handoff_mpls },
    { "proto_reg_handoff_nhrp", proto_reg_handoff_nhrp },
    { "proto_reg_handoff_nr", proto_reg_handoff_nr },
    { "proto_reg_handoff_openflow", proto_reg_handoff_openflow },
    { "proto_reg_handoff_openflow_v1", proto_reg_handoff_openflow_v1 },
    { "proto_reg_handoff_openflow_v4", proto_reg_handoff_openflow_v4 },
    { "proto_reg_handoff_osi", proto_reg_handoff_osi },
    { "proto_reg_handoff_ospf", proto_reg_handoff_ospf },
    { "proto_reg_handoff_pcep", proto_reg_handoff_pcep },
    { "proto_reg_handoff_pim", proto_reg_handoff_pim },
    { "proto_reg_handoff_quic", proto_reg_handoff_quic },
    { "proto_reg_handoff_rip", proto_reg_handoff_rip },
    { "proto_reg_handoff_ripng", proto_reg_handoff_ripng },
    { "proto_reg_handoff_rpkirtr", proto_reg_handoff_rpkirtr },
    { "proto_reg_handoff_rtcp", proto_reg_handoff_rtcp },
    { "proto_reg_handoff_rtp", proto_reg_handoff_rtp },
    { "proto_reg_handoff_sat", proto_reg_handoff_sat },
    { "proto_reg_handoff_sdp", proto_reg_handoff_sdp },
    { "proto_reg_handoff_sip", proto_reg_handoff_sip },
    { "proto_reg_handoff_slow_protocols", proto_reg_handoff_slow_protocols },
    { "proto_reg_handoff_smtp", proto_reg_handoff_smtp },
    { "proto_reg_handoff_stun", proto_reg_handoff_stun },
    { "proto_reg_handoff_tcp", proto_reg_handoff_tcp },
    { "proto_reg_handoff_text_lines", proto_reg_handoff_text_lines },
    { "proto_reg_handoff_udp", proto_reg_handoff_udp },
    { "proto_reg_handoff_udpencap", proto_reg_handoff_udpencap },
    { "proto_reg_handoff_vlan", proto_reg_handoff_vlan },
    { "proto_reg_handoff_vrrp", proto_reg_handoff_vrrp },
    { "proto_reg_handoff_vxlan", proto_reg_handoff_vxlan },
    { "proto_reg_handoff_wlan", proto_reg_handoff_wlan },
    { NULL, NULL }
};
