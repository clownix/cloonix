/* web_ctl_post.c — POST /ctl/... topology mutation handlers.
 * Part of the GUI server TU; see web_common.h. */

#include "web_common.h"

/* the number of that key: 1 when the body has it */
static int body_int(const char *body, const char *key, int *v)
{
    char what[32], *p;
    snprintf(what, sizeof(what), "\"%s\":", key);
    p = strstr(body, what);
    if (p)
        sscanf(p + strlen(what), "%d", v);
    return (p != NULL);
}

static int body_name(char *body, char *name)
{
    json_get_str(body, "name", name, MAX_NAME_LEN);
    return (name[0] != 0);
}

/* decoded, a \u of a control character is seen */
static int one_line(const char *s)
{
    for (; *s; s++)
        if ((unsigned char) *s < 0x20)
            return 0;
    return 1;
}

static void refused(int fd, const char *what, const char *why,
                    const char *body, const char *say)
{
    KERR("WARNING web %s refused: %s, body=%.200s", what, why, body);
    http_fail(fd, 400, NULL, say);
}

static void bad_params(int fd, const char *what, const char *body)
{
    refused(fd, what, "bad params", body, "Bad params");
}

/* The "type" of each entry of the "eth" array: eths, ethv or none. */
static void parse_eth_types(const char *body, t_eth_table *tab, int nb)
{
    char *p = strstr(body, "\"eth\"");
    if (p) p = strchr(p, '[');
    for (int i = 0; i < nb && p; i++) {
        char *t = strstr(p, "\"type\"");
        if (!t) break;
        t = strchr(t+6, ':'); if (!t) break;
        while (*t == ':' || *t == ' ' || *t == '"') t++;
        if (strncmp(t, "eths", 4) == 0) tab[i].endp_type = endp_type_eths;
        else if (strncmp(t, "ethv", 4) == 0) tab[i].endp_type = endp_type_ethv;
        else tab[i].endp_type = endp_type_none;
        p = t;
    }
}

static void handle_add_vm(int fd, char *body)
{
    t_topo_kvm kvm;
    int persistent = 0, no_ga = 0;
    memset(&kvm, 0, sizeof(kvm));
    body_name(body, kvm.name);
    json_get_str(body, "image", kvm.rootfs_input, MAX_PATH_LEN);
    body_int(body, "cpu", &kvm.cpu);
    body_int(body, "mem", &kvm.mem);
    body_int(body, "nb_eth", &kvm.nb_tot_eth);
    body_int(body, "nb_vwif", &kvm.nb_tot_nb_vwif);
    body_int(body, "persistent", &persistent);
    body_int(body, "no_qemu_ga", &no_ga);
    if (persistent)
        kvm.vm_config_flags |= VM_CONFIG_FLAG_PERSISTENT;
    if (no_ga)
        kvm.vm_config_flags |= VM_CONFIG_FLAG_NO_QEMU_GA;
    if (kvm.nb_tot_eth > MAX_ETH_VM) kvm.nb_tot_eth = MAX_ETH_VM;
    parse_eth_types(body, kvm.eth_table, kvm.nb_tot_eth);
    if (!kvm.name[0] || !kvm.rootfs_input[0]) {
        refused(fd, "add kvm", "no name or image", body,
                "Missing name or image");
        return;
    }
    topo_web_add_vm(&kvm);
    http_ok(fd, "ok\n");
}

static void handle_add_cnt(int fd, char *body)
{
    t_topo_cnt cnt;
    memset(&cnt, 0, sizeof(cnt));
    json_get_str(body, "image", cnt.image, MAX_PATH_LEN);
    json_get_str(body, "startup_env", cnt.startup_env, MAX_PATH_LEN);
    json_get_str(body, "vmount", cnt.vmount, MAX_SIZE_VMOUNT);
    body_int(body, "nb_eth", &cnt.nb_tot_eth);
    body_int(body, "nb_vwif", &cnt.nb_tot_nb_vwif);
    body_int(body, "persistent", &cnt.is_persistent);
    if (cnt.nb_tot_eth > MAX_ETH_VM) cnt.nb_tot_eth = MAX_ETH_VM;
    parse_eth_types(body, cnt.eth_table, cnt.nb_tot_eth);
    if (!body_name(body, cnt.name)) {
        refused(fd, "add cnt", "no name", body, "Missing name");
        return;
    }
    topo_web_add_cnt(&cnt);
    http_ok(fd, "ok\n");
}

