// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Additionally, the ELFSharp binary is licensed under the terms
// of the LLVM Release license. See ELFSharp_license.txt
//
// NoPS: PC Side companion for Unirom 8
// Feb 2020 - github.com/JonathanDotCel
//
// Recent changes::
//
// 28_08_2022 - Release 16 - (~8.0.K)
//  - Skitchin's GDB support
//
// 25_06_2026 - Release 17 - (~8.0.M)
// - USBMod tweaks (ty dan)
// - Add /medi speed (ty nic)
// - Fixed switching back to 115200 after using /fast and /slow
//
// 01_07_2026 - Release 18 - (~8.0.M)
// - add /returntoslow switch
// - custom baud rates (including pre-baud)
// - restore missing DTR, RTS and Handshake for > 3-wire serial setups
// - simplify fast/slow
// - tidy up some of the inheritance a bit
// - add little notice to show that the monitor is running
// - replaced arg parsing
// - require /dest param to avoid amgiguity
// - distinguish between primary/secondary commands
// - neaten up and clarify a lot of error output
// - added aliases for various commands like /m & /monitor, etc
// - update formatting & .editorconfig

// Cases which have previously caused issues:
// /fast /gdb 127.0.0.1:3333 COM19 /m
// nops /psxbaud 115200 /m
// nops /pcprebaud 510000 /psxbaud 115200 /pcbaud 115200 /m
// nops /pcbaud 510000 /psxbaud 518400 /exe unirom_b.exe /returntoslow /m /dest COM3

#define DebugArgs

using System;
using System.Threading;

using static GlobalState;

internal partial class Program
{

    public static TargetDataPort activeSerial = null;
    public static UInt32 protocolVersion = 1;

    // Quite satisfyingly small
    private static void Main(string[] args)
    {

        Log.SetLevel(LogType.Info | LogType.Warning | LogType.Error);

        Utils.InitConsole();

        // Verify all the required args are present and parsed properly
        if (!ArgParser.VerifyArgs(args))
        {
            return;
        }

        // Do stuff about it.
        ExecuteCommands();
    }

    /// <summary>
    /// Set up a new UART or TCP connection and terminate any previous ones.
    /// The new connection will be immediately globally available.
    /// </summary>
    /// <param name="inBaudOrZero">Baud rate for serial, ignored for TCP</param>
    /// <param name="configOrNull">Will be auto-created from global state if null</param>
    private static bool NewSIO(UInt32 inBaudOrZero, PortConfig configOrNull = null)
    {

        if (activeSerial != null) activeSerial.Close();

        // We need to find a suitable overlap in frequencies which can be divided
        // from the Playstation's clock and from the FTDI/clone, with some wiggle room.
        //
        // PSX/libs uses whole integer divisions of 2073600 for anything over 115200
        // giving us 518400 close to the half-megabyte mark.
        //		
        // Most FTDI/clones seem to operate in 2xinteger divisions of 48mhz
        // giving us 510000 or 521000 close to the half-megabyte mark. e.g. (48m/47/2) or (48m/46/2)
        //
        // 5210000 (and even 518400) is a little fast, but the lower end
        // of things (510000 to 518300) seems pretty stable.
        //
        // note: psx @ 518400, pc @ 510000
        //

        PortConfig config = configOrNull ?? MakePortConfig();

        if (config.isTCP)
        {
            activeSerial = new TCPTarget(config.tcpTargetDevice, config.tcpTargetPort, config);
        }
        else
        {
            activeSerial = new SerialTarget(destDeviceOrIP, inBaudOrZero, config);
            Log.WriteLine($"PC Switched to baud: {inBaudOrZero}");
        }

        try
        {
            activeSerial.Open();
        }
        catch (System.Exception exception)
        {
            Log.WriteLine("Error opening temporary serial port on " + destDeviceOrIP + " speed=" + inBaudOrZero + "!", LogType.Error);
            Log.WriteLine(exception.Message, LogType.Error);
            return false;
        }

        return true;

    }

