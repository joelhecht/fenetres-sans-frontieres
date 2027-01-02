# Fenêtres sans frontières

*Read this in other languages: [English](README.md), [French](README.fr.md).*

*Translated from French with AI assistance. The French version is the reference; corrections are welcome.*

![Two computers, a single workspace: a window slides from one computer's screen to the other's](principe_en.gif)

## Background

First of all, I would like to express my sincere thanks to Truong Do, who unknowingly started this project.  
Because it all began with... **Mouse Without Borders** (https://www.microsoft.com/en-us/download/details.aspx?id=35460).

I have two computers, a desktop and a Surface tablet, which I sometimes use together. Mouse Without Borders had freed me from having to switch mouse and keyboard to go from one computer to the other. One problem remained, though: to see the Surface's display, I had to turn to the side, and with a three-monitor desktop, the side is a long way off.  
So I thought: since we can share the mouse and keyboard, why not the windows? And here it is: Fenêtres sans frontières, which is French for "windows without borders".

## Features

Fenêtres sans frontières lets two computers share:
- the mouse
- the keyboard
- the clipboard: text, images and files
- windows: they can be dragged from one computer's screen to the other computer's screen
- drag and drop between the computers

## Requirements

Tested with Windows 11, 64-bit.

## Installation

The installer can be downloaded here: [installer_fenetres_sans_frontieres.exe](https://github.com/joelhecht/fenetres-sans-frontieres/releases/latest/download/installer_fenetres_sans_frontieres.exe).  
Download it and run it.  
The installer does not have a signature recognized by Windows, so a "Windows protected your PC" warning will probably appear when you start it.  
To continue the installation, click "More info", then "Run anyway".  
Since the program is installed in `Program Files`, Windows will then ask for confirmation, showing "Publisher: Unknown".

The installation steps are:
- copying the program to Program Files
- installing the display driver, if it is not already present. This requires Administrator rights.
- starting the service
- launching the icon in the notification area

## Settings

Settings are changed either from the icon in the notification area or, for advanced users, with the command-line executable.  
The relative layout of the screens is chosen on the Layout page of the dashboard or in the Windows settings.  

### Permission to share

Before anything can be shared, the two computers must recognize and allow each other.  
This process starts automatically as soon as two computers connect to each other and no permission to share has been given yet.  
To give permission, you look at the number shown on the main screen of each computer and confirm that it is the same.

Permissions are remembered and only need to be given once between the same two computers.
A permission can be removed at any time; it will then of course have to be given again if the two computers want to share again.

### Translations

The software is translated into several languages.  
If a translation has not been reviewed, this is stated at the top of the language file, which can be obtained from the Options page of the dashboard.  

## Technical aspects

### Development

The project is written in C, with code and comments in French.
It was developed with AI assistance.

### Communication between the computers

Only the local network is used; no Internet connection is needed, except for updates from the official site.  
Computers on which the software is installed use the network in four ways:
- they announce themselves over UDP on port 47811 once per second. This announcement states which port can be used to communicate with the computer: a free port chosen between 47811 and 47831 or, if none is free, a port given by the operating system.
- they listen for announcements from other computers, so that they can offer the user to connect to them
- they try to connect to a computer that is present, already remembered and allowed
- they accept connection requests received on the announced communication port

Accepted connections are always encrypted.
A handshake is performed to create the session key used for encryption: prior commitment by the responder, exchange of public keys, three crossed Diffie-Hellman exchanges between identity keys and ephemeral keys, crossed confirmations.

Sharing then requires the user's explicit permission.  
If no permission has been remembered yet, a pairing phase starts automatically.
Both computers then display the same 6-digit code, derived from the entire handshake.
The user must confirm on each computer that the code is identical before continuing.  
This confirmation counts as permission: the identity keys are remembered and the computers know they are allowed to share; pairing will not be needed for later connections.  

As soon as a connection is accepted, the UDP announcements stop and other connections are no longer accepted. Both resume only when the connection is closed.  
After an accidental network interruption, the software keeps trying to reconnect to the lost computer, on its various IP addresses, until it comes back. During this time, other connection requests are refused. After 30 seconds, windows left on the virtual screens are brought back to the main screen.

### Sharing

The mouse, keyboard and windows are shared between the computers, with drag and drop.

Each computer creates one or more virtual screens that represent the real screen or screens of the other computer.
The mouse and windows can therefore move onto them without any particular constraints.  
On each real screen, mirror windows are created. They represent the other computer's real windows when these are on its virtual screens.  

Mouse and keyboard events are captured and sent to the other computer when they target a mirror window, so that the user's actions are replayed in the right context.

![A window from B slides onto a virtual screen: A shows its image in a mirror, and sends clicks back to B](principe_en.gif)

Note: keyboard events are replayed according to the position of the keys on the keyboard layout, not the character typed. If the two computers have different keyboard settings, the characters may not be the expected ones: the "A" key of a French keyboard, sent to the mirror window of a computer set to an English keyboard, will produce a "q".

### Building the project from source

#### Required tools

To build the programs:
- Visual Studio, with "Desktop development with C++"
- CMake 3.20 or later

To create the installation package:
- PowerShell 7
- Inno Setup 7, which must be in `C:\Program Files\Inno Setup 7`

#### Building

After getting the sources from GitHub, go to the directory that contains them and run the following commands:

```
cmake -S . -B construction
cmake --build construction --config Release --target partage icone_partage
```

The resulting programs are in `construction\Release`.

#### Tests

The tests use the Debug build of the project; run them with the following commands:

```
cmake --build construction --config Debug
ctest --test-dir construction -C Debug -j 6
```

They take a few minutes, on a single computer.

#### Creating the installation package

```
pwsh -File outils\paquet\construire.ps1
```
The resulting package is `construction\paquet\installer_fenetres_sans_frontieres.exe`.

## Third-party components

The installer and uninstaller are created with **Inno Setup**, unmodified, and contain its runtime program:

* **Tool:** Inno Setup — **Version 7.1.1**
  * **Authors:** Jordan Russell, Martijn Laan
  * **Official site:** [https://jrsoftware.org](https://jrsoftware.org)
  * **License:** *Inno Setup License*, which allows any use, including commercial use, and redistribution.

The installer installs the **SudoVDA** virtual display driver, written by SudoMaker.
The driver is the author's binary, unmodified.

* **Driver:** SudoVDA (Virtual Display Driver) — **Version 1.10.9.289**
  * **Author:** [SudoMaker](https://github.com/SudoMaker)
  * **Official repository:** [https://github.com/SudoMaker/SudoVDA](https://github.com/SudoMaker/SudoVDA)
  * **Compatibility:** Windows 10 and Windows 11 (HDR mode requires Windows 11 24H2 or later).
  * **License:** Distributed under the **MIT / CC0 (Public Domain)** license by SudoMaker (based on the *Microsoft Indirect Display Driver Sample*, under the MIT license).
  * **Sources:** public backup copy, [https://github.com/joelhecht/SudoVDA](https://github.com/joelhecht/SudoVDA).
  * **Signature:** the DLL keeps its author's signature, whose certificate is not recognized by any authority. Rather than
    asking the user to approve it, the `sudovda.cat` catalog, which contains the fingerprints of the driver files,
    carries a certificate specific to this project, "Signature locale du pilote SudoVDA".
    The installation approves it for a few seconds, while the driver is being installed, then removes it from Windows.
    This signature does not imply that the driver is the work of this project.

It also includes, unmodified, the **nefcon** utility (`nefconc.exe`), which installs and uninstalls the driver:

* **Utility:** nefcon (Nefarius' Device Console Utility) — **Version 1.12.0**
  * **Author:** Nefarius Software Solutions e.U.
  * **Official repository:** [https://github.com/nefarius/nefcon](https://github.com/nefarius/nefcon)
  * **License:** Distributed under the **MIT** license.

Finally, the project's programs include two libraries, compiled from their sources (`externe/` directory):

* **LZ4** — **Version 1.10.0** — compression of transmitted images.
  * **Author:** Yann Collet
  * **Official repository:** [https://github.com/lz4/lz4](https://github.com/lz4/lz4)
  * **License:** **BSD 2-Clause**.
* **Monocypher** — **Version 4.0.3** — encryption and authentication of exchanges between computers.
  * **Authors:** Loup Vaillant, Michael Savage, Fabio Scotoni
  * **Official site:** [https://monocypher.org](https://monocypher.org)
  * **License:** either **BSD 2-Clause** or **CC0 (public domain)**, at your choice.

See the [THIRD-PARTY-NOTICES.txt](./THIRD-PARTY-NOTICES.txt) file for the full legal notices.

## Acknowledgments

Once again, thank you to **Truong Do** for "Mouse Without Borders", which both helped and greatly inspired me.  
Thank you to all free software contributors, and in particular to those whose work helped move this project forward; they are listed in [Third-party components](#third-party-components).  

Special thanks to **Gribby**, for the original drawing representing the "Fenêtres sans frontières" icon.

## License

This project is distributed under the MIT license. See the [LICENSE](LICENSE) file for more information.

This project is not affiliated with or endorsed by Microsoft.
