// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "args.h"

#include "log.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <charconv>

namespace {

// Same names, aliases and four-letter codes as nops v18, except for the
// replies to HKRD and MCDN. v18 lists PONG and HLTD, but Unirom answers OKAY
// (as v17 had it), so v18 waits forever.
constexpr CmdInfo Commands[] = {
    {Cmd::Bin,          "/bin",          "",            "SBIN", "OKAY", false},
    {Cmd::Rom,          "/rom",          "",            "SROM", "OKAY", false},
    {Cmd::Exe,          "/exe",          "",            "SEXE", "OKAY", false},
    {Cmd::Jmp,          "/jmp",          "",            "JUMP", "OKAY", false},
    {Cmd::Jal,          "/jal",          "",            "CALL", "OKAY", false},
    {Cmd::Dump,         "/dump",         "",            "DUMP", "OKAY", false},
    {Cmd::Watch,        "/watch",        "",            "HEXD", "OKAY", false},
    {Cmd::Poke8,        "/poke8",        "",            "SBIN", "OKAY", false},
    {Cmd::Poke16,       "/poke16",       "",            "SBIN", "OKAY", false},
    {Cmd::Poke32,       "/poke32",       "",            "SBIN", "OKAY", false},
    {Cmd::Reset,        "/reset",        "/rest",       "REST", "",     false},
    {Cmd::Ping,         "/ping",         "/dbg",        "PING", "PONG", false},
    {Cmd::Debug,        "/debug",        "",            "DEBG", "OKAY", false},
    {Cmd::Bridge,       "/bridge",       "/listen",     "",     "",     false},
    {Cmd::Gdb,          "/gdb",          "",            "DEBG", "OKAY", false},
    {Cmd::Halt,         "/halt",         "",            "HALT", "HLTD", false},
    {Cmd::Cont,         "/continue",     "/cont",       "CONT", "OKAY", false},
    {Cmd::Regs,         "/regs",         "",            "",     "",     false},
    {Cmd::SetReg,       "/setreg",       "",            "",     "",     false},
    {Cmd::HookRead,     "/hookread",     "",            "HKRD", "OKAY", false},
    {Cmd::HookWrite,    "/hookwrite",    "",            "HKWR", "OKAY", false},
    {Cmd::HookExec,     "/hookex",       "",            "HKEX", "OKAY", false},
    {Cmd::Unhook,       "/unhook",       "",            "UNHK", "OKAY", false},
    {Cmd::McDown,       "/mcdown",       "/mcdn",       "MCDN", "OKAY", false},
    {Cmd::McUp,         "/mcup",         "",            "MCUP", "OKAY", false},
    {Cmd::WipeMem,      "/wipemem",      "",            "DEBG", "OKAY", false},
    {Cmd::Stdin,        "/stdin",        "",            "STDI", "STOK", false},
    {Cmd::Type,         "/type",         "",            "",     "",     false},

    {Cmd::Monitor,      "/monitor",      "/m",          "",     "",     true},
    {Cmd::Dest,         "/dest",         "/d",          "",     "",     true},
    {Cmd::Fast,         "/fast",         "",            "",     "",     true},
    {Cmd::Medi,         "/medi",         "",            "",     "",     true},
    {Cmd::Slow,         "/slow",         "",            "",     "",     true},
    {Cmd::Ftdi,         "/ftdi",         "",            "",     "",     true},
    {Cmd::ReturnToSlow, "/returntoslow", "",            "",     "",     true},
    {Cmd::PsxBaud,      "/psxbaud",      "",            "",     "",     true},
    {Cmd::PcBaud,       "/pcbaud",       "/pcpostbaud", "",     "",     true},
    {Cmd::PcPreBaud,    "/pcprebaud",    "",            "",     "",     true},
    {Cmd::Flat,         "/flat",         "",            "FLAT", "OKFL", true},
    {Cmd::Gaps,         "/gaps",         "",            "GAPS", "OKGP", true},
    {Cmd::Verbose,      "/verbose",      "/v",          "",     "",     true},
    {Cmd::NoManifest,   "/nomanifest",   "",            "",     "",     true},
};

constexpr const char* CacheFile = "comport.txt";
constexpr const char* DestHelp = "e.g. /dest /dev/ttyUSB0 or /dest 127.0.0.1:3333";

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

const CmdInfo* findCommand(const std::string& arg) {
    std::string name = lower(arg);
    for (const CmdInfo& c : Commands)
        if (name == c.name || (*c.alias && name == c.alias)) return &c;
    return nullptr;
}

template <class T> bool parseNumber(std::string_view s, T& out, int base) {
    auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), out, base);
    return !s.empty() && err == std::errc{} && end == s.data() + s.size();
}

