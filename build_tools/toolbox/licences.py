#!/usr/bin/env python3
# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""licences.py <cloonfs> [<root>]: what of <cloonfs> is not of cloonix, told in
its share/cloonix/licences: for each source package of debian a file of <root>
came from, <package>_<version>, its copyright; those of cloonix and of what its
tree carries; the texts they name; and sbom.json (CycloneDX), the names and the
versions, that the scanners of known holes read. Another <root> adds
to it, but the packages already there."""
import json
import os
import re
import shutil
import sys
import urllib.parse

TREE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")
# what the tree of cloonix carries, with the version where it is known
CARRIED = (("wireshark", "4.5.0"), ("novnc", ""), ("xterm.js", ""),
           ("dtach", "0.9"))
# the texts that the copyrights of debian only name, those of what cloonix takes
TEXTS = ("GPL-2", "GPL-3", "LGPL-2.1", "Apache-2.0", "MPL-2.0")


def packages_of(root):
    """The package of each file of a debian root, and of each package its
    source and the version of that source."""
    owner, source = {}, {}
    base = os.path.join(root, "var/lib/dpkg")
    for name in os.listdir(base + "/info"):
        if name.endswith(".list"):
            with open("%s/info/%s" % (base, name)) as f:
                for line in f:
                    owner[re.sub("^/(?=(s?bin|lib|lib64)/)", "/usr/",
                                 line.strip())] = name[:-5].split(":")[0]
    with open(base + "/status") as f:
        for text in f.read().split("\n\n"):
            has = dict(re.findall(r"^(Package|Source|Version): (.*)$", text, re.M))
            if "Version" in has:
                src = re.match(r"(\S+)(?: \((.*)\))?", has.get("Source",
                                                               has["Package"]))
                source[has["Package"]] = (src[1], src[2] or has["Version"])
    return owner, source


def files_of(cloonfs):
    for top in ("bin", "sbin", "lib", "lib64", "share"):
        for where, dirs, names in os.walk(os.path.join(cloonfs, top)):
            rel = os.path.relpath(where, cloonfs)
            dirs[:] = [d for d in dirs if d not in ("jscloonix", "cloonix")]
            for name in names:
                path = os.path.join(where, name)
                if not os.path.islink(path) and \
                        not name.startswith(("cloonix", "make_cloonix")):
                    yield os.path.join(rel, name)


def gather(cloonfs, root, out):
    if not os.path.isfile(root + "/var/lib/dpkg/status"):
        print("LICENCES WARNING: no packages of debian told in " + root)
        return
    owner, source = packages_of(root)
    told = {name.partition("_")[0] for name in os.listdir(out) if "_" in name}
    lost = []
    for rel in files_of(cloonfs):
        name = os.path.basename(rel)
        package = next((owner[p] for p in ("/usr/" + rel, "/usr/bin/" + name,
                                           "/usr/sbin/" + name,
                                           "/usr/bin/" + name + ".debianutils",
                                           "/usr/lib/x86_64-linux-gnu/" + name)
                        if p in owner), None)
        text = "%s/usr/share/doc/%s/copyright" % (root, package)
        if not package or not os.path.exists(text):
            lost.append(rel)
        elif source[package][0] not in told:
            shutil.copyfile(text, "%s/%s_%s" % ((out,) + source[package]))
    if lost and not told:
        print("LICENCES: of no package of %s: %s" % (root, " ".join(sorted(lost))))


def sbom(out):
    with open(os.path.join(TREE, "cloonix/cloonix_config.py")) as f:
        version = re.search(r"^CLOONIX_VERSION=(\d+)", f.read(), re.M)[1]
    parts = [dict(type="library", name=name, **({"version": v} if v else {}))
             for name, v in CARRIED]
    for name in sorted(os.listdir(out)):
        package, _, of = name.partition("_")
        if of:
            parts.append({
                "type": "library", "name": package, "version": of,
                "purl": "pkg:deb/debian/%s@%s?arch=source&distro=debian-13" % (
                    package, urllib.parse.quote(of, safe="~"))})
    with open(os.path.join(out, "sbom.json"), "w") as f:
        json.dump({"bomFormat": "CycloneDX", "specVersion": "1.5", "version": 1,
                   "metadata": {"component": {"type": "application",
                                              "name": "cloonix",
                                              "version": version}},
                   "components": parts}, f, indent=1)
        f.write("\n")


def main():
    cloonfs, root = sys.argv[1], (sys.argv + [""])[2]
    out = os.path.join(cloonfs, "share/cloonix/licences")
    os.makedirs(out, exist_ok=True)
    shutil.copyfile(os.path.join(TREE, "LICENSE"), out + "/AGPL-3")
    shutil.copyfile(os.path.join(TREE, "build_tools/packages/debian/copyright"),
                    out + "/cloonix")
    if root:
        gather(cloonfs, root, out)
        for name in TEXTS:
            text = "%s/usr/share/common-licenses/%s" % (root, name)
            if os.path.isfile(text):
                shutil.copyfile(text, os.path.join(out, name))
            elif not os.path.exists(os.path.join(out, name)):
                print("LICENCES WARNING: no " + text)
    sbom(out)
    for name in os.listdir(out):
        os.chmod(os.path.join(out, name), 0o644)


if __name__ == "__main__":
    main()