static void handle_c2c(int fd, char *body)
{
    char name[MAX_NAME_LEN], dest[MAX_NAME_LEN];
    char name_dest[2*MAX_NAME_LEN];
    json_get_str(body, "dest", dest, MAX_NAME_LEN);
    if (!body_name(body, name) || !dest[0]) {
        refused(fd, "add c2c", "no name or dest", body, "Missing name/dest");
        return;
    }
    snprintf(name_dest, sizeof(name_dest), "%s %s", name, dest);
    topo_web_add_c2c(name_dest);
    http_ok(fd, "ok\n");
}

static void handle_add_phy(int fd, char *body)
{
    char name[MAX_NAME_LEN], type[32];
    body_name(body, name);
    json_get_str(body, "type", type, (int)sizeof(type));
    if (!web_name_ok(name) ||
        (strcmp(type, "absorb") && strcmp(type, "macvlan"))) {
        bad_params(fd, "add phy", body);
        return;
    }
    topo_web_add_phy(name, !strcmp(type, "macvlan"));
    http_ok(fd, "ok\n");
}

/* the body has a name only: {"name":"lan01"} */
static void handle_simple_name(int fd, char *body, const char *label,
                               void (*fn)(char *))
{
    char name[MAX_NAME_LEN];
    body_name(body, name);
    if (!web_name_ok(name)) {
        refused(fd, label, "no name or a bad one", body, "Missing or bad name");
        return;
    }
    fn(name);
    http_ok(fd, "ok\n");
}

static void handle_edge(int fd, char *body, const char *label,
                        void (*fn)(char *, int, char *))
{
    char name[MAX_NAME_LEN], lan[MAX_NAME_LEN];
    int num = -1;
    json_get_str(body, "lan", lan, MAX_NAME_LEN);
    body_int(body, "num", &num);
    if (!body_name(body, name) || !lan[0] || num < 0) {
        bad_params(fd, label, body);
        return;
    }
    fn(name, num, lan);
    http_ok(fd, "ok\n");
}

static void handle_add_edge(int fd, char *body)
{
    handle_edge(fd, body, "plug", topo_web_add_edge);
}

static void handle_del_edge(int fd, char *body)
{
    handle_edge(fd, body, "unplug", topo_web_del_edge);
}

static void handle_snf(int fd, char *body)
{
    char name[MAX_NAME_LEN], key[160], msg[256], what[MAX_NAME_LEN + 32];
    static const char who[] = "the main record (PcapRec)";
    int  num = -1, on = -1;
    body_int(body, "num", &num);
    body_int(body, "on", &on);
    if (!body_name(body, name) || num < 0 || (on != 0 && on != 1)) {
        bad_params(fd, "sniff", body);
        return;
    }
    /* a webshark of that capture closes with it; a record, the user's,
       refuses it */
    snprintf(key, sizeof(key), "%s_%d", name, num);
    if ((on == 0) && rec_iface_is_reserved(key)) {
        if (num == SAT_SKY_NUM)
            snprintf(what, sizeof(what), "the capture of %s", name);
        else
            snprintf(what, sizeof(what), "eth%d of %s", num, name);
        snprintf(msg, sizeof(msg),
            "{\"error\":\"%s is in use by %s. Stop it before "
            "removing the capture.\"}", what, who);
        http_send(fd, 409, "application/json", msg);
        KERR("WARNING web sniff=off of %s refused: in use by %s", what, who);
        return;
    }
    if ((on == 0) && snf_webshark_stop(name, num))
        KTRC("web sniff=off of %s eth%d: its webshark stopped first",
             name, num);
    topo_web_snf_set(name, num, on);
    http_ok(fd, "ok\n");
}

/* {"name":..,"num":..,"up":0|1}: the cable of an eth cut or mended */
static void handle_link(int fd, char *body)
{
    char name[MAX_NAME_LEN];
    int  num = -1, up = -1;
    body_name(body, name);
    body_int(body, "num", &num);
    body_int(body, "up", &up);
    if (!web_name_ok(name) || num < 0 || (up != 0 && up != 1)) {
        bad_params(fd, "link", body);
        return;
    }
    topo_web_link_set(name, num, up);
    http_ok(fd, "ok\n");
}

