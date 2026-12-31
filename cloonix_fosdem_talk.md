# FOSDEM talk proposal: cloonix

## Submission fields

**Title**
cloonix: from an Ethernet cable to a 5G cell, a network lab in one tarball

**Suggested tracks**
Network devroom (first choice), Virtualization and Cloud Infrastructure devroom (second choice), Lightning talks (fallback, condensed version below).

**Format**
Talk, 25 minutes (20 minutes of content plus 5 minutes of questions), with a live demo.

**Abstract (short, for the schedule page)**
Building a realistic network lab on Linux usually means installing a pile of host packages, choosing between VMs and containers, and giving up on radio. cloonix takes another path: everything it runs, from the virtual machine monitor to the containers and the Wireshark dissectors, ships inside its own tree, so nothing comes from the host but the kernel, and python3 for the client. In one topology you mix KVM guests and containers, all Linux, and join them by cables, by wifi on mac80211_hwsim radios, by Bluetooth Low Energy, by a DVB-S2/RCS2 satellite or by the cells of an LTE or 5G network, every frame captured and decoded in the browser. This talk shows how it is built and what that design costs, and runs a live lab from an empty canvas to a phone handed over between two cells.

**Description (long)**
cloonix is an open-source Linux network virtualization platform. Its guiding rule is that the user should never fight the tool: the software repairs what it can, accepts as many user mistakes as it can, and depends on nothing installed on the host.

Its goal is the emulation, on one computer, of the communications in most use, in their diversity: the cable (Ethernet and IP), the radios nearby (wifi and Bluetooth Low Energy), the satellite (DVB-S2 and DVB-RCS2) and the cellular network (LTE and 5G NR), each with its frames and the same IP above them.

The talk covers:

- **The self-contained design.** Every binary and library cloonix uses lives under its own tree. The same release runs unchanged on Alpine, Arch, Fedora, Rocky, openSUSE Leap, Debian trixie and Ubuntu, which an automated test bench checks on each distro. A "toy" variant runs entirely as a normal user, with no root install at all.
- **One lab, two kinds of guests.** KVM machines and containers sit in the same topology and are cabled the same way, through bridges of the Linux kernel. Sixty FRR routers in containers are up and converged in OSPF in about a minute; VMs give you a kernel of their own, started by 7500 lines of C on `/dev/kvm`, with no BIOS and no bootloader.
- **Wifi that behaves like wifi.** Wireless interfaces use mac80211_hwsim radios, and cloonix acts as the radio medium. Airs are named like lans, so several isolated wireless networks can coexist, and an air can hold radios from both containers and VMs. Captures of an air show real 802.11 frames. A machine placed on the map of the lab is heard by its distance.
- **Radios that are not in the kernel.** A satellite system, an LTE network and a 5G network are one C process each, on a clock of 1 ms: the frames of DVB-S2/RCS2, the MAC, RLC, PDCP and NAS of the 3GPP are built byte for byte, each reception is decided from its signal to noise ratio, and the machines behind a terminal or a phone run ordinary software. What is real, and what is modelled, is said for each.
- **The plumbing.** The NAT has no TCP stack of its own: the segments of a guest are shown to the kernel in a private network namespace, which ends the connection, and the bytes are spliced to an ordinary socket of the host, 32 Gbit/s from a VM to the host on four cpus, with no privilege. Labs on different hosts are joined with cloonix-to-cloonix links. A packet-loss, delay and rate shaper sits on any link.
- **Seeing what happens.** A browser GUI draws the topology, opens consoles and desktops, and captures traffic in a built-in browser packet viewer. Every action in the GUI corresponds to a plain command line, and the GUI can print the commands that rebuild the current lab.
- **Teaching.** cloonix ships a course of demos organised in packages, from the cloonix items themselves to routing (FRR, BIRD), security (IPsec), DNS, wifi, satellites, LTE and 5G: 113 demos in fifteen packages. Each demo is a short python script that prints every command it runs, so students learn the low-level commands rather than a black box. Nineteen labs are kept as files of yaml with their tests, and twelve more come with a fault inside: the student finds it, repairs it, and the tests of the lab tell him when it is done.
- **Testing a tool that must not fail.** Non-regression suites, randomised soak tests, fault injection and saturating flows are used to find leaks and races; the talk shares a few of the bugs they caught.