    /// <summary>
    /// We've parsed everything from stdin, prepare the target
    /// device, and execute any pending operations.
    /// </summary>
    /// <returns>success?</returns>
    private static bool ExecuteCommands()
    {

        Header.PrintUsage(true);

        if (usingCachedComportOrIP)
        {
            Log.WriteLine("Using cached /dest " + destDeviceOrIP + " from comport.txt\n");
        }

        //
        // Process the secondary/standalone/baudrate commands
        // /fast, /slow, /m, etc
        //
        if (destTCPPort != 0)
        {

            if (!NewSIO(0)) return false;

        }
        else
        if (enterFTDIMode)
        {

            if (!NewSIO(SIOBaud.FTDI.PCSpeed())) return false;

        }
        else if (useCustomBauds)
        {

            // Custom bauds

            // Note: this also ensure we have a non-null serial
            if (pendingPCPreSpeed == 0)
            {
                pendingPCPreSpeed = SIOBaud.DEFAULT.PCSpeed();
            }
            if (!NewSIO(pendingPCPreSpeed)) return false;

            if (pendingPSXSpeed != 0)
            {

                // if we're using a custom PSX speed, we need to tell it first.
                bool res = TransferLogic.SetBaud(pendingPSXSpeed);
                if (!res)
                {
                    return false;
                }
                // unirom does a small delay between sending
                // the baud ack and actually switching bauds.
                // lets nops read it before any change-induced
                // serial noise.
                Thread.Sleep(100);
            }

            if (pendingPCPostSpeed != 0)
            {
                if (!NewSIO(pendingPCPostSpeed)) return false;
            }

        }
        else
        {

            // Existing/builting speeds

            // Start by switching to 115200
            if (!NewSIO(SIOBaud.DEFAULT.PCSpeed())) return false;

            // Then tell the PSX to jump to the new baud rate
            // the raw bytes for e.g. "FAST" or "MEDI"            
            activeSerial.Write(BitConverter.GetBytes(pendingBuiltinSpeed.FourCC()), 0, 4);
            Thread.Sleep(100);

            // then switch the pc to the same speed

            if (!NewSIO(pendingBuiltinSpeed.PCSpeed())) return false;

        }


        // Older versions will just time out
        if (forceFlatMode)
        {
            if (!TransferLogic.ChallengeResponse("FLAT", "OKFL", 500))
            {
                Utils.Error("This version of unirom doesn't support /flat or /gaps, try 8.0.K or higher!");
                return false;
            }
            else
            {
                Log.WriteLine("Forced flat mode...", LogType.Info);
            }
        }
        if (forceGappedMode)
        {
            if (!TransferLogic.ChallengeResponse("GAPS", "OKGP", 500))
            {
                Utils.Error("This version of unirom doesn't support /flat or /gaps, try 8.0.K or higher!");
                return false;
            }
            else
            {
                Log.WriteLine("Forced gapped mode...");
            }
        }

        // If we got /m on its own
        if (monitorComms && mainCommand == Command.NOT_SET)
        {
            Bridge.MonitorSerial();
            return true;
        }

        // we just did 'nops /fast /m' or something
        // We got only secondary commands like `/fast /monitor /dest COM3`
        // There's nothing to upload/download next, so early return
        if (mainCommand == Command.NOT_SET)
        {
            return true;
        }


        //
        // A little cleanup...
        //

        // Clear the SIO buffer incase the last program has been spamming
        Log.WriteLine("Emptying buffer... ", LogType.Debug);
        while (activeSerial.BytesToRead != 0)
        {
            Log.Write("" + (char)activeSerial.ReadByte(), LogType.Stream);
        }
        Log.WriteLine("...done!\n\n", LogType.Debug);

        // Flush out the buffer before higher speed logging
        Log.FlushBuffer();

        //
        // Process the primary commands
        //

        Log.WriteLine($"Starting command: {mainCommand.Text()}");

        switch (mainCommand)
        {

            default:
                break;

            // Upload:

            case Command.SEND_EXE:
                TransferLogic.Command_SendEXE(argFileRawBytes);
                break;

            case Command.SEND_BIN:
                TransferLogic.Command_SendBin(argAddr, argFileRawBytes);
                break;

            case Command.SEND_ROM:
                TransferLogic.Command_SendROM(argAddr, argFileRawBytes);
                break;

            // Program Flow

            case Command.JUMP_JMP:
                TransferLogic.Command_JumpAddr(argAddr);
                break;

            case Command.JUMP_CALL:
                TransferLogic.Command_CallAddr(argAddr);
                break;

            // Utility

            case Command.PING:
                TransferLogic.ChallengeResponse(mainCommand);
                break;

            case Command.RESET:
                TransferLogic.WriteChallenge(mainCommand.Challenge());
                break;

            case Command.WIPEMEM:
                if (!TransferLogic.Command_WipeMem(argAddr, argValue)) return false;
                break;

            // Peek/Read Funcs

            case Command.DUMP:
                if (!TransferLogic.Command_Dump(argAddr, argSize, argFileName))
                    return false;
                break;

            case Command.WATCH:
                TransferLogic.Watch(argAddr, argSize);
                return true;

            // Debug funcs

            case Command.DEBUG:
                // if it returns true, we might enter /m (monitor) mode, etc
                if (
                    !TransferLogic.ChallengeResponse(mainCommand)
                ) return false;

                break;

            case Command.HALT:
                Log.SetLevel(LogType.Info | LogType.Warning | LogType.Error | LogType.Debug);
                TransferLogic.Halt(false);
                break;

            case Command.CONT:
                Log.SetLevel(LogType.Info | LogType.Warning | LogType.Error | LogType.Debug);
                TransferLogic.Cont(false);
                break;

            case Command.REGS:
                Log.SetLevel(LogType.Info | LogType.Warning | LogType.Error | LogType.Debug);
                TransferLogic.Command_DumpRegs();
                break;

            case Command.SETREG:
                Log.SetLevel(LogType.Info | LogType.Warning | LogType.Error | LogType.Debug);
                if (!TransferLogic.Command_SetReg(argRegister, argValue))
                {
                    return Utils.Error("Couldn't set reg " + argRegister + " to " + argValue, false);
                }
                break;

            // Hook funcs

            case Command.HOOKREAD:
            case Command.HOOKWRITE:
            case Command.HOOKEXEC:
                Log.SetLevel(LogType.Info | LogType.Warning | LogType.Error | LogType.Debug);
                TransferLogic.HookAddr(mainCommand, argAddr);
                break;

            case Command.UNHOOK:
                Log.SetLevel(LogType.Info | LogType.Warning | LogType.Error | LogType.Debug);
                TransferLogic.Unhook();
                break;

            // Poke

            case Command.POKE8:
                {
                    byte[] bytes = { (byte)(argValue & 0xFF) };
                    TransferLogic.Command_SendBin(argAddr, bytes);
                }
                break;

            case Command.POKE16:
                {
                    short shorty = (short)(argValue & 0xFFFF);
                    byte[] bytes = BitConverter.GetBytes(shorty);
                    TransferLogic.Command_SendBin(argAddr, bytes);
                }
                break;

            case Command.POKE32:
                {
                    byte[] bytes = BitConverter.GetBytes(argValue);
                    TransferLogic.Command_SendBin(argAddr, bytes);
                }
                break;

            // Memory card 

            case Command.MCUP:
                if (!TransferLogic.Command_MemcardUpload(argMemcardNum, argFileRawBytes)) return false;
                break;

            case Command.MCDOWN:
                if (!TransferLogic.Command_MemcardDownload(argMemcardNum, argFileName))
                    return false;
                break;

            // Debugging

            case Command.GDB:
                Bridge.Init(MonitorMode.GDB, argListenPort, argIP);
                break;

            case Command.BRIDGE:
                Bridge.Init(MonitorMode.SERIALBRIDGE, argListenPort, argIP);
                break;

            // STDIN / Raw

            case Command.TYPESTRING:
                TransferLogic.Command_TypeString(argString);
                break;


        }


        // The user probs wants to upload in fast mode
        // then switch back to slow mode as the uploaded
        // program defaults to 115200 (e.g. unirom)
        if (switchBackToSlowModeWhenFinished)
        {
            if (NewSIO(SIOBaud.DEFAULT.PCSpeed()))
            {
                Console.WriteLine($"Switched back to {(int)SIOBaud.DEFAULT.PCSpeed()} baud...");
            }
            else
            {
                Utils.Error($"Failed to switch back to {(int)SIOBaud.DEFAULT.PCSpeed()} baud...");
            }
        }

        //
        // All done, are we leaving the comms monitor open?
        //

        if (monitorComms)
        {
            Bridge.MonitorSerial();
        }
        else
        {
            Log.WriteLine("\n Bye!");
            activeSerial.Close();
        }

        return true;

    } // execute

    // Create a new config from the global state
    private static PortConfig MakePortConfig()
    {
        PortConfig config = new PortConfig();

        if (enterFTDIMode)
        {
            config.skipAcks = true;
        }

        if (destTCPPort != 0)
        {
            config.isTCP = true;
            config.tcpTargetDevice = destDeviceOrIP;
            config.tcpTargetPort = destTCPPort;
        }

        return config;
    }

} // Main Class







