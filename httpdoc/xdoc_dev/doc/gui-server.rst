==================================
cloonix-gui-server and the canvas
==================================

.. container:: inshort l2

   **The processes.** The server of the canvas: no tcp port, one thread per
   connection, the routes, the bounds, the page, a demo played. **Read
   before:** :doc:`client-paths`.

Source: *cloonsrc/jscloonix*, C and javascript. *cloonix_gui_server.c* includes the *web/\*.c* files
directly: the order of its includes matters.

.. image:: /svg/gui_srv.svg
   :align: center
   :width: 100%


It binds no tcp port
====================

*http_server_init* listens on one unix socket, *<proxyshare>/proxy_pjsweb.sock*, where proxymous gives what came on
the https port, decrypted. The server sees plain http, and asks the password there.


One thread per connection
=========================

*http_server_thread* polls the listener and starts a pthread per connection, its state in *__thread* variables.

These threads never send on doorways: the hmac key, the rpc buffers and the tx queues belong to the main loop. A
request of the canvas is queued by *job_post()* of *topo_web.c* and sent by that loop, woken by a pipe (*job_rx()*).


The routes
==========

*web_http.c* is the dispatcher. Before any routing, at the top of
*handle_conn*::

    the header       its end within MAX_HDR, 16384 bytes, else a 431,
                     and within HDR_WAIT_S, 30 s
    auth_ok          web_auth.c, basic, the net name and cloonix_passwd, on the secure socket only
    sender_is_ours   Origin against Host for a websocket or a POST; a GET has
                     none, its Sec-Fetch-Site says another site: a 403, but for
                     a link followed to a page, nothing under /ctl/

The body of a POST is read by *read_body* within 30 s, at most the bound of its verb: 254 to 8190 bytes, some 80 kB
for the verbs that carry a file; a longer one is not read and the verb sees an empty body. Every refusal is a KERR, but
the 401 of a request with no credentials, the start of every login. A wrong password is answered after a second,
128 of them waiting at most. The password of the net comes in *CLOONIX_PASSWD*,
never on the command line, which ps shows, and is taken out of the environment before any child.

Then::

    static files
    /ctl/<verb>      topo commands start stop add-vm add-cnt add-lan del-lan
                     add-tap add-nat add-a2b add-sat add-lte add-nr add-bt
                     add-c2c add-phy add-edge del-edge del-node link
                     rma, a POST only
                     position poseth note cnf-a2b cnf-a2b-profile cnf-sat
                     cnf-lte cnf-map cnf-setting snf
                     reboot-vm save-vm
                     wireshark-start webshark-save vnc-desktop
    /topo /images    the websockets of the topology and of the images
    /play /rec       the demo player, the record panel
    /files/list /files/get    the demos and the records
    /sh-<net>/<kind>/<vm>/ws  a terminal: ssh the exec pipe of the guest,
                     shk the serial console of a kvm, box the console of a
                     container
    /vnc-<kvm>/      a desktop: the page, novnc under /novnc/, the websocket
                     bridged to the vnc socket of its cloonix-kvm
    /ws-<sock>/      a webshark, relayed to its unix socket

A word of the browser that becomes part of a path, or the name of an item, passes *web_name_ok*: no slash, no backslash,
no quote, no control character, no *..*, no leading dot. A directory under the share passes *safe_subdir*, the same for
each of its parts. What is not there is a 404 with a WARNING.

Every answer tells the browser to take its content for the type it says, and no other site to show it in a frame or to use it
(*http_head()* of *web_ws.c*). The canvas has a content security policy: its own scripts run, no other (*web_ctl.c*).

A desktop is found by the name of its kvm in the topology (*topo_web_kvm_id*). A terminal refused once its websocket is
open gets its reason in red and a close frame (*sh_refuse*); its page stops trying on *KO_name_not_found* and
*NO_CXP_SERVER*, and tries again on *KO_ping_to_agent*.


Bounds
======

