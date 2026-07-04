// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

using System;

public static class PSXBauds
{

    public enum ValidPSXBauds : UInt32
    {

        DIV_1 = 2073600, // max baud
        DIV_2 = 1036800,
        DIV_3 = 691200,
        DIV_4 = 518400,  // nops' default for /fast
        DIV_5 = 414720,  // nops' default for /medi
        DIV_6 = 345600,
        DIV_7 = 296228,
        DIV_8 = 259200,
        DIV_9 = 230400,
        DIV_10 = 207360,
        DIV_11 = 188509,
        DIV_12 = 172800,
        DIV_13 = 159507,
        DIV_14 = 148114,
        DIV_15 = 138240,
        DIV_16 = 129600,
        DIV_17 = 121976,
        DIV_18 = 115200, // nops' default for /slow
    }

    public static bool IsValidPSXBaud(UInt32 baud)
    {

        // Time for newer .NET?
        UInt32[] bauds = (UInt32[])Enum.GetValues(typeof(ValidPSXBauds));
        for (int i = 0; i < bauds.Length; i++)
        {
            if (baud == (UInt32)bauds[i]) return true;
        }

        return false;

    }

    public static string GetValidPSXBaudsString()
    {

        string returnString = "";

        UInt32[] bauds = (UInt32[])Enum.GetValues(typeof(ValidPSXBauds));
        for (int i = 0; i < bauds.Length; i++)
        {
            UInt32 baud = (UInt32)bauds[i];
            returnString += $"- {baud}\n";
        }

        return returnString;
    }


}

public class BaudAttribute : System.Attribute
{

    public UInt32 pcBaud { get; set; }
    public UInt32 psxBaud { get; set; }
    // LE respresentation of the bytes for e.g. "FAST" 
    public UInt32 fourCC { get; set; }
    public bool isFTDI { get; set; }

    public BaudAttribute(UInt32 inPSXBaud, UInt32 inPCBaud, UInt32 inFourCC, bool inFTDI)
    {
        pcBaud = inPSXBaud;
        psxBaud = inPCBaud;
        fourCC = inFourCC;
        isFTDI = inFTDI;
    }

}

// Builtins, for default 115200 and custom baud rates
public enum SIOBaud : UInt32
{
    [Baud(115200, 115200, 0x574F4C53, false)]
    DEFAULT,

    [Baud(414720, 414720, 0x4944454D, false)]
    MEDI,

    [Baud(518400, 510000, 0x54534146, false)]
    FAST,

    // Dummy speed values using dan's FTDI mod for Power Replay carts
    [Baud(1000000, 1000000, 0x0000000, true)]
    FTDI,
}

// To grab the PC baud, PSX baud and FourCC from the builtin sio bauds
public static class SIOBaudExtensions
{

    public static UInt32 PSXSpeed(this SIOBaud inBaud)
    {

        object[] attribs = inBaud.GetType().GetField(inBaud.ToString()).GetCustomAttributes(true);
        for (int i = 0; i < attribs.Length; i++)
        {
            if (attribs[i] is BaudAttribute baudAttr)
            {
                return baudAttr.pcBaud;
            }

        }
        return 0;

    }

    public static UInt32 PCSpeed(this SIOBaud inBaud)
    {

        object[] attribs = inBaud.GetType().GetField(inBaud.ToString()).GetCustomAttributes(true);
        for (int i = 0; i < attribs.Length; i++)
        {
            if (attribs[i] is BaudAttribute baudAttr)
            {
                return baudAttr.psxBaud;
            }

        }
        return 0;

    }

    // The actual 4 byte sequence to send to Unirom, e.g. "FAST" or "SLOW"
    // Respresented as a LE Uint, so "SLOW" is 0x574F4C53 for example
    public static UInt32 FourCC(this SIOBaud inBaud)
    {

        object[] attribs = inBaud.GetType().GetField(inBaud.ToString()).GetCustomAttributes(true);
        for (int i = 0; i < attribs.Length; i++)
        {
            if (attribs[i] is BaudAttribute baudAttr)
            {
                return baudAttr.fourCC;
            }

        }
        return 0;

    }

}