static void handle_save_vm(int fd, char *body)
{
    char name[MAX_NAME_LEN], path[MAX_PATH_LEN];
    json_get_str(body, "path", path, MAX_PATH_LEN);
    if (!body_name(body, name) || !path[0]) {
        bad_params(fd, "save", body);
        return;
    }
    topo_web_save_vm(name, path);
    http_ok(fd, "ok\n");
}

static void handle_wireshark_start(int fd, char *body)
{
    char name[MAX_NAME_LEN];
    int num = 0;
    body_int(body, "num", &num);
    if (!body_name(body, name)) {
        refused(fd, "wireshark start", "no name", body, "Missing name");
        return;
    }
    topo_web_wireshark_start(name, num);
    http_ok(fd, "ok\n");
}

static void handle_position(int fd, char *body)
{
    char name[MAX_NAME_LEN];
    int x = 0, y = 0;
    if (!body_int(body, "x", &x) || !body_int(body, "y", &y) ||
        !body_name(body, name)) {
        bad_params(fd, "position", body);
        return;
    }
    topo_web_position(name, x, y);
    http_ok(fd, "ok\n");
}

static void handle_poseth(int fd, char *body)
{
    char name[MAX_NAME_LEN];
    int num = -1, deg = 0;
    body_int(body, "num", &num);
    if (!body_int(body, "deg", &deg) || !body_name(body, name) || (num < 0)) {
        bad_params(fd, "eth position", body);
        return;
    }
    topo_web_poseth(name, num, deg);
    http_ok(fd, "ok\n");
}

/* {"name":..,"txt":..}: the switch checks the note and broadcasts it */
static void handle_note(int fd, char *body)
{
    char name[MAX_NAME_LEN];
    char txt[MAX_PATH_LEN];   /* a long one goes on, for the switch to refuse */
    if (!body_name(body, name) || !json_find_key(body, "txt")) {
        bad_params(fd, "note", body);
        return;
    }
    json_get_str(body, "txt", txt, MAX_PATH_LEN);
    topo_web_note(name, txt);
    http_ok(fd, "ok\n");
}

/* {"name":..,"kind":"cnt|nat|lan|c2c","cmd":..}: the cnf of an item with
   no panel of its own, cmd as the server takes it */
static void handle_cnf_setting(int fd, char *body)
{
    char name[MAX_NAME_LEN], kind[MAX_NAME_LEN], cmd[NAT_PORTS_LEN + 16];
    json_get_str(body, "kind", kind, MAX_NAME_LEN);
    json_get_str(body, "cmd", cmd, sizeof(cmd));
    if (!body_name(body, name) || !cmd[0] || !one_line(cmd) ||
        (strcmp(kind, "cnt") && strcmp(kind, "nat") && strcmp(kind, "lan") &&
         strcmp(kind, "c2c"))) {
        bad_params(fd, "cnf", body);
        return;
    }
    topo_web_cnf_setting(name, kind, cmd);
    http_ok(fd, "ok\n");
}

static void handle_cnf_a2b(int fd, char *body)
{
    /* those the a2b has: a stray cmd never reaches it */
    static const char *cmds[] = {"loss", "delay", "rate", "silentms", "jitter",
                                 "burstms", "framems", "damams", "reorder"};
    char name[MAX_NAME_LEN], cmd[MAX_NAME_LEN];
    int dir = -1, val = 0, got_val, i, nb = sizeof(cmds) / sizeof(cmds[0]);
    json_get_str(body, "cmd", cmd, MAX_NAME_LEN);
    body_int(body, "dir", &dir);
    got_val = body_int(body, "val", &val);
    for (i = 0; (i < nb) && strcmp(cmd, cmds[i]); i++)
        ;
    if (!body_name(body, name) || (dir != 0 && dir != 1) || (i == nb) ||
        !got_val) {
        bad_params(fd, "cnf a2b", body);
        return;
    }
    topo_web_cnf_a2b(name, dir, cmd, val);
    http_ok(fd, "ok\n");
}

/* {"name":..,"gateways":..,"terminals":..}: the server checks the counts */
static void handle_add_sat(int fd, char *body)
{
    char name[MAX_NAME_LEN];
    int gw = 1, st = 1;
    body_int(body, "gateways", &gw);
    body_int(body, "terminals", &st);
    if (!body_name(body, name)) {
        refused(fd, "add sat", "no name", body, "Missing name");
        return;
    }
    topo_web_add_sat(name, gw, st);
    http_ok(fd, "ok\n");
}

