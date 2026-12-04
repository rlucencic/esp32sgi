# The boot PROM (not in git)

The IRIS Indigo R3000's boot PROM is Silicon Graphics' (now HPE's) and has
never been released for free use. Put a dump of your own machine's PROM
(256 KB, an Am27C2048 at U56) here as `ip12prom.bin`: `idf.py flash`
writes it to the `prom_ip12` partition. Either byte order works (an EPROM
programmer reads the 16-bit part's words; MAME's files have their bytes
swapped): the emulator finds the PROM's text and puts it right. MAME's
`indigo` set names three dumps (4.0.1 Rev C and D): their checksums are in
`docs/hardware.md`, and the emulator names the one it recognises.
