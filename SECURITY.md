# Security

*Read this in other languages: [English](SECURITY.md), [French](SECURITY.fr.md).*

*Translated from French with AI assistance. The French version is the reference; corrections are welcome.*

This software sends window images, keystrokes and files from one computer to another, and it runs with administrator rights.
This page explains what protects you, what has been tested, and what you should know before installing it.

## What protects you

### Between computers

* **Sharing never goes through the Internet**: the computers talk to each other directly, over the local network. There is no server and no account to create.
* **No computer gets in without your consent**: on the first connection, both screens show a 6-digit code. The connection is only made if it is approved on both sides. No answer within two minutes means no.
* **An allowed computer is recognized by its key, not by its name**: a device that takes the name of one of your computers is not accepted in its place.
* **Everything after the connection is made is encrypted**: images, keyboard, mouse, clipboard and files. New keys are used for every connection. A message that a third party has altered, repeated or added is rejected, and the connection is closed.
* **You can change your mind**: the "Computers" page lets you pause or forget an allowed computer.

### On your computer

* The key that identifies your computer is encrypted by Windows, in a folder reserved for the system and administrators. If other accounts can modify that folder, the software refuses to use it.
* The firewall rule applies to this program only, and only accepts devices on the local network.
* Files received from another computer are kept in a separate folder, and names that could be used to get out of it are rejected.

### Updates

A new version can come from another computer, or from the official website, on GitHub. It is only installed if:

* the two computers have already allowed each other, when it comes from another computer;
* it carries the project's signature, checked once on receipt and again just before installation;
* it is newer than the installed version;
* you accept it. Only a version that comes from another computer can be installed without asking you, if you have turned on "Install it automatically" on the "Updates" page. This option is off by default.

The software only contacts the official website when you click "Check now", or every week if you have turned on "Check automatically every week". This option is off by default. The software sends nothing about you or your computer; like any website, GitHub sees your Internet address.

## What has been tested

* A fake computer that takes the name of an allowed computer, or that presents its key without actually holding it: rejected.
* Messages that are altered, repeated or sent out of order: rejected.
* Updates that are altered, incorrectly signed or older: rejected. Each protection was also removed in turn, to check that the tests notice.

## What you should know

* **Only allow computers you fully trust.** An allowed computer can use yours as if someone were sitting in front of it: keyboard, mouse, files, programs run as administrator, and even typing the password on the lock screen. If one of the two is compromised, the other is at risk too.
* **No security specialist has reviewed this software.** The encryption itself comes from a recognized library, [Monocypher](https://monocypher.org), but the way the computers recognize each other is specific to this project.
* **Your computer is visible on the local network.** Other devices on the network can read its name, and can tell that it uses this software and which computer it is connected to. What you share is always encrypted.
* **On a public network**, such as in a hotel or a café, nearby devices can still reach the software. They cannot get in without your consent, but they can make a request appear or disrupt the connection. Refuse any request you are not expecting.
* **The clipboard is shared.** What you copy is announced to the other computer, and is sent to it as soon as a program there asks for it, usually when you paste. Copies marked as confidential, as some password managers do, keep that mark on the other computer: they can be pasted there, but the Windows clipboard history does not keep them.
* **The technical log contains personal information**: window titles, program names and file names, but neither the text you type nor the contents of the clipboard. It is kept on your computer for 30 days, can only be read by an administrator, and is not sent to anyone. Read it through before passing it on.
* **During installation, a certificate is trusted for a few seconds**: Windows requires this to install the virtual display driver. It is removed immediately afterwards.

## Reporting a vulnerability

Please **do not describe it in a public issue**: everyone would see it before it is fixed.

On the project's GitHub page, open the **Security** tab, then **Report a vulnerability**: only the author of the project will see your message.
Please state which version you are using, what you did and what you observed.

The project is maintained by one person in their spare time, so no response time is guaranteed. Fixes are only made in the latest version.
