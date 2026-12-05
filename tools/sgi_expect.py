#!/usr/bin/env python3
"""Drive the IP12 on the host (components/sgi/host's sgi_host) through serial
port 1 like a terminal: wait for text, type an answer. Used by
tools/irix_install.py; also as a module:

    m = Machine(drives={1: "disk:/path/disk.img", 4: "cdrom:/path/cd.img"})
    m.expect(r"Option\\?")
    m.send("5\\n")

sgi_host runs with SGI_STDIN (stdin typed into port 1) and SGI_FAST (no
trace hook); its log (stderr) goes to <log>.err, port 1 to <log> and to
stdout as it comes.
"""
import os
import re
import select
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
HOST = os.path.join(REPO, "components", "sgi", "host", "build", "sgi_host")
PROM = os.path.join(REPO, "roms", "ip12prom.bin")


class Timeout(Exception):
    pass


class Machine:
    def __init__(self, drives, ram_mb=16, nvram=None, log=None, env=None, echo=True, fast=True):
        e = dict(os.environ)
        e.update({"SGI_STDIN": "1", "SGI_RAM_MB": str(ram_mb)})
        if fast:
            e["SGI_FAST"] = "1"
        for scsi_id, spec in drives.items():
            e["SGI_SCSI%d" % scsi_id] = spec
        if nvram:
            e["SGI_NVRAM"] = nvram
        if env:
            e.update(env)
        self.log = open(log, "w") if log else None
        self.err = open(log + ".err", "w") if log else subprocess.DEVNULL
        self.p = subprocess.Popen([HOST, PROM], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=self.err, env=e, bufsize=0)
        self.buf = ""
        self.echo = echo
        self.t0 = time.time()

    def _read(self, wait):
        r, _, _ = select.select([self.p.stdout], [], [], wait)
        if not r:
            return False
        data = os.read(self.p.stdout.fileno(), 65536)
        if not data:
            raise EOFError("sgi_host ended")
        text = data.decode("latin-1")
        self.buf += text
        if self.log:
            self.log.write(text)
            self.log.flush()
        if self.echo:
            sys.stdout.write(text)
            sys.stdout.flush()
        return True

    def expect(self, patterns, timeout=600):
        """Waits (host seconds) for one of the regular expressions; returns
        (index, match) and drops the text up to the match's end"""
        if isinstance(patterns, str):
            patterns = [patterns]
        regs = [re.compile(p) for p in patterns]
        end = time.time() + timeout
        while True:
            best = None
            for i, rx in enumerate(regs):
                m = rx.search(self.buf)
                if m and (best is None or m.start() < best[1].start()):
                    best = (i, m)
            if best:
                self.buf = self.buf[best[1].end():]
                return best
            left = end - time.time()
            if left <= 0:
                raise Timeout("waited %ds for %r; last output: %r" % (timeout, patterns, self.buf[-400:]))
            self._read(min(left, 1.0))

    def send(self, text, pause=0.0):
        """Types text (\\n becomes Return); pause: host seconds between
        characters' batches (the PROM's 9600 baud takes them as they come)"""
        self.p.stdin.write(text.encode("latin-1"))
        self.p.stdin.flush()
        if pause:
            time.sleep(pause)

    def drain(self, seconds):
        """Reads (and shows) the output for a while"""
        end = time.time() + seconds
        while time.time() < end:
            self._read(min(end - time.time(), 1.0))

    def close(self):
        """stdin closed (sgi_host ends a second of machine time later), its
        last output (the state, SGI_DIS) read"""
        try:
            self.p.stdin.close()
        except OSError:
            pass
        end = time.time() + 30
        try:
            while time.time() < end:
                self._read(1.0)
        except EOFError:
            pass
        try:
            self.p.wait(timeout=30)
        except subprocess.TimeoutExpired:
            self.p.kill()
        if self.log:
            self.log.close()

    def elapsed(self):
        return time.time() - self.t0
