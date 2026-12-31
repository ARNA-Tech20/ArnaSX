# ArnaSX untuk Xbox Series X|S (Developer Mode)

Versi percubaan. Emulator PS2 (dan cakera PS1 yang disokong teras PS2) sebagai pakej UWP. Dibina atas [XBSX2](https://github.com/XboxEmulationHub/XBSX2) 2.0.9.2 (ditambah sokongan pemacu cakera Xbox yang belum ada dalam keluaran rasminya) dan [PCSX2](https://github.com/PCSX2/pcsx2) 2.8.2. Belum diuji pada konsol sebenar oleh pembuatnya.

## Pasang

1. Tukar Xbox ke Developer Mode. Perlu akaun pembangun Microsoft jenis **Individual** (https://storedeveloper.microsoft.com, percuma, minta pengenalan diri dan swafoto) dan aplikasi **Xbox Dev Mode** pada konsol.
2. Di Dev Home, hidupkan **Remote Access Settings** dan buka alamat yang tertera (`https://IP-XBOX:11443`) pada PC atau telefon di rangkaian yang sama.
3. **My games & apps → Add**: pilih `ArnaSX-Xbox.msixbundle`, tekan **Next**, tambah semua fail dalam `Dependencies`, kemudian **Start**.
4. Di Dev Home, pilih ArnaSX, tekan butang **View → View details**, tukar **App type** kepada **Game**. Tanpa langkah ini aplikasi hanya dapat 1 GB memori dan sebahagian GPU.

## BIOS dan game

1. Format pemacu USB sebagai **NTFS** pada PC. Ini memadam isi pemacu itu.
2. Beri kebenaran kepada aplikasi Xbox: klik kanan pemacu → **Properties → Security → Edit → Add**, taip `ALL APPLICATION PACKAGES`, tekan OK, tandakan **Full control**.
3. Buat folder `ArnaSX\bios` dan letak BIOS PS2 yang anda dump sendiri. Buat folder `ArnaSX\games` untuk game yang anda dump sendiri.
4. Dalam ArnaSX: **Settings → BIOS → Change Search Directory** pilih folder `bios`, kemudian **Settings → Game List → Add Search Directory** pilih folder `games`.

Jika BIOS atau game tidak kelihatan, biasanya langkah 2 belum dibuat. BIOS juga boleh diletak tanpa USB: Device Portal → **File explorer → LocalAppData → ArnaSX → LocalState → bios**.

BIOS dan game tidak disertakan.

## Berbeza daripada XBSX2

- Patch 50/60 FPS dan skrin lebar dihidupkan automatik jika game ada patch.
- Keadaan game disimpan semasa keluar, untuk sambung semula.
- Tema ArnaSX Night. Fail pembaikan khas ArnaSX (`ArnaSX2GameFixes.yaml`) dibaca selepas pangkalan data PCSX2.
- Had memori konsol diambil kira sebelum cakera dimuat ke RAM (ciri ini tertutup secara asal).

## Lesen

GPL-3.0, sama seperti PCSX2 dan XBSX2. Kod sumber: cawangan `xbox` repositori ini. Jangan minta bantuan pasukan PCSX2 atau XBSX2 untuk versi ini.
