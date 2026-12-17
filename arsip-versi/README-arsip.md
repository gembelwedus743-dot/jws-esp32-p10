# Running Text ESP32 + DMD32 P10 + Jam RTC + Jadwal Sholat

Arsip lengkap semua versi, dari kode asli yang terbukti sampai versi
terakhir (buzzer + teks Arab). Dibuat 16 Desember 2026.

Tujuan alat: membantu masyarakat dan masjid — running text jadwal
sholat otomatis yang mudah diatur pengurus lewat WiFi, tanpa internet.

## Versi mana yang dipakai?

**Pakai versi 07 (terakhir)** untuk pemasangan di masjid:
`07-terakhir-buzzer-arab/esp32_runningtext_jam_rtc.ino`

Versi lain disimpan sebagai riwayat dan cadangan bila perlu mundur.

## Riwayat versi

| Folder | Isi | Status |
|---|---|---|
| `01-asli-terbukti` | `esp32sederhana.ino` (teks "DESA BANYUABANG", Arial Black 16) + lembar kerja PDF | Terbukti jalan di hardware, patokan asli, jangan diubah |
| `02-wifi-ap-1-tingkat` | ESP32 jadi Access Point, teks 1 tingkat + kecepatan diatur lewat web 192.168.4.1, tersimpan di Preferences | Compile core 1.0.6 |
| `03-ap-2-tingkat` | Dua tingkat font tipis 5 + 8 LED, huruf besar-kecil mengikuti input, teks muat diam di tengah, panjang berjalan | Jalan di hardware (ganti teks web sempat crash, lalu diperbaiki) |
| `04-jam-rtc-sebelum-jadwal` | Jam RTC DS3231: analog + tanggal/jam digital bergantian, layout jam 40 + garis + teks 53, input jam/tanggal opsional, latitude/longitude di EEPROM AT24C32, WiFi anti-putus | Dikonfirmasi "berhasil semua" 15 Des 2026 20.55 WIB, dan tenang lagi saat diuji ulang 23.20 WIB |
| `05-uji-diagnostik-restart` | Versi biseksi saat memburu restart acak: uji A layout 35 tanpa jadwal, uji B jam dikunci analog, uji C tanggal saja, uji D alarm scan 1000, tes OE panel | Hanya untuk diagnosis, jangan dipakai |
| `06-jadwal-sholat-scan-tugas` | Jadwal sholat otomatis, layout jam 35 + garis + teks 58, tanggal titik, zona WIB/WITA/WIT, Isya' berapostrof, scan panel dipindah ke tugas FreeRTOS core 0 | Terbukti tenang 250 detik tanpa restart, heap stabil; koordinat China/Malaysia + 3 zona waktu diuji tanpa masalah |
| `07-terakhir-buzzer-arab` | Semua fitur 06 + buzzer beep per waktu, slider kecepatan 1–13, analog/digital 30 detik, transisi jadwal + hitung mundur, layar mati saat sholat (Jumat Dzuhur 1 jam), teks Arab Kufi tanpa harakat bergantian arti, teks maks 700 karakter | Compile core 1.0.6 berhasil 812.394 byte (61%); menunggu uji hardware penuh |

## Perangkat keras

- ESP32 DOIT DevKit V1
- 3 panel P10 32×16 berjajar = 96×16 LED, modul DMD32
- Modul RTC HW-084: DS3231 + EEPROM AT24C32 (alamat I2C 0x68 dan 0x57)
- Buzzer aktif (untuk versi 07)
- PSU switching 5V besar untuk panel (3 panel P10 bisa menarik
  beberapa ampere; jangan ambil daya panel dari USB/pin ESP32)

### Wiring panel (sama persis kode asli)

| Panel | ESP32 |
|---|---|
| DATA/DR | D23 |
| CLK | D18 |
| SCLK/LAT | D2 |
| OE/nOE | D22 |
| A | D19 |
| B | D21 |
| GND | GND |