/* {"name":..,"enbs":..,"pdns":..,"ues":..[,"gnbs":..]}: the server checks
   the counts; nr an nr, its gnbs and dns in enbs and pdns; gnbs the
   en-gnbs of an lte */
static void handle_cells(int fd, char *body, int nr)
{
    char name[MAX_NAME_LEN];
    int enb = 1, pdn = 1, ue = 1, gnb = 0;
    body_int(body, "enbs", &enb);
    body_int(body, "pdns", &pdn);
    body_int(body, "ues", &ue);
    body_int(body, "gnbs", &gnb);
    if (!body_name(body, name)) {
        refused(fd, nr ? "add nr" : "add lte", "no name", body,
                "Missing name");
        return;
    }
    topo_web_add_lte(name, enb, pdn, ue, nr, gnb);
    http_ok(fd, "ok\n");
}

static void handle_add_lte(int fd, char *body)
{
    handle_cells(fd, body, 0);
}

static void handle_add_nr(int fd, char *body)
{
    handle_cells(fd, body, 1);
}

/* {"name":..,"cmd":..[,"txt":..]} with txt last: cmd one line of printable
   bytes, txt the text of the file of its key; the sat or the lte checks the
   rest, given by cnf */
static void handle_cnf_item(int fd, char *body, const char *kind,
                            void (*cnf)(char *, char *, char *))
{
    char name[MAX_NAME_LEN], cmd[MAX_PATH_LEN], head[1024], what[16];
    char *txt = NULL, *p = strstr(body, "\"txt\":");
    snprintf(head, sizeof(head), "%.*s",
             p ? (int)(p - body) : (int)strlen(body), body);
    json_get_str(head, "cmd", cmd, MAX_PATH_LEN);
    if (!body_name(head, name) || !cmd[0] || !one_line(cmd)) {
        snprintf(what, sizeof(what), "cnf %s", kind);
        bad_params(fd, what, body);
        return;
    }
    if (p) {
        txt = (char *) malloc(MAX_SAT_FILE_LEN + 1);
        if (!txt)
            KOUT("ERROR web cnf %s: out of memory", kind);
        if (!json_get_str(body, "txt", txt, MAX_SAT_FILE_LEN + 1) ||
            !txt[0]) {
            KERR("WARNING web cnf %s of %s refused: no text, or more than "
                 "%d bytes", kind, name, MAX_SAT_FILE_LEN);
            http_fail(fd, 400, NULL, "A file of 1 to 40000 bytes");
            free(txt);
            return;
        }
    }
    cnf(name, cmd, txt);
    free(txt);
    http_ok(fd, "ok\n");
}

static void handle_cnf_sat(int fd, char *body)
{
    handle_cnf_item(fd, body, "sat", topo_web_cnf_sat);
}

static void handle_cnf_lte(int fd, char *body)
{
    handle_cnf_item(fd, body, "lte", topo_web_cnf_lte);
}

static void handle_cnf_map(int fd, char *body)
{
    handle_cnf_item(fd, body, "map", topo_web_cnf_map);
}

/* {"name":..,"dir":..,"file":..,"txt":..} with txt last, or
   {"name":..,"dir":..,"off":1}: the a2b reads the profile and says why
   it refuses one */
static void handle_cnf_a2b_profile(int fd, char *body)
{
    char name[MAX_NAME_LEN], file[MAX_PATH_LEN], head[1024];
    char *txt = NULL, *p = strstr(body, "\"txt\":");
    int dir = -1, off = 0;
    snprintf(head, sizeof(head), "%.*s",
             p ? (int)(p - body) : (int)strlen(body), body);
    json_get_str(head, "file", file, MAX_PATH_LEN);
    body_int(head, "dir", &dir);
    body_int(head, "off", &off);
    if (!body_name(head, name) || (dir != 0 && dir != 1) ||
        !one_line(file) || strchr(file, '/') ||
        (!off && (!file[0] || (strlen(file) > MAX_A2B_PROFILE_NAME)))) {
        bad_params(fd, "cnf a2b profile", body);
        return;
    }
    if (!off) {
        txt = (char *) malloc(MAX_A2B_PROFILE_LEN + 1);
        if (!txt)
            KOUT("ERROR web cnf a2b profile: out of memory");
        if (!json_get_str(body, "txt", txt, MAX_A2B_PROFILE_LEN + 1) ||
            !txt[0]) {
            KERR("WARNING web cnf a2b profile of %s refused: no text, or "
                 "more than %d bytes", name, MAX_A2B_PROFILE_LEN);
            http_fail(fd, 400, NULL, "A profile of 1 to 40000 bytes");
            free(txt);
            return;
        }
    }
    topo_web_cnf_a2b_profile(name, dir, file, txt);
    free(txt);
    http_ok(fd, "ok\n");
}

