// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "elf.h"

#include "log.h"

#include <cstring>
#include <elf.h>

bool isElf(const Bytes& d) { return d.size() >= 4 && memcmp(d.data(), ELFMAG, SELFMAG) == 0; }

// The method comes from spicyjpeg's ps1-bare-metal, by way of nops: load every
// segment by its physical address and put a fresh header in front.
Bytes elfToExe(const Bytes& elf) {
    constexpr uint32_t HeaderSize = 0x800;
    constexpr uint32_t MaxSize = 8 * 1024 * 1024;  // a dev unit's RAM

    Elf32_Ehdr eh;
    if (elf.size() < sizeof eh) throw Error("This .elf file is cut short.");
    memcpy(&eh, elf.data(), sizeof eh);
    if (eh.e_ident[EI_CLASS] != ELFCLASS32 || eh.e_ident[EI_DATA] != ELFDATA2LSB || eh.e_machine != EM_MIPS)
        throw Error("This .elf file isn't for the PS1 (it needs to be 32-bit little-endian MIPS).");
    if (eh.e_phentsize != sizeof(Elf32_Phdr) ||
        eh.e_phoff + uint64_t{eh.e_phnum} * sizeof(Elf32_Phdr) > elf.size())
        throw Error("This .elf file has no usable program headers.");

    std::vector<Elf32_Phdr> load;
    uint64_t low = UINT64_MAX, high = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        Elf32_Phdr ph;
        memcpy(&ph, elf.data() + eh.e_phoff + i * sizeof ph, sizeof ph);
        if (ph.p_type != PT_LOAD || ph.p_filesz == 0) continue;
        if (uint64_t{ph.p_offset} + ph.p_filesz > elf.size()) throw Error("This .elf file is cut short.");
        // Some build systems put their own PS-X EXE header or the ELF header
        // itself in a segment. We make our own, so leave those out.
        if (ph.p_paddr < 0x80010000) {
            debug("Skipping segment {} at {:08X}: below 0x80010000", i, ph.p_paddr);
            continue;
        }
        if (ph.p_filesz >= 4 && memcmp(elf.data() + ph.p_offset, ELFMAG, SELFMAG) == 0) {
            debug("Skipping segment {}: contains the ELF header", i);
            continue;
        }
        debug("Segment {}: {:08X}, {} bytes", i, ph.p_paddr, ph.p_filesz);
        load.push_back(ph);
        low = std::min<uint64_t>(low, ph.p_paddr);
        high = std::max<uint64_t>(high, uint64_t{ph.p_paddr} + ph.p_filesz);
    }
    if (load.empty()) throw Error("There's nothing to load in this .elf file.");
    if (high - low > MaxSize) throw Error("The segments in this .elf file are too far apart to fit in memory.");

    uint32_t size = (static_cast<uint32_t>(high - low) + 0x7FF) & ~0x7FFu;
    Bytes exe(HeaderSize + size);
    memcpy(exe.data(), "PS-X EXE", 8);
    put32(&exe[0x10], eh.e_entry);
    put32(&exe[0x18], static_cast<uint32_t>(low));
    put32(&exe[0x1C], size);
    put32(&exe[0x30], 0x801FFF00);  // stack
    for (const Elf32_Phdr& ph : load)
        memcpy(&exe[HeaderSize + ph.p_paddr - low], elf.data() + ph.p_offset, ph.p_filesz);

    info("Converted .elf to .exe: {} bytes at {:08X}, entry point {:08X}", size, low, eh.e_entry);
    return exe;
}
