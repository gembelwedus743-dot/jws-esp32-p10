# Jadwal Waktu Sholat ESP32 — Running Text P10

Amal jariyah: silakan pakai, salin, dan bagikan untuk masjid/musholla.
Dibuat dan diuji di hardware nyata (panel 3× P10 32×16 = 96×16 piksel).

## Fitur
- Jam + tanggal dari RTC DS3231 (tetap jalan saat listrik padam, baterai RTC)
- Jadwal Imsak, Subuh, Dzuhur, Ashar, Maghrib, Isya' dihitung offline dari
  latitude/longitude + zona waktu (WIB/WITA/WIT), tanpa internet
- Metode Subuh -20°, Isya' -18° (Kemenag/MUIS), Ashar Syafi'i,
  Imsak = Subuh - 10 menit, koreksi/ihtiyat bisa diatur
- Jam sholat manual opsional per waktu (kosong = otomatis)
- Banner SAATNYA ADZAN 1 menit, hitung mundur IQOMAH 7 menit,
  lalu layar mati selama sholat (durasi bisa diatur, Jumat khusus)
- Buzzer: beep adzan per waktu bisa diatur, beep panjang saat iqomah
- Teks berjalan 2 tingkat, teks Arab (Kufi) bergantian artinya
- Semua diatur lewat web WiFi AP, tanpa aplikasi, tanpa internet
- SSID/password WiFi bisa diganti lewat web; lupa password:
  tahan tombol BOOT 5 detik sesudah panel jalan ->
  SSID `JWS_SMKN1_TB`, password `12345678`

## Bahan
- ESP32 DevKit V1 (DOIT)
- 3 panel LED P10 satu warna 32×16 (HUB12)
- Modul RTC DS3231 (HW-084, ada EEPROM AT24C32 untuk simpan koordinat)
- Buzzer aktif 5V
- PSU 5V besar untuk panel (jangan dari USB/pin 5V ESP32)

![ESP32 DevKit V1 tampak depan](gambar/esp32-devkit-v1-tampak-depan.jpg)

![PSU switching 5V tampak depan](gambar/psu-5v-tampak-depan.jpg)

![Panel LED P10 satu warna tampak depan](gambar/panel-p10-tampak-depan.jpg)

![Modul RTC DS3231 HW-084 tampak depan](gambar/rtc-ds3231-hw084-tampak-depan.jpg)

Gambar di atas ilustrasi bentuk perangkat, bukan foto unit yang
dipakai dan bukan acuan label pin. Acuan sambungan ada di bagian
Wiring di bawah.

## Wiring
Panel: DATA/DR->D23, CLK->D18, SCLK/LAT->D2, OE/nOE->D22, A->D19, B->D21, GND->GND.
RTC: VCC->3V3 ESP32 (JANGAN 5V), GND->GND, SDA->D32, SCL->D33.
Buzzer: + -> D25, - -> GND.
Daya: PSU 5V -> panel dan pin VIN ESP32, GND bersama.
Lepas VIN saat upload lewat USB.

![Wiring lengkap: data, daya PSU ke panel dan VIN ESP32, RTC, buzzer](gambar/wiring-lengkap.png)

## Cara pakai
1. Arduino IDE, board ESP32 core **1.0.6** (JANGAN update ke 3.x,
   API timer gaya lama gagal compile di core 3.x), board DOIT ESP32 DEVKIT V1.
2. Pasang library DMD32 (fork ESP32).
3. Upload `esp32_runningtext_jam_rtc/esp32_runningtext_jam_rtc.ino`.
4. Sambung WiFi `RunningText-Banyuabang` password `12345678`,
   buka http://192.168.4.1
5. Atur latitude/longitude masjid, zona waktu, koreksi, teks, buzzer.
   Sesudah ganti teks Arab, simpan sekali di web agar bitmapnya dibuat.

## Catatan jujur
- Compile core 1.0.6 terverifikasi; fitur inti terbukti di hardware.
- Jam manual adalah jam tetap: periksa ulang tiap bulan karena
  jadwal otomatis bergeser.
- Periksa jadwal hasil hitungan dengan jadwal masjid/Kemenag setempat
  sebelum dipakai resmi; sesuaikan koreksi atau jam manual bila perlu.

ALLAH is watching US

## Arsip versi

Perjalanan proyek dari versi 01 sampai 08 ada di folder `arsip-versi/`,
termasuk gambar pratinjau dan catatan tiap versi di
`arsip-versi/README-arsip.md`.

## Status uji

Fitur inti terbukti di hardware nyata. Build terbaru (mutex buffer
panel anti-noise + perbaikan reset BOOT) sudah compile dengan core
1.0.6, uji semalaman di hardware masih berjalan. Laporkan hasil uji
dan bug lewat Issues.

## Peringatan password

Password WiFi bawaan dan hasil reset tertulis di panduan ini dan
diketahui publik. Sesudah pemasangan dan sesudah reset, pengurus
wajib mengganti SSID/password lewat halaman web.

## Lisensi dan amal jariyah

Kode ini amal jariyah. Silakan pakai, ubah, kembangkan, dan bagikan
untuk masjid, musholla, sekolah, dan keperluan pribadi, dengan
lisensi PolyForm Noncommercial 1.0.0 (lihat berkas LICENSE).

- Boleh menerima upah jasa pemasangan, pengaturan, dan servis
- Boleh meminta penggantian biaya komponen dan bahan sesuai biaya nyata
- Tidak boleh menjual kode ini, paketnya, atau unit jadinya untuk laba
- Hasil pengembangan yang dibagikan harus memakai lisensi yang sama
  dan mencantumkan nama pembuat awal

Mau memakai untuk keperluan dagang di luar ketentuan di atas?
Minta izin dulu lewat Issues di repositori ini.

PDF lembar kerja di `arsip-versi/01-asli-terbukti/` adalah karya
pihak lain, disertakan sebagai referensi asal-usul, dan tidak
tercakup lisensi ini.

ALLAH is watching US
