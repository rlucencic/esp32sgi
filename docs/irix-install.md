# Installing IRIX on the emulated Indigo

How IRIX goes onto a blank disk image with the IP12, on the host
(`components/sgi/host`'s sgi_host; sdlsgi and the Tab5 do the same at their
terminal). Scripted: `tools/irix_install.py` (stages fx, inst, boot), which
drives serial port 1 through `tools/sgi_expect.py` as one would at the
Indigo's console. Written 2026-12-05 from the runs here; the media and the
installed images aren't in git.

## What it needs

- The boot PROM (`roms/ip12prom.bin`, roms/README.md).
- IRIX 5.3's CD, 813-0119-006 (Nov 1994), as a raw image of 512-byte
  blocks: its volume header has `sashIP12` and the miniroot (`mr`), its
  partition 7 (EFS) the distribution (`dist/`) and `stand/fx.IP12`. At
  SCSI ID 4, read only, 512-byte blocks (the Indigo can't switch a drive's
  block size: docs/hardware.md "Drives").
- A blank disk at ID 1: SGI's 1.05 GB ST11200N (2,059,139 blocks, the
  default) or the 426 MB ST1480N (823,608). `--blank` makes one (zeros).

## The steps

1. Power on. With a blank disk the SCSI diagnostic fails ("Press any key"):
   Return, then 5, the command monitor. (Since 2026-12-05 the keyboard is
   emulated: with a bootable disk the diagnostics pass and the PROM starts
   the system; Esc at "To perform system maintenance instead" stops it.)
2. `boot -f dksc(0,4,8)sashIP12`: sash from the CD's volume header ("dks0d1s8:
   volume header not valid" for the blank disk is expected).
3. From sash: `boot -f dksc(0,4,7)stand/fx.IP12 --x` (the PROM can't read
   EFS: from the PROM this says "no volume header on device"). fx: Return
   for `dksc`, controller 0, drive 1; it finds no label and makes a default
   one ("creating new sgilabel"). `r` (repartition), `ro` (rootdrive),
   `yes`: root on partition 0 (EFS, 964 MB on the ST11200N), swap on 1 (40
   MB), the volume header on 8; `..`, `exi`: the label is written on the
   way out and fx returns to the PROM's menu.
4. Menu option 2, Install System Software, Return at "Insert the
   installation CD-ROM": the PROM copies the miniroot into the swap
   partition (the dots) and boots it: "IRIX Release 5.3 IP12 Version
   11091810 System V".
5. The miniroot: "Make new file system on /dev/dsk/dks0d1s0" `yes`, "Are
   you sure?" `y` (mkfs_efs), then inst's main menu with "Default
   distribution to install from: /CDROM/dist".
6. `go`: inst reads the distribution, checks the default selections, and
   installs them ("Installations and removals were successful": 307 MB on
   the disk, ~25 minutes of the host's time at ~100 M instructions a
   second).
7. With 16 MB: `set skip_rqs on` first (below), then `quit`: "Automatically
   reconfiguring the operating system", then "Restart? { (y)es, (n)o,
   (sh)ell, (h)elp }" `y`.
8. The restart: the PROM's diagnostics again (Return), menu option 1, Start
   System: sash from the disk's volume header (inst put `sash` and `ide`
   there; bootfile `/unix`, root partition 0, swap 1) boots IRIX 5.3 from
   the disk to "IRIS login:" on the serial console. root has no password;
   its shell asks "TERM = (vt100)". The first boots reconfigure the kernel
   ("Reboot to start using the reconfigured kernel"); with a clock that
   moves on (the board's, sgi_host's `SGI_TIME=now`) the second doesn't.
9. `/etc/shutdown -y -g0 -i0`: "Okay to power off the system now".

## The installed image