::

    MAX_PUSH_WS   64      browsers on /topo, on /images: one more gets a
                          close frame and a WARNING
    WS_RX_MAX     2 MB    a frame from a browser: a longer one closes its
                          websocket with a WARNING
    WS_SEND_S     5 s     a send taking nothing on /topo, /images, /play,
                          /rec: that websocket shut with a WARNING
    WS_QUEUE_MAX  8 MB    frames waiting for a browser on /topo, /images:
                          past it, that websocket shut with a WARNING
    HDR_WAIT_S    30 s    the whole of the request header, of the body of
                          a POST, however slowly its bytes come
    MAX_PROCS     32      websharks: the 33rd start a 503 and a WARNING
    MAX_CMDS_WAIT 64      requests of /ctl/commands waiting for the server:
                          one more a 503 and a WARNING
    JOB_MAX       1000    requests of the browsers waiting for the main
                          loop: one more dropped, a WARNING by say_due

**A slow browser holds nobody.** One on /topo or /images has a writer thread (*t_ws_client*): what is broadcast is queued
for it, and the main loop never waits on its socket. *ws_bound* gives the socket a send timeout: a frame is written whole
or the socket shut. /play and /rec write from their own threads, with a lock per socket and the same timeout. A shell or a
desktop has a bridge thread and no timeout; a paste longer than the room of the pty waits in *ws_pty_bridge*, the output
still sent. The page of a shell tells what its terminal has shown, *{"ack": <bytes>}* in a text frame (*termShown* of
*cr-term.js*): with *SHELL_AHEAD*, 1 MB, not shown yet, the pty is not read, and the program of the guest waits. A
terminal shows some 15 MB/s, xterm drops what waits past 50 MB. A page out of sight, whose timers are slowed, tells it at
once: nothing waits for it. A client that tells nothing gets everything.

**A child dies with the server.** A webshark and a console have a watchdog that kills them when the gui server dies. One
stopped is reaped before the answer (*child_stop*: the signal, then SIGKILL after 2 s). A child closes the descriptors of
the server before its exec (*child_close_fds*).

**A webshark is held** (*web_confine.c*): it reads what the guests send, with the dissectors of wireshark. Before
its exec it gets *no_new_privs* and landlock: it reads and runs the directory of the canvas and those of the libraries of the gui server itself
(*webshark_libs()*), reads the captures of the net, makes its socket beside them, writes no file, runs no other program of cloonfs; from linux 6.7 it opens no tcp, from 6.12 it signals nobody. The file of its *Save* is
written by the gui server (*web_save.c*, */ctl/webshark-save*), in the home of the user and nowhere else.
*debug/sub_webshark_confined.py* puts a thief in its place.


What a browser is told
======================

The state of the canvas in *topo_web.c* is changed by the main loop, and broadcast, under *g_canvas_mtx*. A new browser gets
under it, in this order, the topology, the layout, the state of every machine, the pending lans: no snapshot is torn, none
comes after a broadcast it misses.

  * **The layout** is the *x= y=*, *angle=* and *note=* that the main server replayed when the gui server subscribed, and
    pushed since. A topology with no object empties it.
  * **A pending lan** is drawn with nothing plugged on it yet, 64 at most, for every browser. It leaves the list with its
    first plug or by *del-lan*.
  * **A green port.** The topology gives an interface *eths* once its capture is up, not when *sniff=on* is accepted
    (*snf_shown* of *snf.c*). An air is told the same way: *vwif_endp_type* on every radio, then *"air":[{"name","etype"}]*
    for the page. A sniff off from the canvas closes the webshark first (*snf_webshark_stop*); a PcapRec on it refuses it.
  * **A note** is an *item_note* {name, txt}, kept by *layout_store.c*, sent to every subscriber, replayed to a new one, and
    sent empty when its item goes. *recv_item_note* refuses one that a line of *dump commands* cannot hold.
  * **A cut cable** is a 1 in the *down* list that the topology gives each cnt and kvm, one per interface.


What a browser asks
===================

The 200 of a POST says that the request is queued. Its answer comes later on */topo*, to every browser, *{"type": ...,
"ok":1|0, "txt":...}*, sent by *topo_web_cnf_answer*, which knows it by its tid::

    POST /ctl/       its json                          sent as             tid, the type of the answer
    cnf-a2b          a slider of Tune a2b              a2b_cnf             7   a2b_answer
    cnf-a2b-profile  {name, dir, file, txt}            a2b_cnf             7   a2b_answer
                     or {name, dir, off:1}
    cnf-sat          {name, cmd[, txt]}                sat_cnf             8   sat_answer
    cnf-lte          the same, an lte or an nr         lte_cnf             9   lte_answer
    cnf-map          the same, "-" the map itself      map_cnf             10  map_answer
    cnf-setting      {name, kind, cmd}, kind cnt nat   cnt_cnf nat_cnf     11  setting_answer
                     lan or c2c                        lan_cnf c2c_cnf
    link             {name, num, up}, up 0 cuts        link_cnf            11  setting_answer
    note             {name, txt}                       item_note           11  setting_answer
    add-sat          {name, gateways, terminals}       sat_add             11  setting_answer
    add-lte          {name, enbs, pdns, ues}           lte_add             11  setting_answer
    the other menus  an add, a del, a plug, a sniff                        11  setting_answer

