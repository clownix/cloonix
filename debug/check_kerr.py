#!/usr/bin/env python3
r"""check_kerr - does every path that leaves the normal one say so in a KERR?

    ./check_kerr.py           exit 1 on a finding
    ./check_kerr.py -v        the waived sites too

The C cloonix writes itself, not the vendored dtach
or the wireshark code of webshark (its webshark.c is scanned), nor cxp_cli and small_ip.c, command line tools telling their user on stderr.
Five shapes:

  refusal  a send_status_ko with no KERR or KOUT in its block
  syscall  the failure branch of a system call with no KERR or KOUT, unless
           it names the errno it expects there (EAGAIN, EINTR, ENOENT...)
  default  the default: of a switch with no KERR or KOUT before its end
  ktrc     a KTRC whose text says a fault: a report the recorder tells late
  mute     a KERR or KOUT with no sentence in it, "ERROR %s %d": it must say
           what happened, and to which object

Found the first time: 28 silent refusals by hand, then this scan. A site
that must stay as it is goes in WAIVED with its reason; a waiver no site
needs any more is a finding too.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "cloonix", "cloonsrc")
DIRS = ("uml_cloonix_switch", "doorways", "suid_power", "lan", "snf",
        "nat", "a2b", "sat", "lte", "c2c",
        "proxymous",
        "lib_io_clownix", "lib_rpc_clownix", "insider_agents",
        "jscloonix/jscloonix", "glob_include")
SKIP = ("/webshark/", "/small_ip.c", "/radio_check.c")
# of webshark, the file cloonix wrote; the rest is the wireshark code it carries
KEEP = ("/webshark/webshark.c",)

LOUD = re.compile(r"\b(KERR|KERR_HEAD|kerr_say|KOUT|SAY_KOUT|refuse|refuse_air|cxp_log|srv_log|"
                  r"agent_kerr|thread_say|send_error|send_err|warn_bound|say_warn|"
                  # of untar.c and gz.c: the KERR is that of extract(), targz.c
                  r"wrong|damaged)\s*\(")
CALLS = ("socket bind connect listen accept accept4 socketpair setsockopt "
         "pipe pipe2 fork vfork clone execv execve execvp execl execlp "
         "mkdir mount umount umount2 setns unshare chdir chroot pivot_root "
         "chmod fchmod chown fchown lchown rename symlink link truncate "
         "ftruncate mmap epoll_create epoll_create1 epoll_ctl timerfd_create "
         "timerfd_settime eventfd signalfd inotify_init inotify_init1 "
         "inotify_add_watch prctl setuid setgid setresuid setresgid setgroups "
         "pthread_create malloc calloc realloc strdup fopen fdopen opendir "
         "open openat dup dup2 dup3 ioctl fcntl sendmsg recvmsg sendto "
         "recvfrom write send writev read recv readv getaddrinfo sigaction "
         "setrlimit posix_spawn select poll epoll_wait getsockopt symlink "
         "mkfifo mknod setsid flock fsync tcsetattr tcgetattr forkpty "
         "openpty").split()
# a call whose 0 is its success, the whole condition: if (chmod(...))
TRUTHY = re.compile(r"\s*\(?\s*(%s)\s*\(" % "|".join(
    "mkdir chmod fchmod chown fchown lchown rename symlink link truncate "
    "ftruncate setsockopt getsockopt mount umount2 setns unshare chdir "
    "chroot setuid setgid setresuid setresgid setgroups sigaction "
    "setrlimit pthread_create mkfifo mknod flock fsync tcsetattr tcgetattr "
    "bind listen epoll_ctl timerfd_settime".split()))
CALL = r"\b(%s)\s*\(" % "|".join(CALLS)
PTR_CALL = r"\b(malloc|calloc|realloc|strdup|fopen|fdopen|opendir)\s*\("
FAILS = re.compile(r"(<\s*0\b|==\s*-1\b|==\s*NULL\b|==\s*MAP_FAILED\b)")
EXPECTED = re.compile(r"\b(EAGAIN|EWOULDBLOCK|EINTR|EINPROGRESS|ENOENT|EEXIST|"
                      r"ESRCH|ECHILD|ENOTCONN|EBADF|EPIPE|ECONNRESET|"
                      r"ECONNREFUSED|ENOTDIR|EISCONN|EALREADY)\b")
FAULT = re.compile(r"(refus|fail|error|cannot|can't|could not|bad |lost|"
                   r"wrong|unknown|missing|dropped|too long|overflow|"
                   r"impossible|unexpected|corrupt|invalid|broken)", re.I)

# (file, function, kind): why the site stays as it is
WAIVED = {
    ("targz.c", "extract", "mute"): "the sentence is that of untar()",
    ("gz.c", "gz_open", "syscall"): "errno goes to untar(), said there",
    ("untar.c", "link_make", "syscall"): "said by clean() and parent_of()",
    ("uml_clownix_switch.c", "?", "mute"):
        "the sentence is that of each SAY_KOUT, a literal",
    ("item_warn.c", "warn_bound", "mute"):
        "the sentence is the what of each warn_bound call, a literal",
    ("pcap_fan.c", "pcap_fan_on", "syscall"):
        "its why is in the KERR of its caller",
    ("main_cnt.c", "run_log", "syscall"):
        "a command in the container, told on its stderr; the len is an EINTR",
    ("dhcp.c", "open_ask", "syscall"):
        "cnf ip=dhcp tells the one who typed it, by the stderr of dhcp()",
    ("log_tail.c", "log_tail_read", "syscall"):
        "the log its writer has not made yet, read at the next beat",
    ("lte_rrc.c", "ue_drop_to_idle", "ktrc"):
        "a radio link failure of the emulated radio, an event, no fault",
    ("lte_rrc.c", "no_ctx", "ktrc"):
        "what the core sent crossed the end of the context, else warn_bound",
    ("lte_endc.c", "leg_fail", "ktrc"):
        "the NR leg of the emulated radio lost, an event, no fault",
    ("lte_endc.c", "enb_scg_fail", "ktrc"):
        "the NR leg of the emulated radio lost, an event, no fault",
    ("lte_endc.c", "gnb_tti", "ktrc"):
        "a leg that never reached its en-gnb, an event of the radio",
    ("sched.c", "sched_beat", "ktrc"):
        "the loss= and the rate= of the emulated link at work, asked for",
    ("qga_dialog.c", "automate_rx_qga_msg", "ktrc"):
        "a launch of the agent that fails again: told at 1, 2, 4, 8...",
    ("qga_dialog.c", "qga_rx_cb", "ktrc"):
        "ordinary while qemu-ga settles, running out of retries is the KERR",
    ("box.c", "create_box", "ktrc"): "the KERR of a refusal is the server's",
    ("c2c_peer.c", "peer_err_cb", "ktrc"): "a channel its own delete closed",
    ("udp_proxy.c", "from_box_err_cb", "ktrc"): "its proxy was freed already",
    ("tx_process.c", "tx_failed", "ktrc"): "the peer gone: nominal",
    ("pcap_relay.c", "sub_free", "ktrc"):
        "the counts at its end, the first drop has its WARNING",
    ("pcap_relay.c", "relay", "ktrc"):
        "the counts every 10000 packets, the first drop has its WARNING",
    ("pcap_relay.c", "pcap_relay_close", "ktrc"):
        "the counts at its end, the first drop has its WARNING",
    ("pcap_relay.c", "pcap_relay_gone", "refusal"):
        "the capture stops on request, its subscription ends with it",
    ("wifi_air.c", "wifi_air_kvm_done", "refusal"):
        "told above, for a change no client waits for too",
    ("recv_from_client.c", "recv_c2c_cnf", "refusal"):
        "c2c_mac_mangle said why",
    ("a2b.c", "a2b_sigdiag_resp", "refusal"):
        "the a2b said why in a KERR of its own",
    ("targz.c", "extract_death", "refusal"):
        "the failed extraction is said once above, for every waiting client",
    ("utils_cmd_line_maker.c", "utils_send_status_ko", "refusal"):
        "the helper, each caller is scanned",
    ("event_subscriber.c", "event_trace_sub_evt", "default"):
        "recv_trace_sub refuses with a KERR",
    ("topo_web.c", "etype_word", "default"): "a mapping, none is a value",
    ("topo_web.c", "recv_topo_small_event", "default"):
        "the other events change nothing here",
    ("web_ws.c", "http_reason", "default"): "a mapping",
    ("cxp_wire.c", "cxp_json_str", "default"): "a character copied as is",
    ("box_utils.c", "cap_set", "syscall"): "why goes to the caller",
    ("msg.c", "for_client", "refusal"): "ask() said why",
    ("recv_from_client.c", "read_sys_file", "syscall"): "a probe of /sys",
    ("recv_from_client.c", "pid_measure", "syscall"):
        "the process may be gone",
    ("make_cert.c", "pem_write", "syscall"): "make_cert says it, a KERR",
    ("suid_power.c", "is_in_exec", "syscall"): "a probe, 0 is its answer",
    ("utils_cmd_line_maker.c", "utils_kvm_said", "syscall"):
        "no log is an empty one",
    ("box_utils.c", "precopy_file", "syscall"):
        "counted, the first unreadable is told after the copy",
    ("box_utils.c", "box_utils_umount_tree", "syscall"):
        "/proc/1 hidden in a toy, /proc/self is tried next",
    ("lan_main.c", "proc_line", "syscall"): "a /proc reader",
    ("nl_ask.c", "nl_go", "syscall"): "the errno goes to the caller",
    ("eventfull.c", "port_stats", "syscall"):
        "a thread, its errno goes to the loop, a KERR of news_rx()",
    ("ways.c", "thread_say_flush", "mute"):
        "the lines the threads gave to thread_say",
    ("nat_host.c", "host_connect", "syscall"):
        "tried again until proxymous listens, the server says a nat not ready",
    ("nat_host.c", "give_socks", "syscall"):
        "why goes to the nat, which says it once a kind",
    ("nat_host.c", "pub_bind", "syscall"): "errno goes to pub_take, said there",
    ("nat_tcp.c", "out_cb", "syscall"): "why goes to out_failed",
    ("dir_watch.c", "read_ppid", "syscall"): "a /proc reader",
    ("file_read_write.c", "dev_file_rw_ko", "syscall"): "why goes to the caller",
    ("cloonix_cxp_serv.c", "cxp_emit", "syscall"): "the logger itself",
    ("cloonix_cxp_serv.c", "listen_unix", "syscall"):
        "its caller says it, with the errno, and exits",
    ("msg_layer.c", "sock_bufs_set", "syscall"):
        "its errno handed back, said by each caller with the sizes got",
    ("radio_wifi.c", "radio_medium_rcvbuf", "syscall"):
        "its errno handed back, said by vwifi.c with the size got",
    ("radio_wifi.c", "nl_send", "syscall"):
        "its errno and the messages lost kept in the batch, said by its "
        "caller at the flush",
    ("udp_proxy.c", "path_mtu", "syscall"):
        "no IP_MTU yet: the mtu of the device stands in",
    ("hwsim_nl.c", "genl_request", "syscall"): "-errno goes to the caller",
    ("web_ctl_play.c", "host_runner_connect", "syscall"):
        "errno goes to the caller, play_ko says it",
    ("web_ctl_rec.c", "rec_mkdir_p", "syscall"):
        "errno goes to the caller, rec_error says it",
    ("intf_flags.c", "tap_create", "syscall"): "err goes to the caller",
    ("pthexec.c", "pthexec_running_in_toy", "syscall"): "a probe",
    ("qcow2_hdr.c", "qcow2_create_derived", "syscall"):
        "a module of its own, kvm_automaton says why",
    ("pcap_filter.c", "pcap_filter_compile", "syscall"):
        "a module of its own, err goes to pcap_relay",
}


def strip(text):
    """Comments blanked, string contents x'd, every offset kept."""
    out, i, n = list(text), 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            for k in range(i, j):
                if out[k] != "\n":
                    out[k] = " "
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j):
                out[k] = " "
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            for k in range(i + 1, min(j, n)):
                if out[k] != "\n":
                    out[k] = "x"
            i = j + 1
        else:
            i += 1
    return "".join(out)


