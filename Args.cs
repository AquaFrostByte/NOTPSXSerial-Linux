// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

using System;
using System.Linq;

public enum Command
{

    NOT_SET,

    // Single main command, like Upload EXE, Upload ROM, etc
    // (separate from switches like

    // Upload

    [Command("/bin")]
    [NeedsInputFile]
    [NeedsAddress]
    [ChallengeResponse("SBIN", "OKAY")]
    SEND_BIN,

    [Command("/rom")]
    [NeedsInputFile]
    [ChallengeResponse("SROM", "OKAY")]
    SEND_ROM,

    [Command("/exe")]
    [NeedsInputFile]
    [ChallengeResponse("SEXE", "OKAY")]
    SEND_EXE,

    // Flow control

    [Command("/jmp")]
    [ChallengeResponse("JUMP", "OKAY")]
    [NeedsAddress]
    JUMP_JMP,

    [Command("/jal")]
    [ChallengeResponse("CALL", "OKAY")]
    [NeedsAddress]
    JUMP_CALL,

    // Download / Peek

    [Command("/dump")]
    [ChallengeResponse("DUMP", "OKAY")]
    [NeedsAddress]
    [NeedsSize]
    [NeedsOutputFile]
    DUMP,

    [Command("/watch")]
    [ChallengeResponse("HEXD", "OKAY")]
    [NeedsAddress]
    [NeedsSize]
    WATCH,

    // Poke commands

    [Command("/poke8")]
    [ChallengeResponse("SBIN", "OKAY")]
    [NeedsAddress]
    [NeedsHexValue]
    POKE8,

    [Command("/poke16")]
    [ChallengeResponse("SBIN", "OKAY")]
    [NeedsAddress]
    [NeedsHexValue]
    POKE16,

    [Command("/poke32")]
    [ChallengeResponse("SBIN", "OKAY")]
    [NeedsAddress]
    [NeedsHexValue]
    POKE32,

    // Various

    [Command("/reset", "/rest")]
    [ChallengeResponse("REST", "OKAY")]
    RESET,

    [Command("/ping", "/dbg")]
    [ChallengeResponse("PING", "PONG")]
    PING,

    // Debug mode functions

    // install Unirom kernel-resident debug SIO
    [Command("/debug")]
    [ChallengeResponse("DEBG", "OKAY")]
    DEBUG,

    // UART-TCP bridge
    [Command("/bridge", "/listen")]
    [NeedsIP]
    [NeedsPort]
    [ChallengeResponse("NONE", "OKAY")]
    BRIDGE,

    // combines /debug and /bridge
    [Command("/gdb")]
    [NeedsIP]
    [NeedsPort]
    [ChallengeResponse("DEBG", "OKAY")]
    GDB,

    [Command("/halt")]
    [ChallengeResponse("HALT", "HLTD")]
    HALT,

    [Command("/continue", "/cont")]
    [ChallengeResponse("CONT", "OKAY")]
    CONT,

    [Command("/regs")]
    REGS,

    [Command("/setreg")]
    [NeedsRegister]
    [NeedsHexValue]
    SETREG,

    // Debug hooks

    [Command("/hookread")]
    [NeedsAddress]
    [ChallengeResponse("HKRD", "PONG")]
    HOOKREAD,

    [Command("/hookwrite")]
    [NeedsAddress]
    [ChallengeResponse("HKWR", "OKAY")]
    HOOKWRITE,

    [Command("/hookex")]
    [NeedsAddress]
    [ChallengeResponse("HKEX", "OKAY")]
    HOOKEXEC,

    [Command("/unhook")]
    [ChallengeResponse("UNHK", "OKAY")]
    UNHOOK,

    // Memcard

    [Command("/mcdown", "/mcdn")]
    [NeedsCardNumber]
    [NeedsOutputFile]
    [ChallengeResponse("MCDN", "HLTD")]
    MCDOWN,

    [Command("/mcup")]
    [NeedsCardNumber]
    [NeedsInputFile]
    [ChallengeResponse("MCUP", "OKAY")]
    MCUP,

    [Command("/wipemem")]
    [NeedsHexValue]
    [NeedsAddress]
    WIPEMEM,

    [Command("/stdin")]
    [NeedsString]
    [ChallengeResponse("STDI", "STOK")]
    STDIN,

    [Command("/type")]
    [NeedsString]
    TYPESTRING,

    //
    // Secondary params
    // flow control, speed, etc
    //

    [SecondaryCommand("/monitor", "/m")]
    MONITOR,

    [SecondaryCommand("/dest", "/d")]
    DEST,

    [SecondaryCommand("/fast")]
    FAST,

    [SecondaryCommand("/medi")]
    MEDI,

    [SecondaryCommand("/slow")]
    SLOW,

    [SecondaryCommand("/ftdi")]
    FTDI,

    [SecondaryCommand("/returntoslow")]
    RETURNTOSLOW,

    [SecondaryCommand("/psxbaud")]
    [NeedsValue]
    PSXBAUD,

    [SecondaryCommand("/pcbaud", "/pcpostbaud")]
    [NeedsValue]
    PCBAUD,