*cmd* is one line of the words of a cnf, *txt* the file of its key, last in the json. *cmd show* is answered by an ok whose
text is the state, which *cr-sat.js*, *cr-lte.js* and *cr-map.js* draw. A place and an angle go with the tid 0, whose answer
is ignored. An unknown *kind*, or a control character in *cmd*, is a 400. Each request of */ctl/commands* waits for the
answer to its own tid, 5 s at most, then a 504.


The page
========

Plain javascript, no framework, no build step, the files listed in
*cloonix.html*::

    cr-topo-core.js  cr-topo-draw.js  cr-tidy.js  cr-term.js
    cr-topo-panels.js  cr-topo-menu.js  cr-wire.js  cr-notes.js  cr-settings.js  cr-play.js
    cr-lab.js  cr-reach.js  cr-map.js  cr-traffic.js  cr-address.js
    cr-picture.js  cr-pcaprec.js  cr-tune.js  cr-teach.js  cr-rma.js
    cr-a2b.js  cr-sat.js  cr-lte.js  cr-walk.js

**The colours** are written once, *LOOKS* of *cr-topo-core.js*, a dark ground and a light one: the canvas draws with
*g_look*, the page has each as a variable, *var(--ink)*, its classes (*btn*, *menu*, *panel*, *dialog*, *list*) are in
*cloonix.html*, a tab of its own takes both (*TAB_HEAD*), webshark reads the choice in the same *localStorage*.
*check_canvas.js* reads the contrast of each pair, 4.5 for a text.

What the name of a file does not say:

  * *cr-wire.js*: a cable drawn. The drag of a port turns it along its machine, as ever; past it, *wireMove()*, a cable
    comes out. Between two ports its lan is named as *link_name()* of the client does.
  * *cr-teach.js*: *teach()* is called by *post()* for each request that the server took: *LINES* gives its line of
    cloonix. *teachUndo()* gets *dump lab* before a gesture that takes away, *undoLast()* gives it to *apply*, without *--only*.
  * *cr-walk.js*: a ping followed, the lines of *why --lines* drawn.
  * *cr-reach.js*: the text of *dump reach* as a table, *reachRead()*.
  * *cr-tidy.js*: the places, by the number of cables between two items (stress majorization, from the two directions
    of a classical scaling, *tidySpread*); while cables cross, other beginnings for 300 ms, the fewest crossings kept. A
    lan of two ends is a cable there, put in its middle after (*tidyMiddles*). The ends of a lan of three or more are
    left out too, then put on a circle around it (*tidyFans*, *tidyFan*); at most 500 items besides them. *g_tidied*
    then holds the net: *forceLayout()* pushes nothing,
    an item dragged moves alone (*tidyLinks*, *tidyRoom*), until one comes that nobody placed.
  * *cr-address.js*: the addresses read in *dump lab*; those given are written in its text, *dhcp* on the lan of a nat,
    then applied.
  * *cr-settings.js*: the settings of the items with no panel, one menu line each (*settingsMenu*, *settingsLanMenu*), the
    refusal shown (*settingAnswer*).
  * *cr-topo-draw.js*: *portAngles()* keeps two ports of an item apart, *drawName()* puts a name where no cable is.
    *drawItems()* paints the net on what it is given, the canvas of the page or the *SvgPen* of
    *cr-picture.js*: one drawing, the screen and the svg. The png is made of that svg.
  * *cr-topo-menu.js*: *touchAsMouse()* makes of the fingers the events of a mouse, the rest of the canvas knows no touch.
  * *cr-lab.js*: a lab dropped, or the one *dump* gives of the net, is opened as a text (*labAsk*), then goes to /play as
    a tar in base64, under a header line of its own, *apply* or *dry*, with *--only* or not. The host decodes it for *cloonix cli <net> apply -*: *lab_script* of *web_ctl_play.c*
    lets nothing else than base64 through, no line of it is one for the shell. *take* goes the same way for a lab of
    the list of the Demo panel, *demos/labs*: its name alone, of letters, digits and _. *test* takes checks in base64,
    *why* two or three words of letters, digits and *_ . : -*, none that begins by a dash, *reach* nothing. *labRun()* asks
    one of these with no panel.
  * *cr-notes.js*: the notes, drawn under their item, and the outline of the items of a step (*canvasHighlight*).