def close_of(code, i, op="(", cl=")"):
    """Index just past the match of the opener at i."""
    depth = 0
    for j in range(i, len(code)):
        if code[j] == op:
            depth += 1
        elif code[j] == cl:
            depth -= 1
            if depth == 0:
                return j + 1
    return len(code)


def block_of(code, pos):
    """The innermost {...} holding pos."""
    depth = 0
    for j in range(pos, -1, -1):
        if code[j] == "}":
            depth += 1
        elif code[j] == "{":
            if depth == 0:
                return code[j:close_of(code, j, "{", "}")]
            depth -= 1
    return code


def body_after(code, i):
    """The statement or block starting at i."""
    while i < len(code) and code[i].isspace():
        i += 1
    if i < len(code) and code[i] == "{":
        return code[i:close_of(code, i, "{", "}")]
    depth = 0
    for j in range(i, len(code)):
        if code[j] in "([":
            depth += 1
        elif code[j] in ")]":
            depth -= 1
        elif code[j] == ";" and depth == 0:
            return code[i:j + 1]
    return code[i:]


def function_at(code, pos):
    """Name of the function the offset is in."""
    best = "?"
    for m in re.finditer(r"^[A-Za-z_][\w \*]*?\b(\w+)\s*\([^;{]*?\)\s*\{",
                         code[:pos], re.M | re.S):
        best = m.group(1)
    return best


