======================
The configuration file
======================

.. container:: inshort l2

   **Level 2, use.** The nets of *cloonix.cfg*: names, ports, passwords; a net
   reached from another machine. **Read before:** :doc:`first-demo`.

One machine runs several nets at once. Each has a block in one file, which the
server and the client both read::

    /etc/cloonix/cloonix.cfg                        a package
    /usr/libexec/cloonix/cloonfs/etc/cloonix.cfg    the bundle
    <toy>/rootfs/cloonix/cloonfs/etc/cloonix.cfg    a toy

::

    CLOONIX_NET: nemo {
      cloonix_ip       127.0.0.1
      cloonix_port     45211
      cloonix_passwd   nemoclown
      cloonix_web      4444
      c2c_udp_ip       127.0.0.1
      c2c_udp_port_low 51713
    }

======================  =======================================================
key                     what it is
======================  =======================================================
cloonix_ip              the address where the clients find the server
cloonix_port            the tcp port of the command line
cloonix_passwd          the password of the command line and of the canvas
cloonix_web             the https port of the canvas; without it, no canvas
c2c_udp_ip              the address where a distant net sends its c2c
c2c_udp_port_low        the first of a hundred udp ports for the c2c of this net
======================  =======================================================

.. image:: /svg/net_ports.svg
   :align: center
   :width: 100%

The user of the canvas is the name of the net, *nemo*; the password shipped is
that name followed by *clown*. It is public: change it before others can reach
the machine, or before a guest you do not trust runs in a net (:doc:`safety`).

The nets delivered, one per user or per experiment::

    name  cloonix_port  cloonix_web  c2c_udp_port_low
    nemo  45211         4444         51713
    mito  45212         4454         52713
    fido  45213         4464         53713
    cucu  45217         4474         57713    at 10.7.7.1
    lolo  45218         4484         58713    at 10.7.7.2
    endu  45219         4494         59713    at 192.168.100.175
    bake  45214         4504         54713     used by the image builders
    oven  45215         4514         55713     used by the tests

*cucu*, *lolo* and *endu* have the *cloonix_ip* of other machines: put 127.0.0.1 or your address
in its place before you start one, else the client does not reach it.


Change a password
=================

A running net answers only to the password it started with, so stop it first. A password is
31 characters at most, letters, digits, *-* and *_*. In the block of the net, one line holds it, *cloonix_passwd   nemoclown*:
change its second word with an editor, or by *sed*, here to *my-own-word*. With a package::

    cloonix stop nemo
    sudo sed -i 's/nemoclown/my-own-word/' /etc/cloonix/cloonix.cfg
    cloonix start nemo

With the bundle, the same with the other file::

    sudo sed -i 's/nemoclown/my-own-word/' /usr/libexec/cloonix/cloonfs/etc/cloonix.cfg

With a toy, in its directory, with no *sudo*; the first line is for one that runs::

    ./bin/cloonix stop
    sed -i 's/nemoclown/my-own-word/' rootfs/cloonix/cloonfs/etc/cloonix.cfg
    ./bin/cloonix try

Every net of the file at once, here for a package, also when the password was changed before::

    sudo sed -i -E 's/^( *cloonix_passwd +).*/\1my-own-word/' /etc/cloonix/cloonix.cfg

The canvas then asks for the user, still *nemo*, and the new password. Then change the copies of the file on the other
machines. An upgrade keeps your file.


Add a net
=========

A toy does it by itself: the first *cloonix start alice* of a new toy makes the net *alice*. Else
copy a block, change its name and every number, then *cloonix start <name>*. Two
nets of one machine differ by their three ports. The names *bulk* and
*bulk_host* are refused.

The file delivered has five nets for this machine, *nemo*, *mito*, *fido*, *bake* and *oven*. When more accounts share a
package, each wants his own. This adds thirty, *s1* to *s30*, a password drawn for each; the file of the bundle is the one
above::

    for i in $(seq 1 30); do
      p=$(python3 -c "import secrets; print(secrets.token_hex(8))")
      printf 'CLOONIX_NET: s%d {\n  cloonix_ip 127.0.0.1\n  cloonix_port %d\n  cloonix_passwd %s\n' $i $((45300+i)) $p
      printf '  cloonix_web %d\n  c2c_udp_ip 127.0.0.1\n  c2c_udp_port_low %d\n}\n' $((4600+i)) $((20000+100*i))
    done | sudo tee -a /etc/cloonix/cloonix.cfg

The student 7 types *cloonix try s7*: its end gives his address, his user and his password. The accounts read this file, so
the passwords of the others: :doc:`safety`.


Reach a net from another machine
================================

Both tcp ports listen on every address of the host. A browser needs only
*https://<ip>:4444*; the command line needs its python files copied there: section *Another
machine* of :doc:`clients`. On a machine that has an installed cloonix too, *cloonix list* says
on which nets the file of the client and the installed one disagree.

A firewall lets in 4444 for the canvas and 45211 for the command line. The first line is for
fedora, rocky and opensuse, until the next boot; typed again with *--permanent*, for good. The second is for ubuntu, when
*ufw* is on::

    sudo firewall-cmd --add-port=4444/tcp --add-port=45211/tcp
    sudo ufw allow 4444,45211/tcp

For a c2c between two machines it lets in the range of udp ports, *c2c_udp_port_low* and
the 99 above; a net serves five c2c at a time.