*cr-term.js* is what the canvas and the page of a terminal have in common.

Two kinds of boxes: a panel (*makePanelShell*) lives on the canvas, by its item, and goes to a tab; a window
(*itemWindow*, *windowButton*) stays over it, for the settings.

A panel under the canvas is resized through it: *panelBorderAtScreen* finds the border zone, *data-rdir*, just under the
canvas, unless an item is drawn there.

A page emptied, four seconds without a beat or the net down, closes its websocket once the beat is back: a new one brings a
whole snapshot (*g_cleared*). The layout asks no frame once at rest (*runLayout* wakes it), and the leds are drawn once a
frame (*drawSoon*).

Every websocket url is built from *location.protocol* and *location.host*. After a close, *whenServerUp* of
*cr-topo-menu.js* fetches */favicon.ico* until it answers, then opens the websocket: a browser delays a websocket to an
address where one failed, not a fetch. noVNC needs *window.isSecureContext*, which https gives from any address.

The build stamp of the scripts is written by *jscloonix/cmd* into the header. *make* in *jscloonix/jscloonix* builds the
server only: the scripts reach an installation through *layout_cloonfs* and *install_cloonfs*.


Playing a demo
==============

The browser sends the name of a demo, never its text. *play_read* of *web_ctl_play.c* reads the demo from the disk of the
server, its name checked by *web_name_ok* and *safe_subdir*, its first line a shebang; *host_play* hands the text to
proxymous over *proxymous_demo.sock*. A refusal, *play_ko*, is a *[KO* line with its reason and *[DONE ok=0 ko=1]*, and a
WARNING. A demo stopped by */ctl/rma* ends with *[KO stopped, everything deleted]*.

Then each *O <line>* of the job goes to the panel, and each text frame of the panel to the job as *K <text>*, which
*demo_exec.c* writes on the stdin of the demo. *CLOONIX_DEMO_KEY=1* tells the demo that a key can come (*pause()*),
*CLOONIX_DEMO_STORY=1* that its history is wanted (*story()*). *cr-play.js* sorts the lines, *playLine*::

    "#story# text"      event story   the history, never written in the log
    "cloonix ..", "tar .."  event cmd written in the log, folded under the step
    "[DONE ok= ko=]"    event end     the verdict of web_ctl_play.c
    "[KO ...]"          event note    red
    ">>> ...", blank    log only
    anything else       event note    the demo on stderr
                                      or pause(): amber, red on an error word

**The Comments panel.** Every event is kept in *hist.events* and drawn by *historyDraw*; closing the panel drops the DOM
only, *historyOpen* rebuilds it. A story line ``[ 12.3s] text`` (*step()*) or ``N. text`` opens a section, *sectionNew*, with
its chip: green when the next one opens, red on a failed end. *parseAbout* takes the About view from the docstring of the
demo. *Save* writes the events as markdown (*historyMarkdown*). A sniff line becomes a capture, its display filter made from
the tcpdump one by *sniffToDisplay*; *portrange* is left out, the capture then opens unfiltered. *hist.userOff*, set by the
button or by the close of the panel, keeps the next Play from opening it.

**all.py** marks each demo it plays with *#demo# n/N <path> <line>*, which empties the panel, and *#demoend# <path> <exit
code>*: 0 the end, 3 a demo that cannot run here, else a failure; it stops after both.

**The voice.** A demo says its opening phrase, and, played alone, the line of each act (*voiceActs*, *voiceQueue*). A failure
plays *audio/demo_failed.ogg*, then *voiceFailure* gives the reason to the speech synthesis of the browser, when it has an
english voice. The clips come from *debug/demo_voice.py* (:doc:`demo-rules`).

.. image:: /svg/demo_play.svg
   :align: center
   :width: 100%