Data berantai: ESP32 → panel 1 → panel 2 → panel 3.
Daya: +5V PSU besar langsung ke VCC tiap panel (bercabang, bukan seri),
-V PSU ke GND tiap panel dan GND ESP32 (semua GND satu titik bersama).

### Wiring RTC

| RTC | ESP32 |
|---|---|
| VCC | 3V3 (jangan 5V — pull-up modul menarik SDA/SCL ke VCC, pin ESP32 maks ~3,6V) |
| GND | GND |
| SDA | D32 |
| SCL | D33 |

D21/D22 tidak dipakai I2C karena dipakai panel (B dan OE).

### Wiring buzzer (versi 07)

Kaki + buzzer aktif ke **D25**, kaki − ke GND.

### Daya ESP32

Chip ESP32 hanya 3,3V; board menerima 5V lewat regulator di pin
**VIN**. PSU besar 5V boleh masuk VIN (GND bersama), jangan masuk
pin 3V3. Saat upload lewat USB, lepas kabel VIN supaya dua sumber
5V tidak bertabrakan.

## Lingkungan build — PENTING

- Board: **DOIT ESP32 DEVKIT V1**
- Core: **esp32 by Espressif Systems 1.0.6** — JANGAN update ke
  3.x, API timer gaya lama di versi awal gagal compile di core 3.x.
- Library: **DMD32**
- Serial Monitor: **115200 baud**

## Cara pakai (versi 07)

1. Upload sketch, nyalakan panel.
2. Dari HP sambung WiFi **RunningText-Banyuabang**
   (password bawaan `banyuabang123`, ganti di konstanta atas kode).
3. Buka browser ke **http://192.168.4.1**
   (matikan data seluler saat mengatur, pilih tetap terhubung
   walau tanpa internet).
4. Isi lalu tekan **Simpan & Tampilkan**. Semua pengaturan tersimpan
   dan tetap dipakai sesudah listrik mati-nyala.

### Yang bisa diatur di web

- **SSID/password WiFi** — bisa diganti di web (password minimal
  8 karakter, kosongkan password bila tidak diubah); sesudah
  Simpan WiFi restart dengan nama baru, sambung ulang HP ke
  SSID baru lalu buka 192.168.4.1.
- **Kolom 1 Teks Arab** — tempel dari internet; harakat dibuang
  otomatis, dirender font Kufi oleh browser HP, ada pratinjau
  titik merah. Kosongkan bila tidak dipakai.
- **Kolom 2 Teks Latin/arti** — tampil bergantian dengan Arab di
  tingkat bawah 8 LED. Maksimal 700 karakter.
- **Kecepatan scroll 1–13** (1 = 300 ms/langkah paling lambat,
  13 = 12 ms paling cepat).
- **Opsional Jam & Tanggal RTC** — terisi otomatis dari HP, hanya
  dikirim ke RTC bila dicentang (RTC punya baterai sendiri).
- **Latitude/longitude** — tersimpan permanen di EEPROM modul RTC.
  Isi sesuai lokasi panel dipasang.
- **Zona waktu** WIB (UTC+7) / WITA (UTC+8, termasuk Singapura) /
  WIT (UTC+9). Panel dipindah cukup ganti ini + koordinat.
- **Mode tingkat 1**: jadwal bergantian / sholat berikutnya +
  hitung mundur / teks manual (kolom teks 1 hanya muncul di mode
  manual).
- **Koreksi jadwal (menit)** — ihtiyat, bawaan 2 gaya Kemenag;
  Singapura/MUIS biasanya 0. Samakan sekali dengan masjid setempat.
- **Beep per waktu** — enam kolom 0–10, 0 = mati, bawaan Imsak 5,
  lainnya 3. Pola 0,2 detik bunyi 0,2 detik jeda. Ada tombol
  **Tes Buzzer**.
- **Layar mati saat sholat (menit)** — 10 menit sesudah masuk
  5 waktu sholat layar mati selama durasi ini, hanya 2×2 LED
  pojok kanan bawah berkedip. Bawaan 15, isi 0 = fitur mati.
