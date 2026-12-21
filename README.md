# C64-Tools
Tools for the Commodore 64 on Linux, Windows and macOS: an emulator with debugger, a SID player and a SID tracker, a pixel editor, an assembler, a packer, tools for disk images, transfer programs for real floppy disks and cassettes, and a cartridge builder. They are native versions of the browser tools in the section "C64 Tools" on [wagiminator.github.io](https://wagiminator.github.io/), rewritten from scratch in C++. Every tool comes with its complete source code and is available as Windows installer, portable Windows version, Linux AppImage, Flatpak and macOS app. The tools are lean: no browser engine, a small window toolkit drawn by the graphics card, and no CPU time while nothing changes on the screen. All of them share one clear layout, a light and a dark theme, and work offline.

The tools that run a C64 (emulator, SID player, SID tracker, assembler) use the original Commodore ROMs when they find them and otherwise the free MEGA65 Open ROMs; see the README of the C64 Emulator. The transfer tools work with the adapters of the [C64 Collection](https://github.com/wagiminator/C64-Collection).

# [C64 Emulator](C64_C64Emulator/)
C64 Emulator is a Commodore 64 with 1541 drive, datasette and cartridges. Open or drop a program, disk, tape or cartridge image and it starts by itself. A debugger with a VICE-style monitor, sprite and character set viewers and music tools look inside the running machine.

[![c64emulator_preview.png](C64_C64Emulator/documentation/c64emulator_preview.png)](C64_C64Emulator/)

[▶ Open the browser version](https://wagiminator.github.io/apps/c64-emulator/)

Downloads: [Windows installer](C64_C64Emulator/binaries/C64Emulator-1.0.0-x64-setup.exe) · [Windows portable](C64_C64Emulator/binaries/C64Emulator-1.0.0-x64-portable.zip) · [Linux AppImage](C64_C64Emulator/binaries/C64Emulator-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_C64Emulator/binaries/)

# [SID Player](C64_SIDPlayer/)
SID Player plays C64 music (PSID and RSID files) on an emulated C64 and shows the SID chip at work: a live oscilloscope for every voice, notes, envelopes, filter, registers and a tracker log of every tick.

[![sidplayer_preview.png](C64_SIDPlayer/documentation/sidplayer_preview.png)](C64_SIDPlayer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/sid-player/)

Downloads: [Windows installer](C64_SIDPlayer/binaries/SIDPlayer-1.0.0-x64-setup.exe) · [Windows portable](C64_SIDPlayer/binaries/SIDPlayer-1.0.0-x64-portable.zip) · [Linux AppImage](C64_SIDPlayer/binaries/SIDPlayer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_SIDPlayer/binaries/)

# [SID Tracker](C64_SIDTracker/)
SID Tracker composes music for the SID chip of the C64: notes go into patterns for the three voices, the order list lines the patterns up and instruments shape the sound. The song plays on an emulated C64 and is saved as a SID file, as music for your own C64 programs, as a C64 program to RUN or as WAV.

[![sidtracker_preview.png](C64_SIDTracker/documentation/sidtracker_preview.png)](C64_SIDTracker/)

[▶ Open the browser version](https://wagiminator.github.io/apps/sid-tracker/)

Downloads: [Windows installer](C64_SIDTracker/binaries/SIDTracker-1.0.0-x64-setup.exe) · [Windows portable](C64_SIDTracker/binaries/SIDTracker-1.0.0-x64-portable.zip) · [Linux AppImage](C64_SIDTracker/binaries/SIDTracker-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_SIDTracker/binaries/)

# [C64 Pixel Studio](C64_PixelStudio/)
C64 Pixel Studio draws graphics for the C64: sprites, sprite objects made of several sprites and animation frames, character sets, tiles and game levels built from them, and multicolour bitmaps. Pictures can be converted to C64 graphics. Everything is saved in C64 formats for your programs.

[![pixelstudio_preview.png](C64_PixelStudio/documentation/pixelstudio_preview.png)](C64_PixelStudio/)

[▶ Open the browser version](https://wagiminator.github.io/apps/pixel-studio/)

Downloads: [Windows installer](C64_PixelStudio/binaries/PixelStudio-1.0.0-x64-setup.exe) · [Windows portable](C64_PixelStudio/binaries/PixelStudio-1.0.0-x64-portable.zip) · [Linux AppImage](C64_PixelStudio/binaries/PixelStudio-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_PixelStudio/binaries/)

# [C64 Assembler](C64_C64Assembler/)
C64 Assembler writes machine code for the C64: an editor for 6502 assembly language, an assembler with macros, loops and conditions, and a C64 next to it that runs the program at once. Breakpoints and single steps show what the processor does.

[![c64assembler_preview.png](C64_C64Assembler/documentation/c64assembler_preview.png)](C64_C64Assembler/)

[▶ Open the browser version](https://wagiminator.github.io/apps/c64-assembler/)

Downloads: [Windows installer](C64_C64Assembler/binaries/C64Assembler-1.0.0-x64-setup.exe) · [Windows portable](C64_C64Assembler/binaries/C64Assembler-1.0.0-x64-portable.zip) · [Linux AppImage](C64_C64Assembler/binaries/C64Assembler-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_C64Assembler/binaries/)

# [C64 Packer](C64_C64Packer/)
C64 Packer makes C64 programs smaller. The packed program starts with RUN like before, unpacks itself and starts the original. Exomizer packs smallest, TSCrunch unpacks fastest. Programs can also go on a tape image with a fast loader.

[![c64packer_preview.png](C64_C64Packer/documentation/c64packer_preview.png)](C64_C64Packer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/c64-packer/)

Downloads: [Windows installer](C64_C64Packer/binaries/C64Packer-1.0.0-x64-setup.exe) · [Windows portable](C64_C64Packer/binaries/C64Packer-1.0.0-x64-portable.zip) · [Linux AppImage](C64_C64Packer/binaries/C64Packer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_C64Packer/binaries/)

# [C64 Disk Viewer](C64_D64Viewer/)
C64 Disk Viewer turns a Commodore 64 disk image (.d64) into a picture of the floppy: every ring is a track, every segment a sector and every stripe a bit.

[![d64viewer_preview.png](C64_D64Viewer/documentation/d64viewer_preview.png)](C64_D64Viewer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/d64-viewer/)

Downloads: [Windows installer](C64_D64Viewer/binaries/D64Viewer-1.0.0-x64-setup.exe) · [Windows portable](C64_D64Viewer/binaries/D64Viewer-1.0.0-x64-portable.zip) · [Linux AppImage](C64_D64Viewer/binaries/D64Viewer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_D64Viewer/binaries/)

# [C64 Disk Editor](C64_D64Editor/)
C64 Disk Editor adds and removes files on a Commodore 64 disk image (.d64), arranges the directory, adds separator lines and directory art, and saves the result. Files are placed the way the 1541 does it: next to the directory track, sector by sector with an interleave.

[![d64editor_preview.png](C64_D64Editor/documentation/d64editor_preview.png)](C64_D64Editor/)

[▶ Open the browser version](https://wagiminator.github.io/apps/d64-editor/)

Downloads: [Windows installer](C64_D64Editor/binaries/D64Editor-1.0.0-x64-setup.exe) · [Windows portable](C64_D64Editor/binaries/D64Editor-1.0.0-x64-portable.zip) · [Linux AppImage](C64_D64Editor/binaries/D64Editor-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_D64Editor/binaries/)

# [C64 Disk Transfer](C64_D64Transfer/)
C64 Disk Transfer reads a floppy disk in a 1541 or 1541-II into a D64 image, writes D64 images back to disks, formats disks and shows directories, with the DiskBuddy64, DiskMaster64 or DumpMaster64 adapter of the [C64 Collection](https://github.com/wagiminator/C64-Collection).

[![d64transfer_preview.png](C64_D64Transfer/documentation/d64transfer_preview.png)](C64_D64Transfer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/d64-transfer/)

Downloads: [Windows installer](C64_D64Transfer/binaries/D64Transfer-1.0.0-x64-setup.exe) · [Windows portable](C64_D64Transfer/binaries/D64Transfer-1.0.0-x64-portable.zip) · [Linux AppImage](C64_D64Transfer/binaries/D64Transfer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_D64Transfer/binaries/)

# [C64 Tape Transfer](C64_TapTransfer/)
C64 Tape Transfer reads a cassette from the Datasette into a TAP file, writes TAP files back to tape, shows every pulse and cleans up worn recordings, with the TapeBuddy64, TapeDump64 (read only) or DumpMaster64 adapter of the [C64 Collection](https://github.com/wagiminator/C64-Collection).

[![taptransfer_preview.png](C64_TapTransfer/documentation/taptransfer_preview.png)](C64_TapTransfer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/tap-transfer/)

Downloads: [Windows installer](C64_TapTransfer/binaries/TapTransfer-1.0.0-x64-setup.exe) · [Windows portable](C64_TapTransfer/binaries/TapTransfer-1.0.0-x64-portable.zip) · [Linux AppImage](C64_TapTransfer/binaries/TapTransfer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_TapTransfer/binaries/)

# [C64 Cartridge Builder](C64_CartBuilder/)
C64 Cartridge Builder puts one or more C64 programs on a Magic Desk cartridge, such as the 64k/256k and the 512k cartridge of the [C64 Collection](https://github.com/wagiminator/C64-Collection). Several programs get a selection menu; a single program starts right away. The result is a BIN file for the EPROM and a CRT file for emulators.

[![cartbuilder_preview.png](C64_CartBuilder/documentation/cartbuilder_preview.png)](C64_CartBuilder/)

[▶ Open the browser version](https://wagiminator.github.io/apps/cart-builder/)

Downloads: [Windows installer](C64_CartBuilder/binaries/CartBuilder-1.0.0-x64-setup.exe) · [Windows portable](C64_CartBuilder/binaries/CartBuilder-1.0.0-x64-portable.zip) · [Linux AppImage](C64_CartBuilder/binaries/CartBuilder-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](C64_CartBuilder/binaries/)

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)
Third-party parts keep their own licenses; see the README of each tool.