`~/Development/sgi-dl/2026-12-05/installed/irix53-indigo-st11200n.img`
(not in git; its install log beside it): IRIX 5.3 (11091810, IP12) on
SGI's 1.05 GB ST11200N (2,059,139 blocks; root 964 MB EFS, 252 MB used;
swap 40 MB), made by `tools/irix_install.py --blank 1.05G --ram 16` with
`SGI_TIME=now` (~15 minutes of the host's time to the end of inst, 20 s
more for the first boot), shut down cleanly; SHA-256 4b32248a...0db7. On
the board: copy it into the SD card's `sgi/` folder, put it in Disk 1,
start, Return at "Press any key", 1 (Start System); log in as root. sdlsgi:
the same from `~/sdlemu/sgi`. sgi_host: `SGI_SCSI1=disk:<copy>
SGI_TYPE='31000:\r;33000:1\r' sgi_host roms/ip12prom.bin 200000` (login at
~110 s of machine time; writes go to the image: use a copy).

What it was checked with (16 MB, the host): `uname -a` "IRIX IRIS 5.3
11091810 IP12 mips"; hinv lists the R3000A/R3010, 16 MB, the disk at unit
1, the CD-ROM at 4 and "Disk drive / removable media: unit 3 on SCSI
controller 0: 720K/1.44M floppy"; `df -k` 960914 KB, 26% used, and the CD
mounted at /CDROM by IRIX itself; a 1.44 MB
image holding a tar archive read through smfd (`tar tvf
/dev/rdsk/fds0d3.3.5hi`, `tar xvf`: the file's text right). Not checked:
the window system (no graphics yet), the network (an empty segment),
audio ("dsploader: Can't open /dev/hdsp/hdsp0control": no DSP).

Since the keyboard and the ESCCs are emulated (2026-12-05) the PROM's
diagnostics pass and it starts the system by itself.

## The graphics software (LG1)

The installed image was made on a machine without graphics, so inst left
out every file tagged mach(GFXBOARD=LIGHT ...): the lg1 kernel module,
gfxinit, Xsgi and its LG1 DDX, LG1's libraries, the windowsystem switch
(docs/hardware.md, "Graphics (IP12)"). With LG1 present the miniroot's
hinv says "Graphics board: LG1", and installing the four subsystems again
adds them: `tools/irix_install.py --stage gfx --disk <copy> --cd <CD>`
(Install System Software, "no" to a new filesystem, `install eoe1.sw.unix
eoe1.sw.gfx_lib x_eoe.sw.Server x_eoe.sw.eoe`, `go`, skip_rqs, quit: 226 s
on the host), then the reboot autoconfigures a kernel with lg1. The result
(2026-12-05): `~/Development/sgi-dl/2026-12-05/installed/
irix53-indigo-st11200n-lg1.img` (not in git). With the console on graphics
(the Graphics row's LG1) it boots to IRIX's textport on the screen, then
xdm's login screen; root logs in on the Indigo's keyboard to the Indigo
Magic desktop (Toolchest, Icon Catalog, desktop icons, Console window).

## Memory

The Tab5 gives the machine 16 MB; sdlsgi up to 96 MB. SGI's own minimum for
IRIX 5.3 on the Indigo isn't in what was found (its release notes are
compressed on the CD); 16 MB was the Indigo R3000's smallest configuration
(four 4 MB SIMMs [SGI12]).

With 16 MB (2026-12-05): the miniroot, mkfs and inst's whole default
installation run ("Installations and removals were successful", 307 MB on
the disk, ~25 minutes of the host's time); then quit's "Invoking rqs(1) on
necessary dynamic ELF objects" stopped at 24% and printed nothing more for
20 minutes; with 32 MB the same, for 6 minutes before that run was
stopped. fsck later removed an empty "/usr/lib/libInventor.so.2__a000jN":
rqs was relocating libInventor (a large C++ library) and hadn't written
it yet. Whether rqs was only slow (the miniroot has no swap; a real
Indigo's rqs took a long time too) or stuck wasn't settled. Restarted, the PROM boots the miniroot again (the installation
isn't finished until quit's exit operations end) and inst comes back:
`set skip_rqs on` (a preference in the miniroot's inst: its strings
"skip_rqs", "rqs_only") then `quit` finishes it without requickstarting
(rqs only prelinks ELF objects; rld relocates them at run time instead).
The installed IRIX then boots and runs in 16 MB with its 40 MB swap.

## The TLB shutdown (found 2026-12-05)

IRIX's kseg2 double-fault path puts a process's page-table page into a
random TLB entry while wired entry 1 holds the kernel stack, and the
return to user mode writes the same page into entry 1: two entries alike
in every bit, which the CPU took for a shutdown. Under X it came within
seconds (the X server's syscalls touch its DSOs' pages); during installs
rarely. mips.c now counts identical entries as one (docs/hardware.md).
The record of the first sighting:

One of six full installs (16 MB, 2026-12-05) stopped at 96% of inst's
"Installing/removing software": Status had TS (the TLB found two entries
for one address), so every mapped access missed, the PDA's wired entry
too, and the general exception handler's first store (to 0xFFFFA034)
faulted forever. The CPU's lookups can't miss falsely (the last-matched
hint is only checked before a full search) and TLBP/TLBWR/TLBWI follow
[R3051]; the cause isn't found. mips_t now keeps the first shutdown's two
entries, address and PC, and sgi_host prints them ("[TLB shutdown]") as
it happens and on SIGUSR1; the three runs after it didn't meet it.

## Bugs the install found (2026-12-05)

- The PROM's SDTR after IDENTIFY with ATN held: esp32emu's targets went
  to COMMAND after IDENTIFY; the WD33C93A first took a target waiting for
  its command while ATN is asserted as still in Message Out, now it drives
  the targets' ATN line (scsi_attention(), added to esp32emu for this).
- sash probed the Seeq 8003 (a bus error then): the Ethernet chip and
  HPC1.5's channels are emulated as a segment with no other station.
- The kernel writes the parallel port's register at 0x1FB80135: latches.
- The miniroot panicked at "Creating miniroot devices" (a read address
  error at a PTE's value, or a kernel stack overflow, by timing): the CPU
  took an interrupt before translating the next instruction's fetch, and
  IRIX's interrupt handler reads the interrupted instruction through k0
  (mips.c now fetches first, as the R3000's pipeline does).
- The clock showed 1920: IRIX 5.3 counts the DP8573A's year from 1970.

## The network (2026-12-07)

The Ethernet (the Seeq 8003 and HPC1.5's channels) is on esp32emu's
usernet: a NAT in user mode on the host, 192.0.2.0/24. sgi_host:
`SGI_NET=1` (or `SGI_NET=2323:23` to forward the PC's 127.0.0.1:2323 to
IRIX's telnet); sdlsgi: the Network row (on by default; 2323 to telnet,
`SDLSGI_FORWARDS` for others). Not on the Tab5 yet.

IRIX 5.3 keeps its Ethernet down while its host name has the factory
address ("IRIS's Internet address is the default. Using standalone
network mode."): give IRIS another one on the network, then restart the
network (or reboot), as root:

```sh
sed 's/^192.0.2.1[^0-9]/192.0.2.15 /' /etc/hosts > /tmp/h; cp /tmp/h /etc/hosts
/etc/init.d/network stop; /etc/init.d/network start
echo nameserver 192.0.2.3 > /etc/resolv.conf      # names through the PC's resolver
```

Then nothing more: routed takes the default route from usernet's RIP
announcements (`netstat -rn`: default 192.0.2.2), 192.0.2.2 is the PC
(its 127.0.0.1), everything off the network goes out through the PC.
Checked on sgi_host and sdlsgi (2026-12-07): `ping 192.0.2.2` (11 ms),
`telnet example.com 80` and `HEAD /` (HTTP/1.1 200 OK from the
internet), telnet from IRIX to a server on the PC, and from the PC into
IRIX's telnetd through the forward (root's login, `uname -a`). ICMP
beyond the gateway isn't forwarded: ping the internet doesn't answer,
TCP and UDP do.