LEVELS = ("ERROR", "WARNING", "KERR", "INFO")
# the argument is a sentence made before the call
SAID = re.compile(r"[(,]\s*(err|why|reason|use|info|r|txt|add_vm->msg)\s*[,)]")


def fmt_of(stmt):
    """The format string of a KERR or KOUT call, its literals joined."""
    m = re.search(r'\(\s*(?:passed\s*,\s*)?((?:"(?:[^"\\]|\\.)*"\s*)+)', stmt)
    if not m:
        return None
    return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)))


def no_sentence(fmt, stmt):
    """1 when the text says nothing: no three words, or two short ones."""
    if fmt is None:
        return True
    # the register dump of a crash, line after line
    if fmt.startswith("ERROR CRASH "):
        return False
    text = re.sub(r"%[-+ #0-9.*lzhjt]*[a-zA-Z]", " ", fmt)
    words = [w for w in re.findall(r"[A-Za-z][A-Za-z']+", text)
             if w not in LEVELS and not (w.isupper() and len(w) > 1)]
    if len(words) >= 3 or SAID.search(stmt):
        return False
    codes = [w for w in re.findall(r"[A-Za-z_]{2,}", text) if w not in LEVELS]
    if codes and "strerror" in stmt:
        return False
    return not (len(words) == 2 and len(" ".join(words)) >= 10)


