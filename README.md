# NOPS for Linux

A native Linux port of [NOTPSXSerial (NoPS)](https://github.com/JonathanDotCel/NOTPSXSerial)
by JonathanDotCel, the serial transfer tool for the PlayStation 1 and Unirom.
C++20, no Mono, no dependencies beyond the system libraries.

Commands, options and the serial protocol are those of nops v18 (8.0.M).

# IMPORTANT

I am not skilled enougth to program this myself so i let Claude Opus 5.6 Xhigh remake it.

so yes THIS IS FULLY VIBE CODED AND WILL NOT BE SUPPORTED BY ME (sorry in advance for making more slop :p)

## Build

    make                    # builds ./nops
    make test               # runs it against a fake PS1, no hardware needed
    sudo make install       # optional, to /usr/local/bin

You need a C++20 compiler, make, and Python 3 for the tests. Your user has to be
in the group that owns the serial port (`uucp` on Arch, `dialout` on Debian).

## Use

    nops /exe game.exe /m /dest /dev/ttyUSB1    # run a program and watch its output
    nops /fast /exe game.exe /returntoslow /m   # same, uploading at 518400 baud
    nops /m                                     # just watch
    nops /dump 0xBFC00000 0x80000 bios.bin
    nops /mcdown 0 card.mcr
    nops /fast /gdb 127.0.0.1:3333              # then in gdb: target remote :3333

Run `nops` without arguments for the full list. `/dest` is remembered in
`comport.txt` in the current folder. With more than one adapter, the names in
`/dev/serial/by-id/` or `/dev/serial/by-path/` don't change when you replug them.

If you use `/fast`, use it for every command until the PS1 is reset. nops can't
tell which speed the PS1 is at.

`NOPS_TIMEOUT_MS` changes how long to wait for an answer (default 5000).

PCDRV gives the program on the PS1 access to files with your permissions, by
relative or absolute path, as in the original. Run `/m` in the folder you want
it to work in.

## Differences from the original

Fixed:

- `/fast` sets the real speed, using termios2. Mono fell back to 38400. The PC
  side is 518400 instead of 510000: a CH340 can only do 500000 or 521739 there,
  and only the second is close enough to the PS1.
- Every command has a timeout and says what it received instead. The exit code is
  1 on failure, 130 after Ctrl+C.
- `/mcdown` and `/hookread` wait for `OKAY`, as in v17. v18 waits for replies
  Unirom never sends.
- `/bridge` passes binary data through unchanged, so `/dump` works across it.
- GDB: correct checksums on long replies, `p` and `G` get answers, stepping
  handles branches with their delay slot and long backward branches, and the PS1
  is really halted when GDB connects.

Changed:

- `/bin` takes file and address in either order. The original's help and its
  parser disagree.
- `/fast`, `/slow` etc. work on their own, as the original readme describes.
- `/mcup` only accepts raw 128 KB card images.
- `/setreg` also accepts `pc`.
- `/dest` accepts anything in `/dev`, and refuses a port another program has open.
- `/stdin` reports that it isn't implemented. In the original it silently does
  nothing.

## Unirom 8.0.K

What this version answers, from its disassembly (the tests' fake PS1 follows it):

- It echoes every byte while waiting for a command. `/ping` in the menu therefore
  returns `PING`: the menu has no such command. In debug mode it answers `PONG`.
- `/medi`, `/psxbaud` and `/pcbaud` need 8.0.M.
- Memory cards only work from the menu; hooks, `/cont` and `/unhook` only in debug
  mode. `/rom` is refused in debug mode.

## Tests

`make test` runs the real binary on a pseudo-terminal against `tests/fake_ps1.py`,
which also simulates mismatched speeds, damaged and lost data. The GDB tests use
the real `gdb` if it's installed.

`tests/compare_with_original.py path/to/nops.exe` runs this and the original (under
Mono) against the same fake console and compares every byte they send.

## Licence and credits

Mozilla Public License 2.0, like the original. See [LICENSE](LICENSE).

NoPS is by JonathanDotCel. The GDB server is based on Skitchin's (John Baumann),
which is based on Nicolas "Pixel" Noble's in PCSX-Redux. The ELF conversion follows
spicyjpeg's method. Thanks from the original: Jihad of HITMEN, Shendo, Type79, Dax,
r0r0, Skitchin, danhans42, Schnappy, smf, Nicolas Noble, T0fuZ, Arthur and spicyjpeg.
