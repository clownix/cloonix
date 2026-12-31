========================
A network tested by a CI
========================

.. container:: inshort l2

   **Level 2, use.** The configurations of your routers in git, and at each push the network made, tested, erased, by
   GitHub, GitLab or a cron. **Read before:** :doc:`labfile`.

*my_lab* is a directory of your repository: its *lab.yml*, its *tests:*, the files of the machines. The test of a change
is one command, and its exit status::

    cloonix cli nemo apply my_lab --test

The job needs no root and installs nothing: it takes the toy, by a script of a few lines, *net_test.sh*

.. literalinclude:: ../ci/net_test.sh
   :language: sh

The images that the lab names are fetched by *apply*. *lab.tap* is in the format TAP, that the tools of test reports read,
*prove -e cat lab.tap* for one::

    1..2
    ok 1 - pc1  ping -c 1 -W 1 10.0.2.10   within 20
    not ok 2 - r1   ip route                   says "10.0.2.0/24 via 10.0.0.9"
    # it does not say 10.0.2.0/24 via 10.0.0.9
    #   10.0.2.0/24 via 10.0.0.2 dev eth1
    # 1 of 2 hold

The status is 0 when every test holds, and only then: not for a lab with a mistake, nor for one that could not be made.


On GitHub
=========

*.github/workflows/network.yml*

.. literalinclude:: ../ci/network.yml
   :language: yaml

The step *clownix/cloonix* is the file *action.yml* at the root of the sources: one *sudo* line, since Ubuntu 24.04
refuses to a user the container of the toy (:doc:`system`), then the script above.

.. container:: callout warn

   The script has been played by a user with no privilege, on a lab that passes, one that fails and one with a
   mistake: ten seconds each, the image there already. The step has not been played on the runners of GitHub.


Elsewhere
=========

On your own machine, a runner of GitLab of the kind *shell*, a cron: the same script, that *sudo* line done once. In a job
that runs in a docker container the toy needs the user namespaces, that docker refuses by default: not tried.

Where cloonix is installed (:doc:`installation`), the lines are::

    cloonix start nemo
    cloonix cli nemo apply my_lab --only --test
    cloonix stop nemo


What to test
============

* the way a packet takes: *r1 ip route get 10.0.3.10 says "via 10.0.12.2"*;
* what must not go through: *outside ping -c 1 -W 1 10.0.1.10 fails*;
* the neighbours: *r1 vtysh -c "show ip ospf neighbor" | grep -c Full within 60 says 2*;
* a cable lost: *cloonix cli nemo outage pc1 10.0.3.10 cut r1 eth1* gives the time without an answer.

A line that begins with *cloonix* is the client itself. The words of a test: :doc:`clients`.
