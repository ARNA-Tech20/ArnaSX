# ArnaSX2

**ArnaSX2** ialah versi PCSX2 (emulator PlayStation 2) oleh Ricky Azwan ([ARNA-Tech20](https://github.com/ARNA-Tech20)).

## Apa yang berbeza dari PCSX2

| Ciri | PCSX2 asal | ArnaSX2 |
|---|---|---|
| Main dari SD card / USB / HDD lambat | Cakera dibaca dari storan semasa main (boleh tersekat) | Seluruh cakera dimuat ke RAM bila game dibuka (CDVD Precache hidup secara lalai) |
| Patch 50/60 FPS | Perlu hidupkan satu-satu untuk setiap game | Diaktifkan automatik untuk setiap game yang ada patch (~950 game) |
| Tetapan & BIOS | Disimpan dalam Documents\PCSX2 | Mod portable: disimpan bersebelahan `ArnaSX2.exe` |
| Rupa | Tema Dark Fusion Blue | Tema **ArnaSX2 Night** (indigo + amber) |
| Auto-updater | Ke PCSX2 rasmi | Dimatikan (versi baharu di halaman Releases repo ini) |

Suis baharu: **Settings → Graphics → Display → Apply 50/60 FPS Patches**. Patch individu boleh dimatikan di tab **Patches** setiap game.

> Nota: tidak semua game PS2 ada patch 60 FPS. Game tanpa patch berjalan pada framerate asalnya.

## Muat turun

Pergi ke [Releases](https://github.com/ARNA-Tech20/ArnaSX2/releases/latest) dan muat turun `ArnaSX2-windows-x64.zip`. Perlukan Windows 10/11 64-bit dan CPU dengan AVX2.

BIOS PS2 dan game **tidak** disertakan. Gunakan BIOS yang anda dump sendiri dari konsol PS2 anda.

## Lesen

ArnaSX2 berasaskan [PCSX2](https://github.com/PCSX2/pcsx2) dan diedarkan di bawah lesen GPL-3.0 yang sama. Semua kredit emulator teras kepada PCSX2 Dev Team.

---

# PCSX2

![Windows Build Status](https://img.shields.io/github/actions/workflow/status/PCSX2/pcsx2/windows_build_matrix.yml?label=%F0%9F%96%A5%EF%B8%8F%20Windows%20Builds)
![Linux Build Status](https://img.shields.io/github/actions/workflow/status/PCSX2/pcsx2/linux_build_matrix.yml?label=%F0%9F%90%A7%20Linux%20Builds)
![MacOS Build Status](https://img.shields.io/github/actions/workflow/status/PCSX2/pcsx2/macos_build_matrix.yml?label=%F0%9F%8D%8E%20MacOS%20Builds)
[![Codacy Badge](https://app.codacy.com/project/badge/Grade/1f7c0d75fec74d6daa6adb084e5b4f71)](https://app.codacy.com/gh/PCSX2/pcsx2/dashboard?utm_source=github.com&utm_medium=referral&utm_content=PCSX2/pcsx2&utm_campaign=Badge_Grade)
[![Discord Server](https://img.shields.io/discord/309643527816609793?color=%235CA8FA&label=PCSX2%20Discord&logo=discord&logoColor=white)](https://discord.com/invite/TCz3t9k)

PCSX2 is a free and open-source PlayStation 2 (PS2) emulator. Its purpose is to emulate the PS2's hardware, using a combination of MIPS CPU [Interpreters](<https://en.wikipedia.org/wiki/Interpreter_(computing)>), [Recompilers](https://en.wikipedia.org/wiki/Dynamic_recompilation) and a [Virtual Machine](https://en.wikipedia.org/wiki/Virtual_machine) which manages hardware states and PS2 system memory. This allows you to play PS2 games on your PC, with many additional features and benefits.

## Project Details

PCSX2 has been in development for more than 20 years. Past versions could only run a few public domain game demos, but newer versions can run most games at full speed, including popular titles such as Final Fantasy X and Devil May Cry 3. Visit the [PCSX2 compatibility list](https://pcsx2.net/compat/) to check the latest compatibility status of games (with more than 2500 titles tested).

Installers and binaries for both stable and nightly builds are available from [our website](https://pcsx2.net/downloads/).

## System Requirements

PCSX2 supports Windows, Linux, and Mac platforms. Our [setup documentation page](https://pcsx2.net/docs/setup/requirements) contains additional details on software and hardware requirements.

Please note that a BIOS dump from a legitimately-owned PS2 console is required to use the emulator. For more information, visit [this page](https://pcsx2.net/docs/setup/bios/).

## Contributing / Building

PCSX2 supports translation into other languages using [Crowdin](https://crowdin.com/project/pcsx2-emulator).

See the [Contribution Guide](https://pcsx2.net/docs/contributing/) for more info on how to contribute.
