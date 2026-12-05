#!/usr/bin/env python3
"""Install IRIX on a blank disk image with the IP12 on the host (sgi_host),
as one would at the Indigo's serial console:

  1. the PROM's command monitor: boot sash from the CD's volume header;
  2. sash: boot fx from the CD's EFS partition, label the disk as a root
     drive (root on partition 0, swap on 1), exit;
  3. the PROM's menu: Install System Software from the CD (the miniroot
     copied into swap and booted), inst: a filesystem on the root
     partition, the distribution's default selections, go, quit (with 16
     MB without requickstarting: skip_rqs);
  4. the restart: IRIX from the disk to its login prompt (the serial
     console), then root's shell, then a clean shutdown.

  --stage gfx (with LG1, on an installed disk): the miniroot again, the
     subsystems whose files depend on the graphics board installed once
     more (eoe1.sw.unix: the lg1 kernel module and gfxinit; eoe1.sw.gfx_lib:
     LG1's libraries; x_eoe.sw.Server: Xsgi and its LG1 DDX; x_eoe.sw.eoe:
     the windowsystem switch), which a first install on a machine without
     graphics left out (their files carry mach(GFXBOARD=LIGHT ...)).

    tools/irix_install.py --cd IRIX.img --disk disk.img [--ram 16] [--blank 1.05G]
                          [--stage fx|inst|boot|gfx|all] [--log out.log]

--blank makes the disk first (zeros; SGI's ST11200N: 2059139 blocks, or
426M: the ST1480N's 823608). The disk image is written in place. Steps and
what each prompt wants: docs/irix-install.md.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sgi_expect import Machine  # noqa: E402

SIZES = {"1.05G": 2059139 * 512, "426M": 823608 * 512}


def blank(path, size):
    with open(path, "wb") as f:
        f.truncate(size)


def to_menu(m):
    """Power-on to the PROM's menu: a failed diagnostic waits for a key;
    passed (the keyboard answering, a disk), the PROM starts the system and
    Esc stops it"""
    i, _ = m.expect([r"Press any key to continue", r"press <Esc>", r"Option\? "], timeout=900)
    if i == 0:
        m.send("\n")
    elif i == 1:
        m.send("\x1b")
    if i != 2:
        m.expect(r"Option\? ")


def to_monitor(m):
    """Power-on to the PROM's command monitor"""
    to_menu(m)
    m.send("5\n")
    m.expect(r">> ")


def stage_fx(m):
    to_monitor(m)
    m.send("boot -f dksc(0,4,8)sashIP12\n")
    m.expect(r"sash: ", timeout=900)
    m.send("boot -f dksc(0,4,7)stand/fx.IP12 --x\n")
    m.expect(r'"device-name" = \(dksc\) ', timeout=900)
    m.send("\n")
    m.expect(r"ctlr# = \(0\) ")
    m.send("\n")
    m.expect(r"drive# = \(1\) ")
    m.send("\n")
    m.expect(r"fx> ", timeout=900)
    m.send("r\n")
    m.expect(r"fx/repartition> ")
    m.send("ro\n")
    m.expect(r"Continue\? ")
    m.send("yes\n")
    m.expect(r"fx/repartition> ", timeout=900)
    m.send("..\n")
    m.expect(r"fx> ")
    m.send("exi\n")
    m.expect(r"Option\? ", timeout=900)


def answer(m, table, until, timeout=36000):
    """Answers prompts from table (regex -> text) until one of `until`
    (regexes) shows; returns its index"""
    pats = list(until) + [p for p, _ in table]
    while True:
        i, _ = m.expect(pats, timeout=timeout)
        if i < len(until):
            return i
        m.send(table[i - len(until)][1])


# The miniroot's questions before inst's menu, and what they want
MINIROOT = [
    (r"Make new file system on /dev/dsk/dks0d1s0 \[yes/no/sh/help\]: ", "yes\n"),
    (r"Are you sure\? \[y/n\] \(n\): ", "y\n"),
    (r"Block size of filesystem.*: ", "\n"),
]


def inst_quit(m, skip_rqs):
    """inst's quit, its exit operations, the restart; skip_rqs: no
    requickstart (with 16 MB the miniroot, which has no swap, stalls in
    rqs: docs/irix-install.md)"""
    if skip_rqs:
        m.send("set skip_rqs on\n")
        m.expect(r"Inst> ", timeout=600)
    m.send("quit\n")
    answer(m, [(r"more\? \(h=help\)", " ")],
           [r"Restart\? \{ \(y\)es, \(n\)o, \(sh\)ell, \(h\)elp \}: "], timeout=36000)
    m.send("y\n")