def made_before(raw, pos, stmt):
    """KERR("ERROR %s", txt) with txt a sentence printed just before."""
    m = re.search(r'"\s*,\s*(\w+)\s*\)\s*;?\s*$', stmt)
    if not m:
        return False
    back = raw[max(0, pos - 600):pos]
    k = back.rfind("printf(" + m.group(1))
    if k < 0:
        return False
    f = re.search(r'((?:"(?:[^"\\]|\\.)*"\s*)+)', back[k:])
    return bool(f and re.search(r"[a-z]{4,}", f.group(1)))


def scan_file(path, code, raw):
    found = []

    def add(kind, pos, what):
        line = code.count("\n", 0, pos) + 1
        found.append((kind, path, line, function_at(code, pos), what))

    for m in re.finditer(r"\b(utils_)?send_status_ko\s*\(", code):
        if not LOUD.search(block_of(code, m.start())):
            add("refusal", m.start(), "send_status_ko, nothing logged")
    for m in re.finditer(r"\bif\s*\(", code):
        c0 = m.end() - 1
        c1 = close_of(code, c0)
        cond = code[c0 + 1:c1 - 1]
        t = TRUTHY.match(cond)
        hit = re.search(CALL, cond) and (
            FAILS.search(cond) or
            (re.match(r"\s*!", cond) and re.search(PTR_CALL, cond)) or
            (t and close_of(cond, t.end() - 1) >= len(cond.rstrip(") "))))
        if not hit:
            v = re.match(r"\s*\(?\s*(\w+)\s*\)?\s*(<\s*0|==\s*-1|==\s*NULL)\s*$",
                         cond) or re.match(r"\s*!\s*(\w+)\s*$", cond)
            if v:
                back = code[max(0, m.start() - 400):m.start()]
                made = PTR_CALL if v.group(0).lstrip().startswith("!") \
                    else CALL
                assign = list(re.finditer(r"\b%s\s*=\s*(\([^()]*\)\s*)?%s"
                                          % (re.escape(v.group(1)), made), back))
                hit = assign and not re.search(r";[^;]*;[^;]*;\s*$",
                                               back[assign[-1].end():])
        if not hit:
            continue
        body = body_after(code, c1)
        if LOUD.search(body) or EXPECTED.search(body) or "goto" in body:
            continue
        add("syscall", m.start(), "if (%s)" % " ".join(cond.split())[:70])
    for m in re.finditer(r"\bdefault\s*:", code):
        rest = code[m.end():]
        stop = re.search(r"\bcase\b[^:]*:|\bdefault\s*:|\}", rest)
        seg = rest[:stop.start()] if stop else rest
        depth = 0
        end = len(rest)
        for j, ch in enumerate(rest):
            if ch == "{":
                depth += 1
            elif ch == "}":
                if depth == 0:
                    end = j
                    break
                depth -= 1
        seg = rest[:end] if "{" in seg else seg
        if not LOUD.search(seg):
            add("default", m.start(), "default: with nothing logged")
    for m in re.finditer(r"\b(KERR|KERR_HEAD|KOUT)\s*\(", code):
        line = raw[raw.rfind("\n", 0, m.start()) + 1:m.start()]
        if line.lstrip().startswith("#") or line.rstrip().endswith("\\"):
            continue
        stmt = raw[m.start():close_of(code, m.end() - 1)]
        if re.match(r"\w+\s*\(\s*(format|fmt)\b", stmt):
            continue
        if not no_sentence(fmt_of(stmt), stmt):
            continue
        if made_before(raw, m.start(), stmt):
            continue
        if function_at(code, m.start()).startswith("refuse"):
            continue
        add("mute", m.start(), " ".join(stmt.split())[:70])
    for m in re.finditer(r"\bKTRC\s*\(", code):
        txt = raw[m.end():close_of(code, m.end() - 1)]
        if FAULT.search(txt):
            add("ktrc", m.start(), "KTRC" + " ".join(txt.split())[:70])
    return found


