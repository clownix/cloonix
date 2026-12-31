#!/usr/bin/env python3
"""sub_rpc - rpc sends one json_interface.c message verbatim: a tap_add makes
the tap, a del_name removes it, a message with no fctident the server knows
is not acknowledged and the client says so and returns non-zero. Then messages
of another program, wrong ones: a field missing, of another type, too long, out
of its bounds: each refused with the words of its fault, nothing made, the
server the same.
"""
from sublib import *

T = "tisubRpc"


def wrong_ones():
    """a message, what its refusal says"""
    msg = lambda kind, **kv: json.dumps(dict({"fctident": kind, "tid": 0},
                                             **kv))
    server = pgrep("cloonix-main-server.* %s( |$)" % NET)

    def one(case):
        text, words = case
        r = cli("rpc", text, ack=30, quiet=True)
        if r.returncode != 1 or words not in r.stderr:
            raise Fail("rpc %s: exit %d, '%s' wanted: %s" % (
                text[:80], r.returncode, words, r.stderr[-300:]))

    each("messages", (
        (msg("tap_add"), "bad name (empty"),
        (msg("tap_add", name=7), "bad name (empty"),
        (msg("tap_add", name="x" * 5000), "bad name (empty or too long)"),
        (msg("tap_add", name={"a": [1, 2]}), "bad name (empty"),
        (msg("tap_add", name="../" + T), "bad name ../"),
        (msg("tap_add", name=T + "\n" + T), "bad name"),
        (msg("cnt_add", name=T), "no image named"),
        (msg("cnt_add", name=T, image=CNT_ROOTFS, nb_tot_eth=100000,
             eth_table=[]), "cannot decode"),
        (msg("c2c_add", name=T), "bad name"),
        (msg("add_lan_endp", name=T, num=-5, lan=T), "has no"),
        ('{"tid":0}', "unknown message")), one)
    if in_topo(T):
        raise Fail("a message refused made %s" % T)
    if pgrep("cloonix-main-server.* %s( |$)" % NET) != server:
        raise Fail("the server is another one after wrong messages")


def sub_rpc():
    clean(T)
    try:
        must(cli("rpc", '{"fctident":"tap_add","tid":0,"name":"%s"}' % T,
                 ack=30), "rpc tap_add")
        wait_topo(T, True)
        must(cli("rpc", '{"fctident":"del_name","tid":0,"name":"%s"}' % T,
                 ack=30), "rpc del_name")
        wait_topo(T, False)
        r = cli("rpc", '{"fctident":"no_such_message","tid":0}', ack=3)
        if r.returncode == 0:
            raise Fail("an unknown fctident was reported ok")
        if not (r.stdout + r.stderr).strip():
            raise Fail("an unknown fctident failed with no word")
        r = cli("rpc", "this is not json")
        if r.returncode == 0:
            raise Fail("rpc accepted a non json argument")
        wrong_ones()
    finally:
        clean(T)


if __name__ == "__main__":
    run("rpc verbatim", sub_rpc)