- **Khusus Jumat Dzuhur (menit)** — bawaan 60, isi 0 = ikut
  durasi biasa.

## Cara tampilan bekerja (versi 07)

- Kiri 35 LED: jam analog 30 detik bergantian tanggal
  `dd.mm.yyyy` + jam `HH:MM` 30 detik.
- Garis vertikal pemisah di x=36.
- Kanan 58 LED tingkat 1 (5 LED): Imsak, Subuh, Dzuhur, Ashar,
  Maghrib, Isya' masing-masing 5 detik (nama rata kiri, jam rata
  kanan), lalu nama waktu berikutnya + hitung mundur 30 detik.
- Kanan tingkat 2 (8 LED): teks Arab dan artinya bergantian;
  teks muat diam di tengah, teks panjang berjalan.
- Jadwal dihitung offline dari tanggal RTC + koordinat + zona
  waktu: Subuh −20°, Isya' −18°, Ashar Syafi'i, Imsak = Subuh
  −10 menit. Tanpa internet, dihitung ulang tiap hari.
- Beep tidak dibunyikan bila listrik baru menyala atau jam RTC
  baru diatur di menit sholat; tetapi bila saat menyala masih
  dalam masa tunggu 10 menit atau masa mati, sisa layar matinya
  dijadwalkan dari jam RTC.

## Catatan masalah yang sudah terpecahkan

- **Layar menyala full** = daya ESP32 kurang. Wiring benar sejak
  awal; pastikan ESP32 dapat daya cukup.
- **Ganti teks web crash (ERR_CONNECTION_ABORTED)** = menulis
  Preferences saat scan panel jalan. Perbaikan: balas halaman
  dulu, jeda scan, baru tulis flash. Pola ini dipertahankan.
- **WiFi terputus 10–40 detik** = WiFi sleep + HP melepas WiFi
  tanpa internet. Perbaikan: `WiFi.setSleep(false)`, kanal 6,
  maks 4 perangkat, daya pancar 11 dBm.
- **Restart acak 5–40 detik (panic xQueueGenericReceive)** =
  `scanDisplayBySPI()` memakai transaksi SPI bermutex tetapi
  dipanggil dari interrupt timer tiap 100 µs. Perbaikan final:
  scan dipindah ke tugas FreeRTOS core 0 tiap 1 ms. Jangan
  kembalikan scan ke ISR timer.

## Gambar

Folder `gambar-pratinjau` berisi alur pin, skema daya, pratinjau
layout 35, jadwal, hitung mundur, dan perbandingan teks Arab.

## Versi 08 — banner adzan + iqomah (2026-12-16)

- Teks bawah 7 LED, jarak atas-bawah 2 LED (1+5+2+7+1), font Latin 7 LED, Arab 7 baris (simpan ulang teks Arab di web sesudah update).
- Jam analog dihilangkan, tanggal + jam digital terus.
- Banner SAATNYA ADZAN + nama waktu 1 menit, lalu IQOMAH hitung mundur 7 menit, layar mati langsung sesudah 00:00 selama durasi web. Imsak tanpa banner/iqomah.
- Jumat: banner 1 menit, teks Jumat berjalan 3 menit (bisa diganti di web), lalu layar mati durasi Jumat.
- Beep adzan 2 detik hidup 1 detik mati (Imsak 5x, lainnya 3x), beep iqomah satu bunyi panjang input detik bawaan 3.
- Huruf I besar garis lurus di semua teks.
- Reset WiFi: tahan tombol BOOT 5 detik sesudah panel jalan (jangan saat menyala), SSID menjadi JWS_SMKN1_TB, panel menampilkan WIFI RESET 5 detik.

## Catatan asal-usul

PDF `V2_lembar_kerja_tamu.pdf` di folder 01 adalah lembar kerja dari
pihak lain yang menjadi titik awal proyek ini. PDF itu disertakan
sebagai referensi asal-usul, hak ciptanya tetap milik pembuatnya,
dan tidak tercakup lisensi repositori ini.
