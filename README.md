![cloonix](httpdoc/img/smile-cloonix-title.png)

**A laboratory of networks, on one Linux computer.** Virtual machines and
containers joined by cables, wifi, Bluetooth, a satellite, LTE and 5G cells: a
root shell in each machine, a packet capture on each cable, all of it in a web
page or typed as command lines.

![a ping followed on the canvas, from pc1 to boat, by three routers, a slow line and a satellite](httpdoc/img/ping-followed.png)

* **To learn**: 113 demos that make a course, 19 labs, 12 networks with a fault
  to find, one after the other by *cloonix learn*.
* **To find a fault**: *cloonix cli nemo why pc1 srv* follows one ping on every
  cable, there and back, and says where it dies, and why.
* **To teach**: a lab is one file, *lab.yml*, with its tests; the same for the
  whole class, checked by one command. On one server each student has his own
  toy and his own net, with no root.
* **To build**: the real programs, FRR, BIRD, bind, strongSwan, hostapd,
  unchanged; a network tested in a CI.
* **Small**: 12 MB, its own virtual machine monitor and containers, no qemu, no
  docker, no service that runs while no network is started. The network of your
  computer is not changed.

The site is https://clownix.net, the documentation https://clownix.net/build-user/user.html.
Version 102, for any x86-64 linux, under the AGPLv3; the licences of what it
carries are in *cloonfs/share/cloonix/licences*.


## First network, no root

The toy is one directory of your account. It uses *python3*, 3.9 or later, and
*xz* for *tar*; on debian and ubuntu:

```
sudo apt install python3 wget xz-utils uidmap
```

Ubuntu 24.04 and later refuse its container until:

```
sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0
```

Then, with no root:

```
wget https://clownix.net/downloads/cloonix-toy.tar.xz
tar xf cloonix-toy.tar.xz
cd cloonix-toy
./bin/cloonix try
```

The canvas is https://127.0.0.1:4444, user *nemo*, password *nemoclown*; the
browser warns once about the certificate, *Advanced*, then *Proceed* or *Accept
the Risk and Continue*. This password is public: on a network shared with
others, change it first, in *rootfs/cloonix/cloonfs/etc/cloonix.cfg*.
`./bin/cloonix stop` ends it, `./bin/cloonix start` starts it again, empty.


## Installed for every user

| | |
|---|---|
| debian, ubuntu | `sudo apt install ./cloonix_102_amd64.deb` |
| fedora, rocky | `sudo dnf install --nogpgcheck ./cloonix-102-1.x86_64.rpm` |
| opensuse | `sudo zypper install --allow-unsigned-rpm ./cloonix-102-1.x86_64.rpm` |
| arch | `sudo pacman -U cloonix-102-1-x86_64.pkg.tar.xz` |
| alpine | `sudo apk add --allow-untrusted ./cloonix-102-r0.apk` |
| any other | `cloonix-bundle.tar.gz`, then `sudo ./install_cloonfs` |

These files are on https://clownix.net/downloads.html. Then each user, with no root:

```
cloonix check                          # what this machine lacks, the repair
cloonix try                            # a first network
cloonix learn                          # networks to repair, one by one
cloonix report                         # the file to join when you tell of a problem
```

Twelve more toys have one subject each, its images inside, *cloonix-<name>-toy.tar.xz* on the same page: frr, bird,
suricata, bind, asterisk, strongswan, ovs, transport, housekeeping, sat, lte, wifi.


## Two machines and a ping

With the toy, in its directory, first: `export PATH=${PWD}/bin:${PATH}`. *del all*
erases the network that *try* made; the first `add` fetches the image *trixie*.

```
cloonix start nemo
cloonix cli nemo del all
cloonix cli nemo add cnt pc1 eth=1 trixie
cloonix cli nemo add cnt pc2 eth=1 trixie
cloonix cli nemo plug pc1 eth0 lan1
cloonix cli nemo plug pc2 eth0 lan1
cloonix cli nemo cnf pc1 eth0 ip=10.0.0.1/24
cloonix cli nemo cnf pc2 eth0 ip=10.0.0.2/24
cloonix cli nemo ssh pc1 ping -c 3 10.0.0.2
cloonix stop nemo
```


## In this tree

| | |
|---|---|
| `cloonix/` | the client in python, the daemons in C in *cloonsrc* |
| `demos/` | the demos and the labs |
| `httpdoc/` | the site and the three books, built by `cd httpdoc && ./cmd` |
| `debug/` | the tests |
| `vm_create/` | the images of the machines |
| `build_tools/`, `toy_targz/` | the bundle, the packages, the toys |

To compile it: https://clownix.net/build-dev/doc/building.html