    // in case your PSX is stuck at some esoteric
    // baud rate and you need to get the PC there
    // before negotiating the new speeds
    [SecondaryCommand("/pcprebaud")]
    [NeedsValue]
    PCPREBAUD,

    [SecondaryCommand("/flat")]
    FLAT,

    [SecondaryCommand("/gaps")]
    GAPS,

    [SecondaryCommand("/verbose", "/v")]
    VERBOSE,

    [SecondaryCommand("/nomanifest")]
    NOMANIFEST,

    /*
    // Deprecated as of 8.0.C's self-correcting algo
    [Command( "/verify" )]
    [ChallengeResponse("SBIN","OKAY")]    
    [NeedsInputFile]
    [NeedsAddress]	
    VERIFY,
    */

    COUNT

};

//
// What follows is a painful amount of glue logic.
// Enjoy
//

// Funcs to convert Commands to/from strings
public static class CommandExtensions
{

    // return the raw textural "/rom", "/exe" etc
    // for a given command.
    public static string Text(this Command inMode)
    {
        CommandAttribute[] attrs = GetAttributes<CommandAttribute>(inMode);
        if (attrs.Length == 0)
        {
            return "";
        }
        return attrs[0].textVal;

    }

    // Alias e.g. /m for /monitor
    public static string Alias(this Command inMode)
    {
        CommandAttribute[] attr = GetAttributes<CommandAttribute>(inMode);
        if (attr.Length == 0)
        {
            return "";
        }
        return attr[0].alias;

    }

    // Value sent to Unirom to check if it supports this command
    public static string Challenge(this Command inMode)
    {
        ChallengeResponseAttribute[] attrs = GetAttributes<ChallengeResponseAttribute>(inMode);
        if (attrs.Length == 0)
        {
            return "";
        }
        return attrs[0].challenge;
    }

    // Value expected back from unirom to check if it supports this command
    public static string Response(this Command inMode)
    {
        ChallengeResponseAttribute[] attrs = GetAttributes<ChallengeResponseAttribute>(inMode);
        if (attrs.Length == 0)
        {
            return "";
        }
        return attrs[0].response;
    }

    // Is this a secondary arg like /m, /fast, /returntoslow, etc
    // As opposed to a primary function like /exe, /rom, /dump, etc
    public static bool IsSecondary(this Command inMode)
    {
        SecondaryCommandAttribute[] attrs = GetAttributes<SecondaryCommandAttribute>(inMode);
        if (attrs.Length == 0)
        {
            return false;
        }
        return true;
    }

    public static T[] GetAttributes<T>(this Command inCmd) where T : Attribute
    {
        // Is LINQ a scourge or the most beautiful thing ever?
        T[] attrs = inCmd.GetType().GetField(inCmd.ToString()).GetCustomAttributes(typeof(T), false).Cast<T>().ToArray();
        return attrs;
    }

    // Attempt to return a command like SEXE or SROM from /exe or /rom
    // returns CommandMode.NOT_SET if no matches.
    public static Command CommandFromString(string inParam)
    {

        if (string.IsNullOrEmpty(inParam))
        {
            return Command.NOT_SET;
        }

        string lowerParam = inParam.ToLower();
        Command[] allModes = (Command[])Enum.GetValues(typeof(Command));

        for (int i = 0; i < allModes.Length; i++)
        {
            if (allModes[i].Text() == inParam || allModes[i].Alias() == inParam)
            {
                return allModes[i];
            }
        }
        return Command.NOT_SET;
    }

} // CommandExtensions

//
// Attrs:
//

// Functional Attrs:

public class CommandAttribute : System.Attribute
{
    public string textVal { get; }
    public string alias { get; }
    public CommandAttribute(string inCommand, string inAlias = "")
    {
        textVal = inCommand;
        alias = inAlias;
    }
}

public class SecondaryCommandAttribute : CommandAttribute
{
    public SecondaryCommandAttribute(string inCommand, string inAlias = "") : base(inCommand, inAlias) { }
}

// The challenge we'll send to the PSX to check if this version of
// unirom supports the this particular command, and the response
// we expect to get back if it does.
public class ChallengeResponseAttribute : System.Attribute
{
    public string challenge { get; }
    public string response { get; }
    public ChallengeResponseAttribute(string inChallenge, string inResponse)
    {
        challenge = inChallenge;
        response = inResponse;
    }
}

// Non functional attributes, purely for the programmer:

public class NeedsInputFileAttribute : System.Attribute { }
public class NeedsOutputFileAttribute : System.Attribute { }
public class NeedsAddressAttribute : System.Attribute { }
public class NeedsSizeAttribute : System.Attribute { }
public class NeedsRegisterAttribute : System.Attribute { }
public class NeedsValueAttribute : System.Attribute { }
public class NeedsHexValueAttribute : System.Attribute { }
public class NeedsCardNumberAttribute : System.Attribute { }
public class NeedsPortAttribute : System.Attribute { }
public class NeedsIPAttribute : System.Attribute { }
public class NeedsStringAttribute : System.Attribute { }