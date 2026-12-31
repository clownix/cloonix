<!-- Dépêche pour https://linuxfr.org/news/nouveau : chaque partie ci-dessous va dans le champ du même nom. Une ligne = un paragraphe (LinuxFr garde les retours à la ligne). -->

# Titre

Cloonix 102 : un laboratoire de réseaux sur un seul PC, du câble Ethernet à la 5G

# Section

Virtualisation

# Étiquettes

cloonix, réseau, virtualisation, émulation, kvm, wifi, bluetooth, lte, 5g, satellite

# Liens

- Le site de cloonix (en) : https://clownix.net
- Démarrer en cinq minutes : https://clownix.net/commencer.html
- Les démonstrations (en) : https://clownix.net/demos.html
- La documentation utilisateur (en) : https://clownix.net/build-user/user.html
- Le code source (en) : https://github.com/clownix/cloonix
- Les dépêches précédentes sur cloonix : https://linuxfr.org/tags/cloonix/public

# Première partie

Cloonix construit sur une seule machine Linux un réseau de machines virtuelles et de conteneurs, reliés par des câbles, du wifi, du Bluetooth, un satellite ou les cellules d’un réseau 4G ou 5G. Le réseau se dessine dans le navigateur ou se tape en ligne de commande ; chaque machine ouvre un shell root, et chaque trame se capture.

C’est un logiciel libre, sous licence AGPLv3. La version 102 ne contient plus ni QEMU, ni Open vSwitch, ni crun, ni passt : ses propres programmes, au-dessus du noyau Linux, les remplacent.

# Seconde partie

