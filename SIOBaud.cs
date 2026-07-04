// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

using System;

public static class PSXBauds
{
    const UInt32 baseBaud = 2073600;
    // max # integer divisions of the base baud;
    // arbitrary, but this gets us at least 28.8k
    const UInt32 maxDivisor = 74;

    public static bool IsValidPSXBaud(UInt32 baud)
    {

        for (UInt32 i = 1; i < maxDivisor; i++)
        {
            UInt32 div = baseBaud / i;
            if (div == baud) { return true; }
        }

        return false;

    }

    public static string GetBaudsErrorString()
    {

        string errString = $"Invalid PSX baud rate. It should be an integer division of 2073600:\nE.g.:\n\n";

        // Clamp it at 20 lines
        for (UInt32 i = 1; i < 20; i++)
        {
            UInt32 baud = (baseBaud / i);
            errString += $"> DIV {i} = {baud}";

            if (baud == SIOBaud.FAST.PSXSpeed()) errString += " (nops' default for /FAST)\n";
            else if (baud == SIOBaud.MEDI.PSXSpeed()) errString += " (nops' default for /MEDI)\n";
            else if (baud == SIOBaud.DEFAULT.PSXSpeed()) errString += " (nops' default for /SLOW)\n";
            else errString += "\n";

        }

        return errString;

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