bool parseHex(std::string_view s, uint32_t& out) {
    if (s.starts_with("0x") || s.starts_with("0X")) s.remove_prefix(2);
    return parseNumber(s, out, 16);
}

bool parseIpPort(const std::string& s, std::string& ip, uint16_t& port) {
    size_t colon = s.find(':');
    if (colon == std::string::npos) return false;
    in_addr parsed;
    uint16_t p;
    std::string host = s.substr(0, colon);
    if (inet_pton(AF_INET, host.c_str(), &parsed) != 1) return false;
    if (!parseNumber(std::string_view(s).substr(colon + 1), p, 10) || p == 0) return false;
    ip = host;
    port = p;
    return true;
}

// Unlike the original this takes anything in /dev, not just /dev/tty*, so the
// stable names in /dev/serial/by-id work too.
bool parseDest(const std::string& s, Options& o) {
    if (parseIpPort(s, o.device, o.tcpPort)) return true;
    if (!s.starts_with("/dev/") || s.size() < 6) return false;
    o.device = s;
    o.tcpPort = 0;
    return true;
}

// The Playstation's speeds are whole divisions of this.
constexpr uint32_t BaseBaud = 2073600;

uint32_t parsePsxBaud(const std::string& s) {
    uint32_t baud = 0;
    if (parseNumber(std::string_view(s), baud, 10))
        for (uint32_t div = 1; div < 74; div++)
            if (BaseBaud / div == baud) return baud;

    std::string msg = "'" + s + "' isn't a speed the PS1 can do. It has to be 2073600 divided by a whole number, e.g.:\n";
    for (uint32_t div = 1; div < 20; div++) msg += std::format("  {}\n", BaseBaud / div);
    throw Error(msg);
}

class ArgReader {
public:
    explicit ArgReader(const std::vector<std::string>& args) : args_(args) {}

    bool done() const { return pos_ == args_.size(); }
    std::string next() { return args_[pos_++]; }
    std::string command() {
        command_ = next();
        return command_;
    }

    std::string text(const char* what) {
        if (done()) throw Error(std::format("{} needs {}.", command_, what));
        return next();
    }
    uint32_t hex(const char* what) {
        std::string s = text(what);
        uint32_t v;
        if (!parseHex(s, v)) throw Error(std::format("{} needs {} like 0x80010000, not '{}'.", command_, what, s));
        return v;
    }
    uint32_t card() {
        std::string s = text("a memory card slot (0 or 1)");
        if (s != "0" && s != "1") throw Error(std::format("{} needs a memory card slot, 0 or 1, not '{}'.", command_, s));
        return s == "1";
    }
    uint32_t baud() {
        std::string s = text("a speed like 115200");
        uint32_t v;
        if (!parseNumber(std::string_view(s), v, 10) || v == 0)
            throw Error(std::format("{} needs a speed like 115200, not '{}'.", command_, s));
        return v;
    }
    void ipPort(std::string& ip, uint16_t& port) {
        std::string s = text("an address like 127.0.0.1:3333");
        if (!parseIpPort(s, ip, port))
            throw Error(std::format("{} needs an address like 127.0.0.1:3333, not '{}'.", command_, s));
    }

private:
    const std::vector<std::string>& args_;
    size_t pos_ = 0;
    std::string command_;
};

void loadInput(Options& o, const std::string& path) {
    o.fileName = path;
    o.fileData = readFile(path);
    if (o.fileData.empty()) throw Error("'" + path + "' is empty.");
}

