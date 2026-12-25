<div align="center">

<a href="https://wildos.io">
  <img alt="Wild OS. A free operating system for your PC and your phone. Files and the Start menu on the desktop." src="docs/assets/banner.webp" width="100%">
</a>

### A free, private Linux desktop laid out like Windows, with real Windows apps when you need them.

**[Website](https://wildos.io)** · **[Watch the film](https://www.youtube.com/watch?v=rSHQM93AHvI)** · **[Features](https://wildos.io/features/)** · **[Windows mode](https://wildos.io/windows-mode/)** · **[Benchmarks](https://wildos.io/benchmarks/)** · **[Help](https://help.wildos.io/)** · **[Discord](https://discord.gg/N58PBYKJDv)** · **[Download](https://wildos.io/download/)**

[![Release](https://img.shields.io/github/v/release/wildorigins/wildos?include_prereleases&label=release&style=flat-square)](https://github.com/wildorigins/wildos/releases)
[![Licence](https://img.shields.io/badge/licence-GPL--3.0--or--later-3a56c4?style=flat-square)](LICENSE)
[![Debian 14 (forky)](https://img.shields.io/badge/base-Debian%2014%20(testing)-a80030?style=flat-square)](https://www.debian.org)
[![KDE Plasma](https://img.shields.io/badge/engine-KDE%20Plasma%206-5a72c8?style=flat-square)](https://kde.org/plasma-desktop/)

<a href="https://www.youtube.com/watch?v=rSHQM93AHvI">
  <img alt="Watch the Wild OS film on YouTube, 46 seconds" src="docs/assets/film.webp" width="100%">
</a>

</div>

> [!IMPORTANT]
> Wild OS is young and moving fast. [Download the latest release](https://wildos.io/download/), and back up anything that matters before you install.

## Two ways to use it

Most people need the first. The second is there for the day you can't avoid a Windows program.

| | Use it as it comes | Add Windows mode |
| --- | --- | --- |
| **Who it's for** | You browse, write, email and watch things | You need Microsoft 365, Adobe or a program that only exists for Windows |
| **What you get** | Our own apps for documents, mail, files and media already installed, and more in the Store | Real Windows programs in normal windows, next to everything else |
| **What it costs** | Nothing | Nothing from us. You need your own Windows 11 Pro licence, as you would on any PC |
| **The catch** | Files from Word and Excel open in Write and Tables, and complex layouts can shift | It wants 16 GB of memory to feel comfortable, and games with kernel anti-cheat won't run |

## What it does

### If you can use Windows, you can use this

<img src="docs/assets/scenes/desktop.webp" alt="Files and quick settings in a light theme" width="100%">

Start menu in the corner, taskbar along the bottom, windows that snap to the side, and [the shortcuts you already know](https://help.wildos.io/using/windows-and-snapping/).

- The taskbar comes in three sizes and sits at the bottom, left or right.
- [Six themes](https://help.wildos.io/using/appearance/), light and dark, with your own accent and folder colours.
- The apps come in 43 languages, with a screen reader, on-screen keyboard and high contrast.

### Windows programs in their own windows

<img src="docs/assets/scenes/windows-mode.webp" alt="Windows mode in Settings, with its status panel showing Word and Excel open" width="100%">

[Windows mode](https://wildos.io/windows-mode/) runs a real copy of Windows 11 Pro out of sight. Each program gets its own window, its own taskbar icon and its place in Alt+Tab. Wild OS does not use Wine.

- It [pauses a minute after you close the last program](https://help.wildos.io/windows-mode/everyday-use/) and uses no processor time while paused.
- Windows only sees the folders and drives you share, and only goes online if you let it.
- Windows apps can print, use your camera and microphone, take a USB device that only has Windows drivers, and get [real graphics hardware](https://help.wildos.io/windows-mode/graphics/): a slice of Intel's built-in graphics, or a whole spare graphics card.

### Opens Word, Excel and PowerPoint files

<img src="docs/assets/scenes/office.webp" alt="Tables, Write and Slides" width="100%">

Write, Tables and Slides come installed, and open and save Office files. [Mail and Calendar, Files, PDF, Capture, Notes, Music, Videos, Voice, Archive, Backup and Remote](https://wildos.io/apps/) are there from the start too, with Brave and KeePassXC.

### No account, no tracking

<img src="docs/assets/scenes/privacy.webp" alt="Protect this PC in Settings, with the panel that shows what is using the microphone" width="100%">

There is nothing to sign in to, and [no usage data or advertising ID](https://help.wildos.io/security/privacy/). That page lists everything Wild OS does connect to.

- [The disk is encrypted at install](https://help.wildos.io/security/how-wild-os-protects-you/), the firewall turns away incoming connections, new USB devices wait for your OK and updates are signed.
- Protect this PC ties the disk to the chip in your PC, or to a YubiKey and a PIN. Sign in with a fingerprint.
- A light on the taskbar shows when the microphone or camera is in use, and by which app.

### Updates you can undo

<img src="docs/assets/scenes/updates.webp" alt="The recovery screen offering the version that worked" width="100%">

[A restore point is made before every update](https://help.wildos.io/troubleshooting/restore-points/). If Wild OS fails to start twice, the recovery screen offers the last version that worked, without touching your files. Updates go to a [Beta channel](https://help.wildos.io/updates/stable-and-beta/) first.

### Plays your Steam games

<img src="docs/assets/scenes/gaming.webp" alt="The Gaming page in Settings beside a Steam library, in the Overclock theme" width="100%">

[Steam, Proton and the graphics driver](https://wildos.io/gaming/) are set up from one page in Settings. Windows games run through Proton, with mods, HDR and games kept on a Windows drive.

- Choose Debian's tested NVIDIA driver or NVIDIA's latest.
- Settings checks the PC and gets it ready for games that use Easy Anti-Cheat.
- While a game runs, the processor goes to full speed and pop-ups stay out of the way.

### Widgets and docked windows

<img src="docs/assets/scenes/widgets.webp" alt="Widgets down both edges of the desktop, and two windows docked as tabs beside a group" width="100%">

Put a clock, weather, calendar, notifications and live readings for the processor, memory and temperatures along any edge of the screen. Dock several windows into one space as tabs, or as a group you step into and back out of.

### Ganger and Cooler

<img src="docs/assets/scenes/ganger-cooler.webp" alt="The Ganger board and Cooler's screen page" width="100%">

Two of our own, in the Store, each with its own repository. [Ganger](https://github.com/wildorigins/ganger) runs AI coding agents on your projects and holds every change until you have looked at it. [Cooler](https://github.com/wildorigins/cooler) puts faces, readings and your own pictures on an NZXT Kraken screen.

### There is a phone version too

<img src="docs/assets/scenes/mobile.webp" alt="Three Wild OS Mobile screens: the pulldown, Zignal and privacy settings" width="100%">

[Wild OS Mobile](https://wildos.io/mobile/) is a Linux phone system with its own apps. It works on the OnePlus 6, OnePlus 6T and Pixel 6, and installs from a browser. Phone link, which is experimental, pairs the phone with a Wild OS PC without a cable and shows its battery, newest text and missed calls in a widget.

## How fast it is

Six systems were installed fresh on one virtual machine and run through the same Phoronix Test Suite tests, three times each, on 15 and 16 November 2026.

| | Wild OS | Ubuntu | CachyOS | Linux Mint | Zorin OS | Windows 11 |
| --- | :---: | :---: | :---: | :---: | :---: | :---: |
| **Overall speed**, out of 100 | 92 | 92 | 90 | 89 | 88 | |
| **Start-up to desktop**, seconds | 4.8 | 5.3 | 8.5 | 4.8 | 5.9 | 5.3 |

Wild OS is slow at one thing. SQLite takes more than twice as long as on Ubuntu, because Wild OS checks every file it writes so that updates can be undone. Every result is on the [benchmarks page](https://wildos.io/benchmarks/), and the scripts and raw numbers are in [benchmarks/](benchmarks).

## How it compares

Checked in November 2026. If something here is out of date, [open an issue](https://github.com/wildorigins/wildos/issues) and we'll fix it.

| | Wild OS | Zorin OS 18 | CachyOS | Winux |
| --- | --- | --- | --- | --- |
| **Built on** | Debian 14 (testing / forky) | Ubuntu 24.04 | Arch, rolling | Ubuntu 24.04 |
| **Windows programs** | Real Windows 11 in a hidden virtual machine, set up for you | Wine | WinBoat, offered in the Welcome app | WinBoat, preinstalled |
| **Price** | Free | Free, or Pro at $47.99 | Free | Free, or PowerTools at $19.99 |
| **Made for** | People leaving Windows | People leaving Windows or macOS | Performance and gaming | People who want the Windows look |

## How it's built

Wild OS has three parts.

| Part | What it does |
| --- | --- |
| **Hardened base** | Debian 14 (testing / forky) with Kicksecure's security packages (from Kicksecure's trixie suite until Kicksecure publishes forky): kernel and sysctl hardening, AppArmor, USB device control and RAM wiped on shutdown. Full-disk encryption is on by default at install, and updates are signed. |
| **The Wild desktop** | KDE Plasma 6 underneath, with the screens you use redesigned: Start, the taskbar, Settings, Files, the Store, edge widgets, the installer, first start and the system dialogs. |
| **Windows mode** | A copy of Windows 11 Pro running out of sight, with each Windows program shown as its own window on your desktop. |

On top sit our own apps: Write, Tables, Slides, Mail and Calendar, PDF, Capture, Notes, [Remote](https://github.com/wildorigins/remote), Music, Videos, Voice, Backup and Archive. [Ganger](https://github.com/wildorigins/ganger) and [Cooler](https://github.com/wildorigins/cooler) are in the Store and have their own repositories.

### Who makes it

One person makes Wild OS, with AI assistance. Claude Code, Anthropic's AI coding tool, writes much of the code. That person designs the screens, decides what gets built and what ships, and tests it. Translations into other languages are made with AI too, and corrected when someone who speaks the language reports a mistake.

### What comes from other projects

Most of what runs on a Wild OS PC is other people's work. Wild OS installs it from their repositories, or rebuilds the Debian package with a small patch kept in [build/patches](build/patches).

- **[Debian 14 (testing / forky)](https://www.debian.org)**: the base system, Linux kernel, Mesa, FreeRDP, Rust, and most packages.
- **[Kicksecure](https://www.kicksecure.com)**: the security hardening packages. One of them, security-misc, is rebuilt with a fix to its emergency shutdown helper.
- **[KDE Plasma 6](https://kde.org/plasma-desktop/)**: KWin, the desktop shell and KDE's frameworks, under Wild OS's own Start, taskbar, Settings and Files.
- **[LibreOffice](https://www.libreoffice.org)**: the engine under Write, Tables and Slides, patched for their look.
- **[Calamares](https://calamares.io)**: the installer.
- **[Evolution Data Server](https://gitlab.gnome.org/GNOME/evolution-data-server)**: accounts, mail and calendars for Mail.
- **[whisper.cpp](https://github.com/ggml-org/whisper.cpp)**: the transcripts in Voice, worked out on your PC.
- **[FreeRDP](https://www.freerdp.com)**: remote desktop in Remote, and the client that shows each Windows program in its own window.
- **[QEMU](https://www.qemu.org) and [libvirt](https://libvirt.org)**: the virtual machine Windows mode runs in.
- **[restic](https://restic.net)**: the encrypted backups in Backup.
- **[Flatpak](https://flatpak.org)** and **[Flathub](https://flathub.org/en)**: apps in the Store beside Debian's.

### How changes get made

1. Each screen is drawn on a design board first, and the code is built to match it.
2. Changes are made on a branch and merged into main. Each commit's subject becomes a line in the update notes in **Settings > Updates**.
3. Changes to start-up, disk encryption, the installer and Windows mode are tried in virtual machines first. Small fixes often go out without that and are checked on real PCs afterwards.
4. Updates go to the [Beta channel](https://help.wildos.io/updates/stable-and-beta/) first and reach Stable later, usually once a day.
5. Wild OS makes a [restore point](https://help.wildos.io/troubleshooting/restore-points/) before every update, so one that breaks something can be undone from the start-up menu.
6. Each release ISO is installed fresh in a virtual machine, with disk encryption on, before it goes out.

### What it has been tested on

- The developer's own Dell XPS 13 9310 laptop, with Intel graphics and a Goodix fingerprint reader.
- The developer's desktop PC, with an NVIDIA GeForce RTX 3090. Wild OS is now developed on it.
- QEMU virtual machines, for installs, encrypted start-up, release ISOs and Windows mode.
- Testers' PCs, reported in [GitHub issues](https://github.com/wildorigins/wildos/issues?q=is%3Aissue): Lenovo ThinkPad T460s, T14 Gen 1, T14 Gen 6 and X1 Carbon 7th gen, ASUS X510UQR and S510UQ (GeForce 940MX), HP 15s (Ryzen 3 5300U), HP EliteDesk 705 G5, LG Gram 2022, a Dell 7320, a 2012 MacBook Pro and a desktop with an AMD Radeon card. Most of those reports were problems. The issues show which are fixed and which are still open.

That is a small range of hardware. If Wild OS runs, or doesn't, on yours, [open an issue](https://github.com/wildorigins/wildos/issues) and say which model it is.

## More screens

Most of these come from the design boards each screen is built to. Remote's are screenshots of the current build.

<details>
<summary><b>Show all screens</b></summary>
<br>

<table>
  <tr>
    <td width="50%"><img src="docs/assets/screens/mail.webp" alt="Mail: Gmail, iCloud and other accounts in one inbox"><br><sub><b>Mail.</b> Gmail, iCloud and other accounts in one inbox.</sub></td>
    <td width="50%"><img src="docs/assets/screens/calendar.webp" alt="Calendar: Week view"><br><sub><b>Calendar.</b> Week view.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/write.webp" alt="Write: Opens and saves Word files"><br><sub><b>Write.</b> Opens and saves Word files.</sub></td>
    <td width="50%"><img src="docs/assets/screens/tables.webp" alt="Tables: Opens and saves Excel files"><br><sub><b>Tables.</b> Opens and saves Excel files.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/slides.webp" alt="Slides: Opens and saves PowerPoint files"><br><sub><b>Slides.</b> Opens and saves PowerPoint files.</sub></td>
    <td width="50%"><img src="docs/assets/screens/pdf.webp" alt="PDF: Read, sign and fill in"><br><sub><b>PDF.</b> Read, sign and fill in.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/notes.webp" alt="Notes"><br><sub><b>Notes.</b></sub></td>
    <td width="50%"><img src="docs/assets/screens/music.webp" alt="Music"><br><sub><b>Music.</b></sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/capture.webp" alt="Capture: Screenshots and screen recordings"><br><sub><b>Capture.</b> Screenshots and screen recordings.</sub></td>
    <td width="50%"><img src="docs/assets/screens/voice.webp" alt="Voice: Recordings with a transcript worked out on your PC"><br><sub><b>Voice.</b> Recordings with a transcript worked out on your PC.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/backup.webp" alt="Backup: Daily, encrypted, to a drive you plug in"><br><sub><b>Backup.</b> Daily, encrypted, to a drive you plug in.</sub></td>
    <td width="50%"><img src="docs/assets/screens/store.webp" alt="The Store"><br><sub><b>The Store.</b></sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/start.webp" alt="Start"><br><sub><b>Start.</b></sub></td>
    <td width="50%"><img src="docs/assets/screens/start-light.webp" alt="Start in a light theme"><br><sub><b>Start in a light theme.</b></sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/settings.webp" alt="Settings"><br><sub><b>Settings.</b></sub></td>
    <td width="50%"><img src="docs/assets/screens/themes.webp" alt="Themes"><br><sub><b>Themes.</b></sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/taskmanager.webp" alt="Task Manager"><br><sub><b>Task Manager.</b></sub></td>
    <td width="50%"><img src="docs/assets/screens/alttab.webp" alt="Alt+Tab"><br><sub><b>Alt+Tab.</b></sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/docked.webp" alt="Docked windows: Tabs and groups in one space"><br><sub><b>Docked windows.</b> Tabs and groups in one space.</sub></td>
    <td width="50%"><img src="docs/assets/screens/widgets.webp" alt="Edge widgets: With the Phone widget bottom right"><br><sub><b>Edge widgets.</b> With the Phone widget bottom right.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/protect.webp" alt="Protect this PC: Open the disk with the TPM or a YubiKey and a PIN"><br><sub><b>Protect this PC.</b> Open the disk with the TPM or a YubiKey and a PIN.</sub></td>
    <td width="50%"><img src="docs/assets/screens/fingerprint.webp" alt="Fingerprint sign-in"><br><sub><b>Fingerprint sign-in.</b></sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/firewall.webp" alt="Firewall"><br><sub><b>Firewall.</b></sub></td>
    <td width="50%"><img src="docs/assets/screens/accessibility.webp" alt="Accessibility"><br><sub><b>Accessibility.</b></sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/anticheat.webp" alt="Anti-cheat check: Gets the PC ready for Easy Anti-Cheat games"><br><sub><b>Anti-cheat check.</b> Gets the PC ready for Easy Anti-Cheat games.</sub></td>
    <td width="50%"><img src="docs/assets/screens/cooler.webp" alt="Cooler: Faces for an NZXT Kraken screen"><br><sub><b>Cooler.</b> Faces for an NZXT Kraken screen.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/ganger.webp" alt="Ganger: The board"><br><sub><b>Ganger.</b> The board.</sub></td>
    <td width="50%"><img src="docs/assets/screens/ganger-job.webp" alt="Ganger: A job with its preview"><br><sub><b>Ganger.</b> A job with its preview.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/winmode-check.webp" alt="Windows mode: The check before setup"><br><sub><b>Windows mode.</b> The check before setup.</sub></td>
    <td width="50%"><img src="docs/assets/screens/winmode-setup.webp" alt="Windows mode: Setup"><br><sub><b>Windows mode.</b> Setup.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/winapp.webp" alt="Windows mode: Installing a Windows program"><br><sub><b>Windows mode.</b> Installing a Windows program.</sub></td>
    <td width="50%"><img src="docs/assets/screens/recovery.webp" alt="Recovery: Start the version that worked"><br><sub><b>Recovery.</b> Start the version that worked.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/installer.webp" alt="The installer"><br><sub><b>The installer.</b></sub></td>
    <td width="50%"><img src="docs/assets/screens/installer-encryption.webp" alt="The installer: Encryption step"><br><sub><b>The installer.</b> Encryption step.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/welcome.webp" alt="First start"><br><sub><b>First start.</b></sub></td>
    <td></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/remote-terminal.webp" alt="Remote: Tabs, suggestions from your history and saved snippets"><br><sub><b>Remote.</b> Tabs, suggestions from your history and saved snippets.</sub></td>
    <td width="50%"><img src="docs/assets/screens/remote-hosts.webp" alt="Remote: Your servers"><br><sub><b>Remote.</b> Your servers.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/assets/screens/remote-files.webp" alt="Remote: Copying files to a server"><br><sub><b>Remote.</b> Copying files to a server.</sub></td>
    <td width="50%"><img src="docs/assets/screens/remote-session.webp" alt="Remote: Full-screen remote desktop"><br><sub><b>Remote.</b> Full-screen remote desktop.</sub></td>
  </tr>
</table>

</details>

## The little things

Smaller things that work the way people coming from Windows and macOS expect.

- **Taskbar previews.** Hover a taskbar app to see its windows, and hover a preview to peek at it.
- **Snap assist.** Snap one window and Wild OS offers the rest to fill the other side.
- **Quick Look.** Press Space on a file in Files to preview it without opening anything.
- **End task from the taskbar.** Right-click a frozen app to close it for good, no Task Manager needed.
- **Switch between windows of one app** with Super and the key above Tab.
- **Title bar double-click** does what you choose: maximise, minimise or nothing.
- **A clock your way.** Seconds, the long date and battery percentage, each one switch away.
- **Keep awake.** One tile in Quick settings stops the PC sleeping during a download or a talk.
- **Lid and power button** do what you set, on battery and plugged in.
- **Do not disturb on a schedule**, so evenings and weekends stay quiet.

## Windows mode

Windows mode runs a real, licensed copy of Windows 11 Pro in a hidden virtual machine and shows each program as its own window, with its own taskbar icon, in Alt+Tab and snapping like everything else. Wild OS doesn't use Wine.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/windows-mode-flow-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/windows-mode-flow-light.svg">
  <img alt="How Wild OS handles a Windows program: wild-run sends most programs to Windows mode, which shows them as normal windows on your desktop; programs with a Linux version, like Zoom, Slack and Steam, install that from the Store; games with kernel anti-cheat aren't supported, and Wild OS says so." src="docs/assets/windows-mode-flow-light.svg" width="100%">
</picture>

- A minute after you close your last Windows app, Windows mode pauses and uses no processor time. On battery or short of memory it saves itself to disk instead, and you can save it from the taskbar any time.
- Click the Windows mode status in the taskbar to pause, save to disk, restart or shut it down. The same controls are in Settings.
- Shut down with an unsaved document open and Windows is saved as it was, then reopened next time.
- Windows only sees the folders you share: your own folders, any other folder you add, and the drives you plug in if you choose. Saving in Word puts the file straight into your Documents folder.
- Windows has its own private network and can't see your home network.

### Graphics and devices

Each of these is a choice in **Settings > Windows apps > Windows mode**.

| What | How it works |
| --- | --- |
| **A slice of the graphics** (GPU slicing) | Intel's built-in graphics on newer processors can be split into hardware-separated slices (SR-IOV). Windows gets one and Wild OS keeps drawing on the rest. On by default where it's known to be safe; 11th generation Intel (Tiger Lake, Rocket Lake) is left out because its slices aren't kept apart. |
| **A whole graphics card** (GPU passthrough) | On a PC with two graphics devices, a card with no screen plugged in can be handed to Windows through VFIO. Windows uses the maker's driver; Wild OS can't use the card meanwhile. Needs the IOMMU on, the card in its own IOMMU group and 16 GB of memory. |
| **USB devices** | A licence dongle, label printer or scanner with Windows-only drivers is handed to Windows, device by device, and comes back when switched off or when Windows stops. |
| **Printers** | Every printer set up in Wild OS appears in Windows apps' print dialogs. |
| **Camera and microphone** | Reach Windows apps through the connection: ask each time, always or never. |

While Windows holds graphics hardware it can't be saved to disk: it pauses in memory instead and shuts down with the PC. A device that faults is never used for Windows again on that PC. Graphics for Windows is for apps such as 3D, CAD and video tools, not games, which run better through Steam on Wild OS itself. More in the [help centre](https://help.wildos.io/windows-mode/graphics/).

### What you need

> [!NOTE]
> Windows mode needs a **Windows 11 Pro** licence. Most PCs sold with Pro have the key stored in the firmware, and Wild OS finds and uses it. **Windows 11 Home isn't supported yet**, because the feature that shows programs as separate windows is only in Pro. We're working on our own way to support Home.

> [!IMPORTANT]
> Windows mode is made for Wild OS installed on a physical PC, and we only recommend it there. Windows mode is a virtual machine itself, so with Wild OS inside VirtualBox, Hyper-V or VMware, Windows runs as a virtual machine inside another one. Processors only have hardware support for one level of virtualisation, so the two layers pass much of Windows' work between them in software: setup can take hours and Windows apps are very slow, however fast the PC. Setup warns when it finds itself in a virtual machine. Trying the rest of Wild OS in a virtual machine is fine.

Everything else in Wild OS works on any PC, with or without a Windows licence.

### Compatibility

| Software | Status | Notes |
| --- | :---: | --- |
| Microsoft 365 and Office | Works | Word, Excel, PowerPoint, Outlook, OneNote |
| Adobe Creative Cloud | Works | Photoshop, Illustrator, Acrobat. Heavy effects and 3D need graphics for Windows |
| Business and accounts software | Works | Accounts packages, line-of-business and industry tools |
| Everyday Windows programs | Works | Anything that installs from an .exe or .msi |
| Video calls | Works | Zoom and Slack install their Linux versions, and Teams runs as its web app. Windows apps can use the camera and microphone too |
| Printing | Works | Every printer set up in Wild OS |
| Windows games | Partly | Many run through Steam's Proton, without Windows mode |
| Games with Easy Anti-Cheat | Partly | Settings gets the PC ready. The game's maker still has to allow Linux |
| Games with kernel anti-cheat | No | Valorant and a few others refuse Linux and virtual machines |
| USB devices with Windows-only drivers | Works | Dongles, label printers, scanners: hand the device to Windows in Settings |

Tested something? [Open an issue](https://github.com/wildorigins/wildos/issues) so others know.

## System requirements

| | Minimum | Recommended |
| --- | --- | --- |
| Processor | 64-bit Intel or AMD | Any recent Intel Core or AMD Ryzen |
| Memory | 4 GB | 16 GB, especially for Windows mode |
| Storage | 40 GB | 128 GB SSD or more |
| Firmware | UEFI or legacy BIOS | UEFI with Secure Boot |
| Windows mode | Windows 11 Pro licence, virtualisation on, Wild OS installed on the PC itself (not in a virtual machine) | A PC sold with Windows 11 Pro |

## Try it

> [!WARNING]
> Wild OS is still in testing. Try it from the USB stick or in a virtual machine before installing over anything you care about. Windows mode needs Wild OS on the PC itself: in a virtual machine it is very slow.

1. **Download** the ISO from [wildos.io/download/iso](https://wildos.io/download/iso) and its checksums from [wildos.io/download/checksums](https://wildos.io/download/checksums). The checksums are signed with the Wild OS key in [packages/wildos-base/files/apt/wildos-updates-keyring.asc](packages/wildos-base/files/apt/wildos-updates-keyring.asc).
2. **Verify** the download.
   ```sh
   sha256sum -c SHA256SUMS
   ```
3. **Write it to a USB stick** (8 GB or larger) with [balenaEtcher](https://etcher.balena.io), [Rufus](https://rufus.ie) on Windows, or from Linux:
   ```sh
   sudo dd if=wildos-amd64.iso of=/dev/sdX bs=4M status=progress oflag=sync
   ```
4. **Start your PC from the stick.** It boots on UEFI, with Secure Boot on, and on legacy BIOS. Choose **Try Wild OS** to look around without touching your disk, or **Install Wild OS** to begin.

The installer can put Wild OS alongside Windows, so you can choose which to start each time.

## Building from source

You need Docker. On Windows that's Docker Desktop with the WSL 2 backend.

```sh
git clone https://github.com/wildorigins/wildos.git
cd wildos
./build-iso.sh        # Linux or macOS
.\build-iso.ps1       # Windows PowerShell
```

The ISO is written to `out/`. The first build downloads about 3 GB of packages; later builds reuse a cache. Released ISOs and updates are built from this source, so anyone can check what went into them.

## Repository layout

| Path | What's in it |
| --- | --- |
| `build/` | Image build: builder container, package list, chroot hooks, boot menu, patches to upstream packages |
| `packages/` | Wild OS's own Debian packages: base system, desktop and shell, Settings, Files, Store, edge widgets (`wildos-edgewidgets`), Mail and Calendar (`wildos-mail`), Write, Tables and Slides (sharing `wildos-office`), [Remote](https://github.com/wildorigins/remote) (`wildos-remote`), PDF (`wildos-pdf`), Capture (`wildos-capture`), Notes (`wildos-notes`), Music (`wildos-music`), Videos (`wildos-videos`), Archive (`wildos-archive`), Voice (`wildos-voice`), Backup (`wildos-backup`), Report a problem (`wildos-report`), Terminal, Task Manager, Protect this PC (`wildos-protect`), Phone link (`wildos-link`), [Cooler](https://github.com/wildorigins/cooler) (`wildos-cooler`), Games (`wildos-games`), lighting, welcome, installer, recovery and Windows mode (`wildos-winmode`) |
| `benchmarks/` | The benchmark scripts and raw results |
| `branding/` | Logo, glyphs and wallpaper |
| `docs/assets/` | The images on this page |

## Roadmap

- [x] Bootable live ISO and installer, with Secure Boot and encryption by default
- [x] The Wild desktop: Start, taskbar, Settings, Files, Store, welcome, light and dark
- [x] Signed update channel with stable and beta
- [x] Windows mode for PCs with Windows 11 Pro, with pause, save to disk, restart and shut down
- [x] Windows mode devices: printers, camera, microphone, USB devices, any folder or drive, and graphics (a slice of Intel's built-in graphics, or a whole spare card)
- [x] Our own apps: Mail and Calendar, Write, Tables, Slides and [Remote](https://github.com/wildorigins/remote)
- [x] More of our own apps: PDF, Capture, Notes, Music, Videos, Voice, Archive and Backup
- [x] Restore points before updates, and a recovery screen that offers the last working version
- [x] Problem reports you read before you send
- [x] Standard, Strict and Maximum protection levels in Settings
- [x] Protect this PC: open the disk with the TPM or a YubiKey and a PIN, and fingerprint sign-in
- [x] Steam and 32-bit apps when you want them, with game controllers and a performance overlay
- [x] A choice of NVIDIA driver, and a check that gets the PC ready for Easy Anti-Cheat games
- [x] Themes and RGB lighting
- [x] A taskbar in three sizes, at the bottom, left or right
- [x] Widgets along the edges of the screen, and docked windows
- [x] Taskbar previews, snap assist, Quick Look and the rest of the little things
- [x] Windows started ahead of time after you sign in, so the first Windows program opens quickly
- [x] Phone link with Wild OS Mobile (experimental)
- [ ] **Now:** Testing and fixes on real hardware
- [ ] **Later:** Windows 11 Home support and device passthrough

## Contributing

Help is welcome, and so are reports of how Wild OS runs on your hardware.

- Ask questions, suggest ideas and show off your setup in [Discussions](https://github.com/wildorigins/wildos/discussions).
- Report bugs and compatibility results through [Issues](https://github.com/wildorigins/wildos/issues).
- Chat with other Wild OS users, share your setup and talk games on [Discord](https://discord.gg/N58PBYKJDv). Bugs aren't tracked or fixed there, so report them through Issues.
- Found a security problem? Please don't open a public issue. [Report it privately](https://github.com/wildorigins/wildos/security/advisories/new) instead.

## Contributors

**Code and translations:** [stevedat](https://github.com/stevedat)

**Community:** [Coal-public](https://github.com/Coal-public), who runs the Wild OS [Discord](https://discord.gg/N58PBYKJDv)

**Testing and reports:** [tonystorcke](https://github.com/tonystorcke), [stevenabeyta](https://github.com/stevenabeyta), [xela-ai](https://github.com/xela-ai), [deepakeeeeeey](https://github.com/deepakeeeeeey), [lightla](https://github.com/lightla), [gonewild8](https://github.com/gonewild8), [atenttai](https://github.com/atenttai), [falcones2401](https://github.com/falcones2401), [toilinh237](https://github.com/toilinh237), [luciamcardozo-lab](https://github.com/luciamcardozo-lab), [BartB25](https://github.com/BartB25), [PauloSlayer666](https://github.com/PauloSlayer666), [Fabioribeirodahora](https://github.com/Fabioribeirodahora), [jlwallen](https://github.com/jlwallen), [tiagomta](https://github.com/tiagomta), [Coal-public](https://github.com/Coal-public), [Noriju](https://github.com/Noriju), [phongleo1107](https://github.com/phongleo1107), [batmanzz-web](https://github.com/batmanzz-web), [czarneckijanusz23-tech](https://github.com/czarneckijanusz23-tech)

Thank you to them, and to [everyone else who reported a problem](https://github.com/wildorigins/wildos/issues?q=is%3Aissue+is%3Aclosed). If you're listed here and would rather not be, say so in [Discussions](https://github.com/wildorigins/wildos/discussions) and your name comes off.

## Credits

Wild OS stands on the work of [Kicksecure](https://www.kicksecure.com) and the [Whonix](https://www.whonix.org) project, whose security packages it installs from their repository, with one fix to security-misc's emergency shutdown helper. Wild OS is an independent project and is not affiliated with or endorsed by them; Kicksecure is a trademark of its owners. It is built on [Debian](https://www.debian.org), [KDE](https://kde.org), [Calamares](https://calamares.io), [LibreOffice](https://www.libreoffice.org), [QEMU and KVM](https://www.qemu.org), [libvirt](https://libvirt.org), [FreeRDP](https://www.freerdp.com), [Evolution Data Server](https://gitlab.gnome.org/GNOME/evolution-data-server), [whisper.cpp](https://github.com/ggml-org/whisper.cpp) and [restic](https://restic.net). Thank you.

The default wallpaper is a photograph by Quang Nguyen Vinh. Artwork credits and licences are in [branding/CREDITS.md](branding/CREDITS.md).

## Licence

Wild OS's own code is licensed under the [GNU General Public License v3.0 or later](LICENSE). Packages from Debian, Kicksecure and other upstreams keep their own licences.

<sub>A Wild Origins project. Wild OS is not affiliated with Microsoft. Windows mode needs your own Windows licence, and Windows itself isn't included in Wild OS. Windows and Microsoft 365 are trademarks of Microsoft Corporation.</sub>