def main():
    verbose = "-v" in sys.argv
    found, waived = [], []
    for d in DIRS:
        for root, _, files in os.walk(os.path.join(SRC, d)):
            for f in sorted(files):
                path = os.path.join(root, f)
                if not f.endswith(".c") or (any(s in path for s in SKIP)
                                            and not path.endswith(KEEP)):
                    continue
                raw = open(path, errors="replace").read()
                rel = os.path.relpath(path, SRC)
                for item in scan_file(rel, strip(raw), raw):
                    key = (os.path.basename(rel), item[3], item[0])
                    (waived if key in WAIVED else found).append(item)
    for kind, path, line, fn, what in found:
        print("%-8s %s:%d %s(): %s" % (kind, path, line, fn, what))
    if verbose:
        for kind, path, line, fn, what in waived:
            print("waived   %s:%d %s(): %s -- %s"
                  % (path, line, fn, what,
                     WAIVED[(os.path.basename(path), fn, kind)]))
    used = set((os.path.basename(p), fn, k) for k, p, _, fn, _ in waived)
    stale = sorted(set(WAIVED) - used)
    for key in stale:
        print("stale    a waiver no site needs any more: %s %s() %s" % key)
    if found:
        print("%d path(s) leave the normal one without a KERR" % len(found))
    if found or stale:
        sys.exit(1)
    print("every path that leaves the normal one says so in a KERR "
          "(%d waived)" % len(waived))


if __name__ == "__main__":
    main()
