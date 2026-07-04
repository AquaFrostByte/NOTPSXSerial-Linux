// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

//
// Base class for e.g. Serial and TCP targets
//
// "Target" to distinguish between e.g. a remote TCP target and a local listen server for TCP<->UART bridge
//

using System;
using System.IO.Ports;

// All configs for all port types.
public class PortConfig
{
    // Regular serial stuff
    public Parity parity = Parity.None;
    public int dataBits = 8;
    public StopBits stopBits = StopBits.One;
    public int readTimeout = 500;
    public int writeTimeout = 500;

    // SharkLink and Yaroze compat
    public Handshake handshake = Handshake.None;
    public bool dtrEnable = true;
    public bool rtsEnable = true;

    // USB Mod
    public bool skipAcks = false;

    // TCP stuff
    public bool isTCP = false;
    public string tcpTargetDevice = "";
    public UInt32 tcpTargetPort = 0;
}

abstract public class TargetDataPort
{

    public PortConfig config;

    public TargetDataPort(PortConfig inConfig) { config = inConfig; }

    abstract public int BytesToRead { get; }
    abstract public int BytesToWrite { get; }

    abstract public int ReadTimeout { get; set; }
    abstract public int WriteTimeout { get; set; }

    abstract public void Open();
    abstract public void Close();
    abstract public int ReadByte();
    abstract public int ReadChar();
    abstract public void Write(string text);
    abstract public void Write(char[] buffer, int offset, int count);
    abstract public void Write(byte[] buffer, int offset, int count);
}