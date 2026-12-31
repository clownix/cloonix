=========================
Exercises: find the fault
=========================

.. container:: inshort l2

   **Level 2, use.** Networks that come with a fault inside: the student finds it and repairs it, the tests of the
   lab say when it is done. How a teacher makes one, gives it and checks the works. **Read before:** :doc:`labfile`.

One line, the same at each step::

    cloonix learn

It makes the network of the first exercise and tells what one sees, not why; one of its tests fails. When the net holds
another network, that of *cloonix try* for one, it asks before it deletes it::

    fix_old_name, names

    srv is reached by its address, not by its name

    pc1   pc2   srv
     |     |     |
    ---------------   10.0.1.0/24
    ...
    ok 1 - pc2  ping -c 1 -W 1 srv.lab     within 5
    ok 2 - pc1  ping -c 1 -W 1 10.0.1.40   within 5
    not ok 3 - pc1  ping -c 1 -W 1 srv.lab     within 5
    # where it stops: cloonix cli nemo ssh pc1 getent hosts srv.lab
    # 2 of 3 hold

    Find why, and repair it in the machine at fault; a shell in one of pc1 pc2 srv:
    cloonix cli nemo ssh pc1
    Then, or for a hint:
    cloonix learn

Typed again, it plays the tests. They fail: a hint, another at the next time, then the way to the answer. They hold: what the fault
was, and the next exercise. *cloonix learn list* says which are done, *cloonix learn 5* or *cloonix learn fix_no_answer* takes one.

================  =================================================  ================
name              what one sees                                      about
================  =================================================  ================
fix_old_name      a server is reached by its address, not by its     names
                  name
fix_half_lan      a server answers one machine of its lan, not the   masks
                  other
fix_wrong_door    a machine reaches its office, and nothing beyond   the gateway
fix_wrong_page    a server answers the ping, its page is refused     the lan, arp
fix_no_answer     a router reaches the server, the machine behind    routes
                  it does not
fix_going_round   a ping comes back with *Time to live exceeded*     routes, the ttl
fix_lost_half     half of a network is reached, the other half is    precise routes
                  not
fix_red_alone     the blue vlan crosses the trunk, the red does not  switches, vlans
fix_closed_port   a rule opens a port, which stays closed            a firewall
fix_big_page      the small page comes, the big one never            packet sizes
fix_deaf_router   two routers on one cable are no neighbours         OSPF
fix_idle_session  a session with the provider never comes up         BGP
================  =================================================  ================

They come with the bundle and with the toy, on the canvas in the list of *Play*, and start in some ten seconds. Their
images are *trixie*, *frr_trixie* and *nft_trixie*: *apply* gets the one that is not in bulk, and does nothing without it.
To have the three beforehand::

    cloonix get trixie frr_trixie nft_trixie

A toy with no image plays those that its own files are enough for; for another, *learn* says what is missing and names the
next one.


For the student
===============

.. image:: /svg/find_fault.svg
   :align: center
   :width: 100%

1. **See it.** *cloonix learn*, or play the lab on the canvas, read its text, type the ping that fails. On the canvas the tests
   are at the top of the Comments, a tick or a cross each.
2. **Follow the packet.** Does the question leave, does it arrive, does an answer leave? A double-click on a dot, or
   *sniff*, says it at each cable. Then what the machine at that place knows: *ip route*, *ip neigh*, *vtysh*, *nft list
   ruleset*. Search first: *cloonix cli nemo why pc1 srv* does this step for you (:doc:`clients`), and often names the
   fault.
3. **Repair**, in a shell of the machine at fault, a double-click on it, then ask again, by *cloonix learn* or by the line of
   any lab. Both leave what was typed in a machine::

       cloonix cli nemo apply fix_no_answer --test

   On the canvas, *Check* plays the tests again; all of them ticked, it says bravo.

4. **The answer**, when you have searched, is *cloonix learn answer*, or the last line that the lab proposes: the cause, and what
   to type in which machine::

       cloonix cli nemo ssh pc1 cat /answer

   In the Comments each of these lines is folded: *show* opens it.

*cloonix learn again*, or *cloonix cli nemo del all* and *apply*, give the fault back.

What was typed is lost with the machine. To keep a repair, or to hand it in, repair the file: a copy of the lab, the file of
the machine corrected in it, *mine/r1/etc/routes.sh* or another, then the copy applied. The machine is made again from its
new file::

    cp -r /usr/share/cloonix/demos/labs/fix_no_answer mine
    cloonix cli nemo apply mine --test

In a toy the labs are in its directory, *rootfs/cloonix/cloonfs/share/cloonix/demos/labs*.


For the teacher
===============

Making one
----------

Take a lab that works, then put one fault in it. Any lab does: *cp -r /usr/share/cloonix/demos/labs/ospf_ring fix_mine*.

* The fault goes in a file of a machine, *fix_mine/r3/etc/frr/frr.conf*, or in its *run:*. An address or a delay of
  *links:* is no place for it: *apply* puts those back, over the repair of the student.
* *about:* says what one sees, and what works.
* *tests:* one that fails by the fault, one that holds, so that he knows what is good, and one against the easy way out: in
  *fix_closed_port* another port must stay closed, since a firewall with no rule left is no repair. A short *within* for what
  fails: that time is waited.
* *try:* where to look; at the end the answer, a file */answer* in one of the machines, that is *fix_mine/pc1/answer*.

::

    tests:
        - r1   ping -c 1 -W 1 10.0.2.10   within 5
        - pc1  ping -c 1 -W 1 10.0.2.10   within 5
    try:
        "the ping of pc1 where it leaves r1": sniff r1 eth1 --dump icmp
        "the answer, when you have searched": ssh pc1 cat /answer

Play it as it is, the fault must fail; type your answer, everything must hold.

Giving it
---------

The directory in one file, that *apply* takes as it is, and that can be dropped on the canvas::

    tar czf fix_mine.tar.gz fix_mine
    cloonix cli nemo apply fix_mine.tar.gz --test

A student needs no root on his computer to play it: :doc:`cloonix-toy`. For an examination, take out */answer* and its line,
and know that *why* finds most of the simple faults: ask for the way the student took, not for the line alone.

Checking the works
------------------

Each hands in his directory repaired, *alice.tar.gz*, *bob.tar.gz*. The exit status is 0 when every test holds, and the lines
*ok*, *not ok* are the TAP format::

    for work in *.tar.gz; do
        cloonix cli nemo del all
        cloonix cli nemo apply ${work} --test > ${work%.tar.gz}.txt 2>&1 \
            && echo "${work} ok" || echo "${work} ko"
    done
    grep "^not ok" *.txt

The tests played are those of the work; to play yours, *cloonix cli nemo test fix_mine* after the *apply*.

A lab runs commands in its machines, not on your computer. It can ask for a directory of yours, by *add: vmount=*: *apply
--dry* says it and does nothing (:doc:`labfile`).