/* POST /ctl/vnc-desktop {"name":<kvm>}: the url of its desktop, a kvm of
   the net only; the desktop itself is found in the topology when opened. */
static void handle_vnc_start(int fd, char *body)
{
    char name[MAX_NAME_LEN];
    char ctx[MAX_NAME_LEN + 32], resp_body[MAX_NAME_LEN + 32];
    body_name(body, name);
    if (!web_name_ok(name)) {
        http_fail(fd, 400, "the desktop of a kvm", "no name, or a bad one");
        return;
    }
    if (topo_web_kvm_id(name) < 0) {
        snprintf(ctx, sizeof(ctx), "the desktop of %s", name);
        http_fail(fd, 404, ctx, "the net has no kvm of that name");
        return;
    }
    snprintf(resp_body, sizeof(resp_body), "{\"url\":\"/vnc-%s/\"}", name);
    http_send(fd, 200, "application/json", resp_body);
}

static void handle_rma(int fd)
{
    play_stop_all();
    topo_web_rma();
    http_ok(fd, "ok\n");
}

/* The POST routes of /ctl/, the first whose name begins the path; size: of
   the body. A text escaped in json is twice its bytes at most. */
#define ITEM_BODY (2 * MAX_SAT_FILE_LEN + 2048)
static const struct t_route {
    const char *name;
    int size;
    void (*fn)(int fd, char *body);
    const char *label;                  /* of a body with a name only */
    void (*by_name)(char *);
} g_routes[] = {
    {"vnc-desktop",      512, handle_vnc_start},
    {"add-vm",          8192, handle_add_vm},
    {"add-cnt",         8192, handle_add_cnt},
    {"add-lan",          512, NULL, "add lan", topo_web_add_lan},
    {"del-lan",          512, NULL, "del lan", topo_web_del_lan},
    {"add-tap",          512, NULL, "add tap", topo_web_add_tap},
    {"add-nat",          512, NULL, "add nat", topo_web_add_nat},
    {"add-phy",          512, handle_add_phy},
    {"add-a2b",          512, NULL, "add a2b", topo_web_add_a2b},
    {"add-bt",           512, NULL, "add bt", topo_web_add_bt},
    {"add-sat",          512, handle_add_sat},
    {"add-lte",          512, handle_add_lte},
    {"add-nr",           512, handle_add_nr},
    {"cnf-sat",    ITEM_BODY, handle_cnf_sat},
    {"cnf-lte",    ITEM_BODY, handle_cnf_lte},
    {"cnf-map",    ITEM_BODY, handle_cnf_map},
    {"position",         512, handle_position},
    {"note",            2048, handle_note},
    {"poseth",           512, handle_poseth},
    {"cnf-a2b-profile", 2 * MAX_A2B_PROFILE_LEN + 1024, handle_cnf_a2b_profile},
    {"cnf-a2b",          512, handle_cnf_a2b},
    {"cnf-setting",     1024, handle_cnf_setting},
    {"add-c2c",          512, handle_c2c},
    {"del-node",         512, NULL, "del", topo_web_del_node},
    {"reboot-vm",        512, NULL, "reboot", topo_web_reboot_vm},
    {"save-vm",         1024, handle_save_vm},
    {"add-edge",         512, handle_add_edge},
    {"del-edge",         512, handle_del_edge},
    {"snf",              256, handle_snf},
    {"link",             256, handle_link},
    {"webshark-save",   8192, handle_webshark_save},
    {"wireshark-start",  256, handle_wireshark_start},
};

/* NULL for none */
static const struct t_route *route_of(const char *path)
{
    size_t i;
    for (i = 0; i < sizeof(g_routes) / sizeof(g_routes[0]); i++)
        if (!strncmp(path, g_routes[i].name, strlen(g_routes[i].name)))
            return &g_routes[i];
    return NULL;
}