![le réseau ospf_ring sur le canevas : quatre routeurs en anneau entre deux machines, les essais du réseau, un shell de r1 et la capture de son câble](https://clownix.net/img/demo-ospf.png "Un anneau de quatre routeurs OSPF sur le canevas de cloonix")

Sur cette image, quatre routeurs FRR en anneau se parlent en OSPF. À gauche, les essais du réseau, qui passent tous, et un shell de `r1` ; à droite, le dessin, et les paquets OSPF que `r1` échange avec son voisin. Le réseau et ses essais viennent d’une ligne, `cloonix cli nemo apply ospf_ring --test` ; un double-clic ouvre le shell, un autre la capture.

## Les cinq premières minutes

L’archive « toy » contient cloonix dans son propre conteneur. Elle tourne sous un compte ordinaire, sans `sudo`, et ne met rien dans le système :

```bash
wget https://clownix.net/downloads/cloonix-toy.tar.xz
tar xf cloonix-toy.tar.xz
cd cloonix-toy
./bin/cloonix try
```

La dernière ligne démarre cloonix, construit un premier réseau, l’essaie et ouvre le canevas. Elle ne télécharge rien de plus : ses machines sont faites des fichiers de la toy.

Sous Ubuntu 24.04 et suivantes, AppArmor interdit ce genre de conteneur à un compte ordinaire. Cette ligne, à taper d’abord, lève l’interdit pour tous les programmes, jusqu’au prochain redémarrage de la machine :

```bash
sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0
```

Sous Fedora et Rocky, les essais de cloonix se font sans SELinux. S’il refuse quelque chose, `sudo setenforce 0` le rend permissif, lui aussi jusqu’au prochain redémarrage.

Le réseau s’appelle `nemo`. Son canevas est à l’adresse `https://127.0.0.1:4444`, utilisateur `nemo`, mot de passe `nemoclown`. Le certificat est autosigné : le navigateur demande une fois de l’accepter.

Attention, le port écoute sur toutes les adresses de la machine et ce mot de passe est public : sur un réseau partagé, il faut le changer avant de démarrer, dans `rootfs/cloonix/cloonfs/etc/cloonix.cfg`.

La suite veut une Debian, `./bin/cloonix get trixie`, une fois pour toutes. Le bouton **Demo** joue alors `cloonix/cnt.py` : deux conteneurs, un câble, un ping. Un double-clic sur une machine ouvre son shell, un double-clic sur une interface ouvre la capture de ses paquets. Le même réseau, au clavier :

```bash
export PATH=${PWD}/bin:${PATH}
cloonix cli nemo del all
cloonix cli nemo add cnt cnt1 eth=1 trixie
cloonix cli nemo add cnt cnt2 eth=1 trixie
cloonix cli nemo plug cnt1 eth0 lan1
cloonix cli nemo plug cnt2 eth0 lan1
cloonix cli nemo cnf cnt1 eth0 ip=1.1.1.1/24
cloonix cli nemo cnf cnt2 eth0 ip=1.1.1.2/24
cloonix cli nemo ssh cnt1 "ping -c 5 1.1.1.2"
```

`cnt` est un conteneur, `trixie` l’image Debian 13 qui lui sert de système de fichiers, `lan1` un commutateur, créé au premier branchement. La commande `ssh` ne passe pas par le réseau émulé : elle fonctionne aussi quand toutes les interfaces de la machine sont coupées.

Trois lignes de plus, et `cnt1` a Internet, toujours sans privilège et sans client DHCP dans l’image ; son adresse devient celle que donne le NAT :

```bash
cloonix cli nemo add nat nat1
cloonix cli nemo plug nat1 lan1
cloonix cli nemo cnf cnt1 eth0 ip=dhcp
```

La même image suffit pour un premier réseau 5G :

```bash
cloonix cli nemo demo 5g/registration.py
```

Cette démonstration enregistre le même abonné sur un réseau 4G puis sur un réseau 5G, et lit sur l’air le premier message du téléphone. En 4G, son identité (l’IMSI) passe en clair ; en 5G, elle est chiffrée, et les octets changent à chaque enregistrement.

Pour finir, `cloonix stop` arrête tout, et [trois lignes](https://clownix.net/build-user/doc/cloonix-toy.html#removing-the-toy) effacent la toy.

## Apprendre avec 113 démonstrations

Une démonstration est un script Python qui construit son réseau et affiche chaque commande qu’il lance. Le réseau reste en place à la fin, pour être modifié, cassé, réparé. L’ensemble forme un cours en quinze étapes :

- VLAN, STP et VXLAN, DHCP, IPv6 et DNS ;
- OSPF et BGP avec FRR et BIRD ;
- WireGuard, IPsec, OpenVPN, nftables, Suricata ;
- la voix avec Asterisk, la vidéo, WebRTC à travers des NAT ;
- la haute disponibilité avec VRRP et Pacemaker ;
- le wifi, le Bluetooth, le satellite, la 4G et la 5G.

Les démons sont ceux que les opérateurs emploient, pas des imitations. `routing/frrspider.py`, par exemple, démarre soixante routeurs FRR en OSPF :

![routing/frrspider.py sur le canevas : soixante routeurs FRR et trente-cinq commutateurs, disposés en anneaux](https://clownix.net/img/demo-frrspider.png "Soixante routeurs OSPF sur le canevas de cloonix")

Douze autres archives « toy » portent chacune un seul sujet, avec ses démonstrations et sans autre téléchargement : FRR, BIRD, Suricata, BIND, Asterisk, strongSwan, Open vSwitch, les transports au-delà de TCP, les protocoles du réseau local, le satellite, la 4G et le wifi.

## Ce qui est nouveau

La dernière dépêche, en mars 2025, portait sur la version 46.

**Les programmes.** Cloonix embarquait QEMU, crun, Open vSwitch et passt. Un programme de cloonix pilote maintenant `/dev/kvm`, un autre crée les conteneurs, les commutateurs sont des ponts du noyau, et la sortie vers Internet se sert du TCP du noyau. L’archive à installer pèse 12 Mo.

Du code d’autres projets reste livré avec cloonix : les dissecteurs de Wireshark, OpenSSL, dtach, noVNC, xterm.js. [Un chapitre](https://clownix.net/build-user/doc/opensource.html) dit ce que cloonix doit à chacun.

**Ce que cela coûte.** Les invités Windows, Cisco et FreeBSD ont disparu avec QEMU : une machine de cloonix fait tourner un Linux.

**L’installation.** L’archive apporte ses bibliothèques et ne demande à l’hôte que `python3`, pour la ligne de commande ; la même sert sur toutes les distributions x86-64. Son contenu existe aussi en paquet : `.deb`, `.rpm`, Arch et Alpine. Les essais jouent l’un ou l’autre sur sept distributions.

**La sécurité.** Un seul programme est setuid root, et la toy n’en a aucun. Un conteneur vit dans un espace de noms utilisateur, et le noyau lui refuse les appels système dont un réseau n’a pas l’usage (seccomp). Le programme d’une machine virtuelle quitte root avant de lire son image, puis ne garde que les appels et les fichiers qu’il lui faut (seccomp, landlock). Les deux ports sont en TLS, et la ligne de commande prouve à chaque connexion qu’elle connaît le mot de passe du réseau, sans l’envoyer. Des essais jouent l’attaquant, `sub_open_ports.py`, `sub_escape_cnt.py`, `check_kvm.py` : ils sont dans les sources, chacun peut les relancer. [Le chapitre](https://clownix.net/build-user/doc/safety.html) dit ce que chaque protection arrête, et ce qui n’est pas protégé.

**L’interface.** Tout se passe dans le navigateur : le dessin, les shells, les captures, le bureau des machines virtuelles. Il n’y a plus de client GTK.

**Les images de Docker.** Une image de Docker Hub, ou d’un autre registre public, devient un conteneur du réseau, sans Docker ni Podman sur la machine. Son programme démarre tout seul, sous son utilisateur et avec ses variables :

```bash
cloonix cli nemo add cnt web eth=1 docker:nginx
```

**Un réseau dans un fichier.** Un fichier `lab.yml` décrit les machines, leurs liens, leurs adresses et les tests du réseau :

```yaml
nodes:
    pc1:
    r1: {run: sysctl -w net.ipv4.ip_forward=1}
    web: docker:nginx
links:
    bureau:  [pc1 10.0.1.10/24 gw 10.0.1.1, r1 10.0.1.1/24]
    serveur: [r1 10.0.2.1/24, web 10.0.2.10/24 gw 10.0.2.1, delay=20]
tests:
    - pc1 ping -c 1 -W 1 10.0.2.10 within 20
```

```bash
cloonix cli nemo apply lab.yml
cloonix cli nemo test lab.yml
```

La première commande en fait un réseau ; relancée, elle ne change que ce qui a changé dans le fichier. Le fichier se range dans git ; ceux de containerlab sont lus aussi. Dix-neuf réseaux tout faits sont livrés, à jouer puis à modifier : un anneau OSPF, un site à deux fournisseurs BGP, un cœur MPLS, une fabrique EVPN, un pare-feu et sa DMZ, un tunnel IPsec, un satellite, une cellule 4G, une cellule 5G…

**Où meurt mon ping ?** Une commande le suit sur tous les câbles, à l’aller et au retour, puis demande à la machine où il s’arrête ce qu’elle sait de lui :

```text
$ cloonix cli nemo why pc1 srv
[…]
STOP  the question reached srv, its answer came into r2 by eth1 and never left it
cause r2: it has no route to 10.0.1.10
try   cloonix cli nemo ssh r2 ip route add 10.0.1.0/24 via 10.0.0.1
```

Le canevas dessine ce chemin, avec le temps passé sur chaque lien.

![un ping suivi de pc1 à boat, son chemin en vert à travers trois routeurs, une ligne lente et un satellite](https://clownix.net/img/ping-followed.png "Un ping suivi sur le canevas de cloonix")

**Des réseaux en panne, pour apprendre.** Douze autres sont livrés avec un défaut : un masque faux, une route de retour oubliée, un message ICMP filtré qui bloque les grandes pages, deux routeurs OSPF qui s’ignorent… Le texte dit le symptôme, pas la cause ; l’élève suit le paquet, répare, et les tests du réseau lui disent s’il a fini. Seul, il tape `cloonix learn`, toujours la même ligne : elle construit le premier réseau, vérifie la réparation, donne un indice quand elle échoue, puis passe au suivant. L’enseignant donne un fichier et vérifie toutes les copies d’une boucle de shell. Sur un serveur commun, chaque élève tape la même ligne dans sa toy et reçoit son propre réseau, sans root. Les mêmes tests, au format TAP, servent dans une intégration continue : la toy les joue sans root.

**Les radios.** Les machines se placent sur une carte et s’y déplacent ; le signal suit la distance.

- Le wifi utilise les cartes simulées du noyau (`mac80211_hwsim`), avec hostapd et wpa_supplicant : WPA2, WPA3, itinérance, maillage.
- Le Bluetooth Low Energy relie des machines virtuelles où tourne BlueZ. La capture montre les annonces, la connexion et les échanges ATT.
- Le satellite va d’une passerelle à ses terminaux en DVB-S2 et revient en DVB-RCS2. La pluie fait baisser le débit, le délai de l’orbite se voit au ping.
- La 4G et la 5G sont des réseaux entiers : cellules, cœur, téléphones. L’attachement, la mise en veille et le passage d’une cellule à l’autre se suivent message par message dans la capture.

## Ce que cloonix n’est pas

- Ce n’est pas un émulateur de matériel : ni ASIC, ni routeur de constructeur, ni débit garanti. Un câble va aussi vite que les processeurs déplacent ses trames. Dans une machine virtuelle de quatre processeurs, [la documentation](https://clownix.net/build-user/doc/speed.html) mesure quelque 40 Gbit/s en TCP entre deux conteneurs, mais moins de 1 Gbit/s en UDP entre deux machines virtuelles. Chaque fil d’exécution qui porte des trames tient ses compteurs, et `flowprof.py` dit lequel limite un flux.
- Ce n’est pas un simulateur d’ondes. Chaque trame ou bloc radio est reçu ou perdu selon un rapport signal sur bruit calculé ; la forme d’un bâtiment, par exemple, n’entre pas dans le calcul du wifi.
- Ce n’est pas un réseau mobile réel : aucun vrai téléphone ne s’y connecte. Les couches MAC, RLC, PDCP et NAS sont écrites octet par octet comme dans les normes ; les messages RRC, S1, X2, NGAP et XnAP suivent leur ordre, mais dans un encodage propre à cloonix.
- Ce n’est pas un service à plusieurs comptes : un réseau a un seul mot de passe, et qui le connaît est root dans toutes ses machines et agit sur l’hôte avec le compte qui l’a lancé.

Les machines virtuelles demandent l’accès à `/dev/kvm`, `/dev/vhost-net` et `/dev/net/tun`. Le wifi des conteneurs demande un module du noyau que root charge. Le Bluetooth ne va pas dans les conteneurs. Le site et la documentation sont en anglais, sauf la page pour commencer.

## À côté des autres

- **GNS3 et EVE-NG** font tourner des images Cisco et Windows. Pour préparer une certification d’un constructeur, c’est là qu’il faut aller.
- **containerlab** décrit un réseau dans un fichier YAML et pilote Docker ou Podman. Cloonix prend les mêmes images sans eux, et lit ses fichiers quand leurs machines sont des conteneurs Linux ou FRR ; les routeurs de constructeurs, qui font la force de containerlab, n’y ont pas été essayés.
- **Mininet** est fait pour OpenFlow et se programme en Python. Mininet-WiFi emploie les mêmes cartes wifi simulées que cloonix.
- **Open5GS**, avec UERANSIM ou srsRAN, est un vrai cœur de réseau mobile à éprouver. Dans cloonix, le cœur fait partie de l’émulation : il sert à voir le système entier, pas à être déployé.

Cloonix a pour lui de réunir les câbles et ces radios dans un même réseau, de se passer de root avec la toy, et de n’avoir besoin que de Python sur la machine. [Un chapitre de la documentation](https://clownix.net/build-user/doc/compared.html) le compare à GNS3, EVE-NG, containerlab et Mininet, avec ce qui lui manque.

## Où le trouver

[La page des téléchargements](https://clownix.net/downloads.html) donne la toy, les paquets, l’archive, les images et leurs sommes SHA-256. Les sources, les démonstrations et les fabricants d’images sont sur [GitHub](https://github.com/clownix/cloonix). Les démons sont en C, le client et les démonstrations en Python.

Cette dépêche est proposée par l’auteur de cloonix. Le code est écrit par Vincent Perrier avec Claude, l’IA d’Anthropic : les en-têtes des fichiers le disent.

## Les commentaires utiles

- Ce qui échoue chez vous : la distribution, et ce qu’écrit `cloonix check`, qui liste ce qui manque à la machine et la commande qui le répare.
- L’endroit où la page de démarrage ou la documentation vous a perdu.
- Une erreur de protocole vue dans une capture, surtout en 4G, en 5G, en DVB ou en Bluetooth : ces piles sont récentes, et l’œil de quelqu’un du métier y manque.
- Le protocole ou la panne que vous aimeriez voir en démonstration.

Les rapports de bogues ont leur place dans [les tickets du dépôt GitHub](https://github.com/clownix/cloonix/issues). `cloonix report` écrit le fichier à y joindre : la machine, le réseau et ses derniers messages, sans les mots de passe. Relisez-le avant de l’envoyer.