def stage_inst(m, skip_rqs=True):
    """From the PROM's menu: Install System Software (the miniroot copied
    into swap and booted), inst's default selections from the CD, go, quit,
    the restart"""
    m.send("2\n")
    m.expect(r"press <enter>", timeout=900)
    m.send("\n")
    answer(m, MINIROOT, [r"Inst> "])
    m.send("go\n")
    i = answer(m, [(r"more\? \(h=help\)", " ")],
               [r"Installations and removals were successful", r"ERROR[^\n]*conflicts", r"[Nn]ot enough",
                r"Inst> "])
    if i != 0:
        m.drain(5)
        raise RuntimeError("inst stopped: %s" % ["", "conflicts", "space", "an unexpected prompt"][i])
    m.expect(r"Inst> ", timeout=36000)
    inst_quit(m, skip_rqs)


GFX_SUBSYSTEMS = "eoe1.sw.unix eoe1.sw.gfx_lib x_eoe.sw.Server x_eoe.sw.eoe"


def stage_gfx(m, skip_rqs=True):
    """From the PROM's menu: the miniroot on an installed disk (its
    filesystem kept), the graphics-dependent subsystems installed again"""
    m.send("2\n")
    m.expect(r"press <enter>", timeout=900)
    m.send("\n")
    answer(m, [(r"Make new file system on /dev/dsk/dks0d1s0 \[yes/no/sh/help\]: ", "no\n"),
               (r"more\? \(h=help\)", " ")], [r"Inst> "])
    m.send("sh hinv\n")
    m.expect(r"Graphics board: LG1", timeout=600)
    m.expect(r"Inst> ", timeout=600)
    m.send("install %s\n" % GFX_SUBSYSTEMS)
    answer(m, [(r"more\? \(h=help\)", " ")], [r"Inst> "], timeout=36000)
    m.send("go\n")
    i = answer(m, [(r"more\? \(h=help\)", " ")],
               [r"Installations and removals were successful", r"ERROR[^\n]*conflicts", r"[Nn]ot enough",
                r"Inst> "])
    if i != 0:
        m.drain(5)
        raise RuntimeError("inst stopped: %s" % ["", "conflicts", "space", "an unexpected prompt"][i])
    m.expect(r"Inst> ", timeout=36000)
    inst_quit(m, skip_rqs)


def stage_boot(m, skip_rqs=True, commands=("uname -a", "hinv")):
    """IRIX from the disk to its login prompt on the serial console, root's
    shell, then a clean shutdown"""
    table = [(r"Press any key to continue", "\n"), (r"Option\? ", "1\n")]   # (or it starts by itself)
    # an installation not finished: the miniroot comes back to finish it
    while answer(m, table, [r"login: ", r"Inst> "], timeout=36000) == 1:
        inst_quit(m, skip_rqs)
    m.send("root\n")
    answer(m, [(r"TERM = \(vt100\) ", "\n")], [r"# "], timeout=3600)
    for c in commands:
        m.send(c + "\n")
        m.expect(r"# ", timeout=1800)
    m.send("/etc/shutdown -y -g0 -i0\n")
    m.expect(r"Okay to power off the system now", timeout=3600)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cd", required=True)
    ap.add_argument("--disk", required=True)
    ap.add_argument("--ram", type=int, default=16)
    ap.add_argument("--blank", choices=sorted(SIZES))
    ap.add_argument("--stage", default="all", choices=["fx", "inst", "boot", "gfx", "all"])
    ap.add_argument("--log", default=None)
    ap.add_argument("--nvram", default=None)
    a = ap.parse_args()
    if a.blank:
        blank(a.disk, SIZES[a.blank])
    log = a.log or a.disk + ".log"
    env = {"SGI_GFX": "1"} if a.stage == "gfx" else None
    m = Machine({1: "disk:" + a.disk, 4: "cdrom:" + a.cd}, ram_mb=a.ram, log=log, nvram=a.nvram, env=env)
    try:
        if a.stage == "gfx":
            to_menu(m)
            stage_gfx(m, skip_rqs=a.ram <= 16)
            print("\n[graphics subsystems installed after %.0f s on the host]" % m.elapsed())
            stage_boot(m, skip_rqs=a.ram <= 16, commands=("hinv", "ls -l /usr/bin/X11/Xsgi /usr/gfx"))
        elif a.stage in ("fx", "all"):
            stage_fx(m)
        elif a.stage == "inst":
            to_menu(m)
        if a.stage in ("inst", "all"):
            stage_inst(m, skip_rqs=a.ram <= 16)
            print("\n[inst done after %.0f s on the host]" % m.elapsed())
        if a.stage in ("boot", "all"):
            stage_boot(m, skip_rqs=a.ram <= 16)
            print("\n[booted and shut down after %.0f s on the host]" % m.elapsed())
        m.drain(5)
    finally:
        m.close()


if __name__ == "__main__":
    main()
