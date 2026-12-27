![CPCESP](.github/CPCESP_logo.png)

This is an emulator of the Amstrad CPC family of 8 bit home microcomputers running on Espressif ESP32 SoC powered boards.

Just connect a VGA monitor or CRT TV (with special VGA-RGB cable needed), a PS/2 keyboard, prepare a SD Card as needed and power via microUSB.

CPCESP is part of [RETROESPMachine](https://retroespmachine.com), as [ESPectrum](https://github.com/EremusOne/ESPectrum) is.

The source code is published here when a version is released. Before opening an issue, please read [About this repository](#about-this-repository).

## Features

- Emulation of CPC 464, 664 and 6128 models, with their ROMs in English, Spanish or French (the 664, in English only), and AMSDOS or ParaDOS 1.2 as disc ROM.
- State of the art Z80 emulation (Authored by [José Luis Sánchez](https://github.com/jsanchezv/z80cpp))
- CRTC types 0 (HD6845S) and 1 (UM6845R) emulation, with a model of the monitor's sync.
- 6 bpp VGA output (384x288, 400x300 and 720x288 at 50 and 60hz, and 720x576 at 50hz) and CRT 15khz output (384x288 and 768x288 at 50hz, via VGA to RGB Scart cable), with composite sync and scanlines options.
- AY-3-8912 sound emulation, in stereo (ABC or ACB) on the boards that have it.
- Two disk drives with DSK and EDSK support (read and write), 3" disks of two faces, blank disks creation and write protection.
- CDT and CSW tapes with fast load, SAVE support, tape blocks browser and real audio loading.
- SNA v1, v2 and v3 snapshots loading and saving, up to 576K.
- Dk'tronics RAM expansions (128K, 320K and 576K) and Dandanator cartridge.
- Complete CPC keyboard emulation mapped to PS/2 keyboard and to the ZX keyboard of the ESPectrum and ESPectrum+ boards.
- Joysticks (DB9 to PS/2 converter) with configurable buttons, and AMX Mouse and SYMBiFACE II emulation through a PS/2 mouse.
- Complete file navigation system with autoindexing, folder and ZIP support and search functions.
- OSD menu in three languages: English, Spanish and French.
- BMP screen capture to SD Card.

## Installing

The easiest method is using our online web flasher with Chrome or Edge: [cpcesp.retroespmachine.com](https://cpcesp.retroespmachine.com)

You can also download the firmware there and flash it to the board with [esptool](https://github.com/espressif/esptool). **If you come from an alpha, beta or rc version, CPCESP needs a clean and complete flash**, which erases the saved settings:

```
esptool --chip esp32 erase-flash
esptool --chip esp32 --baud 921600 write-flash 0x0 CPCESP-1.0.bin
```

On the first boot CPCESP may ask for the board.

## Compiling and installing

This version has been developed using [PlatformIO](https://platformio.org/) in VSCode, with ESP-IDF 4.4.5 (platform `espressif32@5.4`).

- Clone this repo and open it from VSCode/PlatformIO. The components are all in `components/`: there is nothing else to download.
- Execute task: Upload.

The first time, or if you come from an earlier version, execute Erase Flash before Upload.

## How to prepare micro SD Card

The SD card should be formatted in FAT16 / FAT32.

Just that: then put your .sna, .dsk, .cdt, .csw and .zip files whenever you like and create and use folders as you need.

There's also no need to sort files using external utilities: the emulator creates and updates indexes to sort files in folders by itself.

## Video modes supported

Default video mode is VGA 400x300 60hz. To change it, hold down one of these pairs of keys, switch the board on (or press its reset button) and keep them down until the picture appears. The mode is saved.

- 1 + Q -> 384x288 VGA 60hz
- 2 + Q -> 400x300 VGA 60hz
- 3 + Q -> 720x288 VGA 60hz
- 1 + W -> 384x288 VGA 50hz
- 2 + W -> 400x300 VGA 50hz
- 3 + W -> 720x288 VGA 50hz
- 4 + W -> 720x576 VGA 50hz (576p)
- 1 + E or 2 + E -> 384x288 CRT 15khz 50hz
- 3 + E -> 768x288 CRT 15khz 50hz
- 0 + Z -> Factory reset: erases CPCESP's settings

You can check the current video mode in the hardware info (SHIFT + F1).

## PS/2 Keyboard functions

- F1 Main menu
- F2 / F3 File browsers
- F4 Active drive: A / B
- F5 Play/Stop tape
- F6 Snapshot browser
- F7 Quick snapshot
- F8 CPU and tape stats
- F9 Volume down
- F10 Volume up
- F11 Hard reset
- F12 Reset ESP32
- SHIFT + F1 Hardware info
- SHIFT + F2 Real audio-in toggle
- SHIFT + F4 Eject the active drive's disk
- SHIFT + F5 Eject tape
- SHIFT + F7 / F8 Horizontal screen centering in CRT 15K modes
- CTRL + F1 Help
- CTRL + F2 Turbo mode
- CTRL + F4 Turn over the active drive's disk
- CTRL + F5 Tape blocks browser
- CTRL + F7 / F8 Vertical screen centering in CRT 15K modes
- Pause Pause
- ScrollLock Switch "Cursor keys as joy" setting
- PrntScr BMP screen capture (Folder /.cpcesp/bmp at SDCard)

## Supported hardware

- [Lilygo FabGL VGA32](https://www.lilygo.cc/products/fabgl-vga32?_pos=1&_sid=b28e8cac0&_ss=r)
- [ESP32-SBC-FabGL board from Olimex](https://www.olimex.com/Products/Retro-Computers/ESP32-SBC-FabGL/open-source-hardware)
- ESPectrum and ESPectrum+ boards
- RobGo-RG boards (mono and stereo)

## About this repository

This repository holds the source code of CPCESP, published when a version is released. Everything needed to build it is here. Version 1.0 is the first one published. CPCESP is a personal project and its development does not happen here.

- **Bug reports** are welcome in the issues. Please include the CPCESP version, your board, the video mode, the steps to reproduce the problem, and what you expected and what happened. I may fix it later, or not at all, and there may not always be an answer.
- **Suggestions** are welcome in the issues too, but they are not a commitment: they may never be implemented.
- **Code contributions**: I can't accept pull requests, patches or other forms of collaboration. It is only a matter of time: reviewing, testing and maintaining other people's code properly takes more than I can give to the project. I appreciate the interest.
- **Plans**: there is no public roadmap and there are no dates.
- **Modified versions**: the code is under the GNU GPL v3, which allows you to modify and share it as long as you also share your source code. If you do, please use a different name, make it clear that it is not the official version, and take care of its support. See [Licenses](#licenses) for the parts that have their own terms.

## Project links

- [CPCESP website](https://cpcesp.retroespmachine.com)
- [RETROESPMachine](https://retroespmachine.com)
- [Youtube Channel](https://www.youtube.com/@ZXESPectrum)
- [Twitter](https://twitter.com/ZX_ESPectrum)
- [Telegram](https://t.me/ZXESPectrum)

## Support the project

If you like CPCESP, please consider becoming Patreon or making a donation. Your support helps to maintain and improve the project for all users. You can do it at the following links:

- [Patreon](https://www.patreon.com/ESPectrum)
- [Ko-fi](https://ko-fi.com/retroespmachine)
- [Paypal](https://www.paypal.com/donate/?hosted_button_id=43GGRCYDS3K5S)

## Licenses

CPCESP is Copyright (c) 2024-2026 Víctor Iborra [Eremus]. It is free software under the [GNU General Public License v3](LICENSE) or later, except for the parts of others that have their own terms:

- **ESP32video** (`components/ESP32video`), from bitluni's [ESP32Lib](https://github.com/bitluni/ESP32Lib), under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).
- **FabGL** (`components/fabgl`), Copyright (c) 2019-2022 Fabrizio Di Vittorio, with changes by Víctor Iborra, under the GNU GPL v3.
- **Z80 emulation** (`src/Z80_JLS.cpp`, `include/Z80_JLS`), from [z80cpp](https://github.com/jsanchezv/z80cpp) by José Luis Sánchez, with changes by David Crespo and Víctor Iborra, under the GNU GPL v3.
- **AY-3-8912 emulation** (`components/AY_REM`), based on libayemu by Alexander Sashnov and Roman Scherbakov, under the GNU GPL.
- **uPD765 emulation** (`components/UPD765_REM`), Copyright 2017 Juan Carlos González Amestoy, with changes by Víctor Iborra, under the MIT license in those files. The **CRTC and PPI emulation** (`src/CRTC.cpp`, `src/Ports.cpp`) also starts from his code.
- **pwm_audio** and **cmake_utilities** (`components/`), Copyright Espressif Systems, with changes in the first one by Víctor Iborra, under the Apache License 2.0.
- **miniz** (`src/miniz`), by Rich Geldreich and others, under the terms in those files.
- **ROMs** (`include/roms`). They are not under the GPL and belong to their owners. Amstrad CPC firmware, BASIC and AMSDOS: © Amstrad plc and Locomotive Software, redistributed with the kind permission of Amstrad. ParaDOS 1.2: Richard Wilson.
- **Music of the credits** (`include/credits_data.h`): "No Inspiration", by Fireboy (Ozone / Cybertouch). It belongs to its author.
- **Interceptor** (`include/egg_data.h`), a game by The Ridernight. It belongs to its author.
- **Logos** of the Amigos y Usuarios de Amstrad (AUA), Patreon and Ko-fi in the credits: they belong to their owners.

## Thanks to

- [Juan Carlos González Amestoy](https://www.retrovirtualmachine.org) for his excellent emulator and his friendly help.
- [Ackerman](https://github.com/rpsubc8) for his [CPC emulator port](https://github.com/rpsubc8/ESP32TinyCPC) to ESP32.
- [elfuska](https://github.com/elfuska) for his improvements to Ackerman's TinyCPC.
- [Cesar Nicolás González](http://cngsoft.no-ip.org/cpcec.htm) for his excellent emulator and his friendly help.
- [Francisco Gallego Román](https://github.com/gallegux) for his friendly help.
- José Luis Sánchez for his Z80 Emulation [z80cpp](https://github.com/jsanchezv/z80cpp) and his friendly help.
- Bitluni for his VGA Driver [ESP32Lib by BitLuni](https://github.com/bitluni/ESP32Lib).
- Alexander Sashnov for his AY-3-8912 emulation [libayemu by Alexander Sashnov](https://asashnov.github.io/libayemu.html) and Ramón Martínez ["Rampa"](https://github.com/rampa069) for his help fine tuning its output.
- Fabrizio di Vittorio for his PS2 driver included in his [FabGL library](https://github.com/fdivitto/FabGL).
- [Amstrad PLC](https://web.archive.org/web/20190125111043/http://www.amstrad.com/) for kindly giving it's permission for it's copyrighted material to be redistributed (but Amstrad retains it's copyright).
- [Jean Thomas](https://github.com/jeanthom/ESP32-APLL-cal) for his ESP32 APLL calculator.
- Dandare, overCLK, mad3001 and collaborators for the Dandanator cartridge and its documentation.
- Richard Wilson for ParaDOS.
- The Ridernight for Interceptor and Fireboy (Ozone / Cybertouch) for the music of the credits.

## Thanks also to

- David Crespo [David programa](https://www.youtube.com/@Davidprograma)
- [AUA - Amigos y usuarios de Amstrad](https://auamstrad.es/) en especial a Pablo Forcén y a [Manuel Cuenca](https://www.youtube.com/@manuelcuencammchip).
- Rodrigo Méndez [Ron](https://www.twitch.tv/retrocrypta)
- Armand López [El Viejoven FX](https://www.youtube.com/@ElViejovenFX)
- Javi Ortiz [El Spectrumero](https://www.youtube.com/@ElSpectrumeroJaviOrtiz) 
- José Luis Rodríguez [VidaExtraRetro](https://www.twitch.tv/vidaextraretro)
- [Retrowiki](http://retrowiki.es/) especially the people at [ESP32 TTGO VGA32](http://retrowiki.es/viewforum.php?f=114) subforum.
- [RetroReal](https://www.youtube.com/@retroreal) for his kindness and hospitality and his great work.

## And, of course, thanks to

- [Roland Perry](https://fr.wikipedia.org/wiki/Roland_Perry).
- [Alan Michael Sugar](https://en.wikipedia.org/wiki/Alan_Sugar).