void parseOne(ArgReader& in, const CmdInfo& info, Options& o) {
    switch (info.id) {
        case Cmd::Exe:
        case Cmd::Rom:
            loadInput(o, in.text("a file name"));
            break;
        case Cmd::Bin: {
            // The original wants FILE ADDRESS, but its own help and readme say
            // ADDRESS FILE. Take either.
            std::string a = in.text("a file name and an address");
            std::string b = in.text("a file name and an address");
            if (a.starts_with("0x") && parseHex(a, o.addr) && !fileExists(a)) std::swap(a, b);
            if (!parseHex(b, o.addr)) throw Error(std::format("/bin needs an address like 0x80010000, not '{}'.", b));
            loadInput(o, a);
            break;
        }
        case Cmd::Dump:
            o.addr = in.hex("an address");
            o.size = in.hex("a size");
            o.fileName = in.text("a file name (or * to pick one)");
            break;
        case Cmd::Watch:
            o.addr = in.hex("an address");
            o.size = in.hex("a size");
            break;
        case Cmd::Jmp:
        case Cmd::Jal:
        case Cmd::HookRead:
        case Cmd::HookWrite:
        case Cmd::HookExec:
            o.addr = in.hex("an address");
            break;
        case Cmd::Poke8:
        case Cmd::Poke16:
        case Cmd::Poke32:
            o.addr = in.hex("an address");
            o.value = in.hex("a value");
            break;
        case Cmd::WipeMem:
            o.value = in.hex("a value");
            o.addr = in.hex("an address");
            break;
        case Cmd::SetReg:
            o.text = in.text("a register name");
            o.value = in.hex("a value");
            break;
        case Cmd::McUp:
            o.card = in.card();
            loadInput(o, in.text("a file name"));
            break;
        case Cmd::McDown:
            o.card = in.card();
            o.fileName = in.text("a file name");
            break;
        case Cmd::Bridge:
        case Cmd::Gdb:
            in.ipPort(o.listenIp, o.listenPort);
            break;
        case Cmd::Stdin:
        case Cmd::Type:
            o.text = in.text("some text");
            break;

        case Cmd::Dest: {
            std::string s = in.text("a serial port or IP:PORT");
            if (!parseDest(s, o)) throw Error(std::format("'{}' isn't a serial port or IP:PORT, {}", s, DestHelp));
            break;
        }
        case Cmd::Fast: o.speed = SpeedFast; break;
        case Cmd::Medi: o.speed = SpeedMedi; break;
        case Cmd::Slow: o.speed = SpeedSlow; break;
        case Cmd::Ftdi: o.ftdi = true; break;
        case Cmd::ReturnToSlow: o.returnToSlow = true; break;
        case Cmd::PsxBaud: o.psxBaud = parsePsxBaud(in.text("a speed like 115200")); break;
        case Cmd::PcBaud: o.pcBaud = in.baud(); break;
        case Cmd::PcPreBaud: o.pcPreBaud = in.baud(); break;
        case Cmd::Flat: o.flat = true; break;
        case Cmd::Gaps: o.gaps = true; break;
        case Cmd::Monitor: o.monitor = true; break;
        case Cmd::Verbose: logging::verbose = true; break;
        case Cmd::NoManifest: o.gdbManifest = false; break;

        default:
            break;  // no parameters
    }
}

void loadOrSaveDest(Options& o) {
    if (!o.device.empty()) {
        std::string dest = o.tcpPort ? o.device + ":" + std::to_string(o.tcpPort) : o.device;
        try {
            writeFile(CacheFile, Bytes(dest.begin(), dest.end()));
        } catch (const Error& e) {
            warn("Couldn't remember the port for next time. {}", e.what());
        }
        return;
    }

    std::string saved;
    if (fileExists(CacheFile)) {
        Bytes raw = readFile(CacheFile);
        saved.assign(raw.begin(), raw.end());
        while (!saved.empty() && isspace(static_cast<unsigned char>(saved.back()))) saved.pop_back();
    }
    if (saved.empty()) throw Error(std::format("Which port is the PS1 on? {}", DestHelp));
    if (!parseDest(saved, o))
        throw Error(std::format("comport.txt contains '{}', which isn't a serial port or IP:PORT.\nUse /dest once to replace it, {}", saved, DestHelp));
    o.deviceFromCache = true;
}

}  // namespace

const CmdInfo& cmdInfo(Cmd id) {
    for (const CmdInfo& c : Commands)
        if (c.id == id) return c;
    static constexpr CmdInfo none{Cmd::None, "", "", "", "", false};
    return none;
}