The audience is anyone who builds network labs: network engineers, students and teachers, developers who need reproducible multi-node test setups, and people working on wireless.

**Speaker bio**
Vincent Perrier, known as clownix, is the developer and maintainer of cloonix. He works across the whole stack, from the C daemons that run the machines, the lans and the containers to the JavaScript web interface.

**Links to include in the submission**
- Project site: https://clownix.net
- Source repository: https://github.com/clownix/cloonix
- Short screencast of the web GUI: [add the URL — strongly recommended, reviewers watch these]

---

## Talk plan (25 minutes)

| Time | Section | Content |
|------|---------|---------|
| 0:00–2:00 | The problem | Why lab tools hurt: host dependencies, "VMs or containers", no radio, labs that do not survive a distro upgrade. |
| 2:00–5:00 | The cloonix answer | The goal: the four media of digital communication in one lab, the cable, wifi and Bluetooth, the satellite, LTE and 5G. One tree, nothing from the host. The two deliveries: the bundle and the rootless toy. The distro list proven by the test bench. |
| 5:00–8:00 | Architecture | Server, the lans, KVM and container guests, the NAT, c2c links, the single suid helper, the TLS command port and the password-protected https GUI. One diagram. |
| 8:00–15:00 | Live demo | See the demo plan below. |
| 15:00–17:30 | The radios in depth | hwsim and cloonix as the medium of the wifi; a cell in one C process, TTI by TTI; what is real and what is modelled. |
| 17:30–19:30 | Teaching and testing | The demo course for students; the soak and stress suites and two or three bugs they found. |
| 19:30–20:00 | Call to action | Try the toy, run a demo, send feedback. Project URL on screen. |
| 20:00–25:00 | Questions | |

## Live demo plan

Prepare everything beforehand: images in /var/lib/cloonix/bulk, mac80211_hwsim loaded with modprobe, the net already started, the browser logged in to the https GUI. Keep a pre-recorded video of the same demo as a fallback in case the venue network or the laptop misbehaves.

1. Show the empty canvas of the running net.
2. Run the simplest wifi demo from the Demo panel (two containers pinging over the air), so the room sees the topology appear, the Comments panel explain it and the ping succeed.
3. Run the container-to-VM wifi demo, then double-click the air to open the packet viewer and show 802.11 frames, using the Data only button to filter down to the frames that carry a payload.
4. Play cellular/handover.py: a car between two cells, no ping lost, then the same with the handover off. Open the webshark of the lte on the handover command.
5. Click "Commands" to show the plain command lines that rebuild what is on screen. Point out that this is what the demo scripts contain.
6. Delete all with one click.

Rehearse with a timer: the demo must fit in seven minutes, including the speaking.

## Lightning-talk version (5 minutes)

1. One slide: the problem.
2. One slide: one tarball, nothing from the host, VMs and containers, four media together.
3. Ninety seconds of pre-recorded demo: a phone handed over between two cells, the packet viewer on the air.
4. One slide: try the toy, project URL.

## Before submitting

- FOSDEM 2027 is on 30 and 31 January 2027 and its calls are closed: the main track on 16 November 2026, the devrooms at dates of their own, their schedules out in December. This text is for the next edition: the call for devrooms came on 7 September in 2026, those of the devrooms by 27 October.
- Check the FOSDEM website for the list of accepted devrooms and each devroom's own call for participation and deadline; they are published separately and the deadlines differ.
- Verify that every capability claimed in the abstract is in the release that will be current then.
- Record the screencast and add its link; it noticeably improves acceptance chances.