Options parseArgs(const std::vector<std::string>& args) {
    Options o;
    ArgReader in(args);

    while (!in.done()) {
        std::string arg = in.command();
        const CmdInfo* info = findCommand(arg);
        if (!info) {
            std::string hint;
            if (arg.starts_with("/dev/") || arg.find(':') != std::string::npos)
                hint = "\nThe port needs /dest in front of it, " + std::string(DestHelp);
            throw Error("Unknown command: " + arg + hint);
        }
        if (!info->isOption) {
            if (o.command != Cmd::None)
                throw Error(std::format("Only one command at a time please, got both {} and {}.", cmdInfo(o.command).name, info->name));
            o.command = info->id;
        }
        parseOne(in, *info, o);
    }

    bool customBaud = o.psxBaud || o.pcBaud || o.pcPreBaud;
    if (customBaud && (o.speed || o.ftdi)) throw Error("Don't mix /fast, /medi, /slow or /ftdi with /psxbaud and /pcbaud.");
    if (o.command == Cmd::None && !o.monitor && !o.speed && !customBaud && !o.flat && !o.gaps)
        throw Error("Nothing to do. Add a command like /exe, /dump or /m.");
    if ((o.command == Cmd::Dump || o.command == Cmd::Watch) && o.size == 0) throw Error("The size can't be 0.");
    if (o.command == Cmd::WipeMem && (o.addr < 0x80000000 || o.addr >= 0x80200000))
        throw Error("/wipemem needs an address between 0x80000000 and 0x801FFFFF.");

    loadOrSaveDest(o);
    return o;
}

void printBanner() {
    info("================================================================================\n"
         "    NOPS for Linux - native port of NOPS v18 (8.0.M) by JonathanDotCel\n"
         "    Thanks: Jihad of HITMEN, Shendo, Type79, Dax,\n"
         "            r0r0, Skitchin, danhans42, Schnappy, smf,\n"
         "            Nicolas Noble, T0fuZ, Arthur & spicyjpeg!\n"
         "\n"
         "            Instructions :  http://unirom.github.io\n"
         "            Discord      :  http://psx.dev\n"
         "================================================================================\n");
}

void printUsage() {
    info(R"(Usage: nops COMMAND [OPTIONS] [/dest PORT]

  PORT is a serial port (/dev/ttyUSB0) or another machine (192.168.0.7:3333).
  It's remembered in ./comport.txt, so you only need it once per folder.

Sending
  /exe FILE                 run a .exe or .elf
  /bin FILE ADDR            upload a file to an address
  /rom FILE                 flash a ROM to the cartridge
  /poke8  ADDR VALUE        write one value (also /poke16, /poke32)
  /type TEXT                type text into the PS1's stdin

Receiving
  /dump ADDR SIZE FILE      save memory to a file (* picks a name)
      RAM    0x80000000 0x200000        BIOS        0xBFC00000 0x80000
      ROM    0x1F000000 0x80000         Scratchpad  0x1F800000 0x400
  /watch ADDR SIZE          show memory on screen, over and over
  /m, /monitor              show what the PS1 prints, and serve PCDRV files.
                            Works on its own or after another command.

Program flow
  /jmp ADDR                 jump to an address
  /jal ADDR                 call an address
  /reset                    restart the PS1
  /ping                     check for an answer (Unirom 8.0.K: debug mode only)

Memory cards
  /mcdown 0|1 FILE          save a card to a file
  /mcup 0|1 FILE            write a file to a card, replacing everything on it

Debugging (needs debug mode: /debug, or L1+Square on the PS1)
  /debug                    enter debug mode
  /halt, /cont              pause and continue
  /regs                     show the registers from the last halt
  /setreg REG VALUE         change a register while halted
  /hookread ADDR            halt when an address is read
  /hookwrite ADDR           ...written
  /hookex ADDR              ...or executed
  /unhook                   remove the hook
  /wipemem VALUE ADDR       fill memory from ADDR to the end

Servers
  /bridge IP:PORT           share the serial port over TCP
  /gdb IP:PORT              let GDB connect, e.g. /fast /gdb 127.0.0.1:3333
  /nomanifest               don't describe the target to GDB (for IDA)

Speed
  /fast                     518400 baud. Add it to every command until you reset.
  /medi                     414720 baud (Unirom 8.0.M or newer)
  /slow                     back to 115200 baud
  /returntoslow             go back to 115200 on the PC once the command is done
  /psxbaud N, /pcbaud N     custom speeds (Unirom 8.0.M or newer)
  /pcprebaud N              speed to start talking at, if the PS1 isn't at 115200
  /ftdi                     for the FTDI cartridge mod

Other options
  /flat, /gaps              force the cartridge type (Unirom 8.0.K or newer)
  /v, /verbose              show what's going on

Examples
  nops /exe psx_helloworld.exe /m /dest /dev/ttyUSB0
  nops /fast /exe game.exe /returntoslow /m
  nops /fast /dump 0xBFC00000 0x80000 bios.bin
)");
}
