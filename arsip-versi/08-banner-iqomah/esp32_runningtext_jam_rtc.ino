/*
  Running Text ESP32 + DMD32 P10 (3 panel, 96 x 16) + Jam RTC + AP WiFi
  ------------------------------------------------------------------------
  Kiri 35 LED    : jam analog di tengah selama 30 detik, bergantian
    tanggal dd.mm.yyyy tinggi 5 LED di tingkat 1 dan jam HH:MM
    tinggi 7 LED di tingkat 2 selama 30 detik.
  Jarak 3 LED    : kolom kosong, garis vertikal menyala penuh di
    tengahnya (x=36), kolom kosong.
  Kanan 58 LED   : running text 2 tingkat seperti sebelumnya.
    Tingkat 1 dapat menampilkan jadwal sholat otomatis (Imsak,
    Subuh, Dzuhur, Ashar, Maghrib, Isya') dihitung dari tanggal
    RTC + latitude/longitude EEPROM + zona waktu WIB/WITA/WIT
    yang dipilih di halaman web. Nama sholat rata kiri, jamnya
    rata kanan.
    Tingkat 1 : tinggi 5 LED (baris y=1..5)
    Tingkat 2 : tinggi 7 LED (baris y=7..14)

  Wiring tambahan modul RTC (DS3231 disarankan, DS1307 juga bisa):
    RTC VCC -> pin 3V3 ESP32   (jangan 5V, supaya sinyal I2C aman)
    RTC GND -> GND ESP32
    RTC SDA -> D32 ESP32
    RTC SCL -> D33 ESP32
  Pin D21/D22 tidak dipakai untuk I2C karena sudah dipakai panel
  (B dan OE). Tidak perlu library RTC tambahan.
  Di halaman web ada kolom jam dan tanggal (Opsional) yang terisi
  otomatis dari HP/perangkat yang terhubung. Centang "kirim ke RTC"
  lalu tekan Simpan bila jam RTC ingin diubah; tanpa centang, jam
  RTC tidak disentuh karena RTC punya baterai sendiri.
  Latitude/longitude disimpan permanen di EEPROM AT24C32 (4 KB)
  pada modul RTC yang sama, alamat I2C 0x57. Pilihan zona waktu
  WIB (UTC+7), WITA (UTC+8, termasuk Singapura), WIT (UTC+9),
  mode jadwal, dan koreksi menit tersimpan di Preferences ESP32,
  jadi panel mudah dipindah tanpa upload ulang kode.

  Font regular tipis garis 1 LED (bukan Arial Black yang tebal),
  lengkap huruf besar dan huruf kecil. Huruf yang tampil mengikuti
  persis yang diketik pengguna di halaman web.

  Cara pakai:
  1. Upload sketch ini ke ESP32 (wiring sama persis dengan kode
     esp32sederhana.ino yang sudah berhasil).
  2. Dari HP, sambung ke WiFi:
       SSID     : RunningText-Banyuabang
       Password : banyuabang123
  3. Buka browser ke http://192.168.4.1
  4. Isi teks tingkat 1, teks tingkat 2, atur kecepatan,
     tekan "Simpan & Tampilkan".
  5. Teks yang lebih lebar dari 58 LED berjalan (scroll) ke kiri.
     Teks yang muat tampil diam di tengah. Satu tingkat boleh
     dikosongkan.
  6. Teks dan kecepatan terakhir tersimpan di memori ESP32.

  Catatan:
  - Ganti AP_SSID dan AP_PASSWORD di bawah sesuai kebutuhan.
    Password WiFi minimal 8 karakter. Siapa pun yang tahu
    password WiFi bisa mengubah teks.
  - Karakter yang didukung: A-Z, a-z, 0-9, dan tanda baca umum
    . , ! ? - : ; / ( ) ' " & + % * # = < > _
    Karakter lain (emoji, huruf beraksen) diganti spasi.
  - Scan panel berjalan di tugas FreeRTOS core 0 tiap 1 ms, BUKAN
    di interrupt timer: scanDisplayBySPI memakai transaksi SPI
    bermutex yang tidak boleh dipanggil dari ISR (penyebab restart
    acak xQueueGenericReceive). Gunakan core ESP32 1.0.6 yang sudah
    terbukti; jangan update core dulu sebelum diuji.
  - Buzzer aktif: kaki + ke D25, kaki - ke GND. Jumlah beep per
    waktu sholat diatur di halaman web (0 = mati).
  - 10 menit sesudah masuk 5 waktu sholat layar mati selama durasi
    yang diatur di web (bawaan 15 menit; Jumat Dzuhur bawaan
    60 menit), hanya 2x2 LED pojok kanan bawah berkedip.
  - Level kecepatan 1..13; level 8 = langkah tiap 50 ms, sama
    dengan kode berhasil.
*/

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Wire.h>
#include <math.h>
#include <DMD32.h>

// ====== Pengaturan yang boleh diubah ======
const char* AP_SSID     = "RunningText-Banyuabang";  // bawaan, bisa diganti di web
const char* AP_PASSWORD = "banyuabang123";  // minimal 8 karakter
const char* TEKS1_AWAL  = "Selamat datang di";
const char* TEKS2_AWAL  = "Banyuabang";
// ==========================================

#define DISPLAYS_ACROSS 3
#define DISPLAYS_DOWN 1
#define LEBAR_PANEL (32 * DISPLAYS_ACROSS)  // 96
#define LEBAR_JAM 35                        // area jam di kiri
#define X_GARIS 36                          // garis vertikal pemisah
#define X_TEKS 38                           // teks mulai x=38
#define LEBAR_TEKS (LEBAR_PANEL - X_TEKS)   // 58
#define PIN_RTC_SDA 32
#define PIN_RTC_SCL 33
#define ALAMAT_RTC 0x68
#define ALAMAT_EEPROM 0x57  // AT24C32 di modul HW-084
#define PIN_BUZZER 25       // buzzer aktif: + ke D25, - ke GND

DMD dmd(DISPLAYS_ACROSS, DISPLAYS_DOWN);
volatile bool scanBerhenti = false;  // jeda scan saat tulis flash
SemaphoreHandle_t mutexPanel = NULL;  // kunci buffer panel vs scan

WebServer server(80);
String ssidWifi = AP_SSID;        // bisa diganti lewat halaman web
String passwordWifi = AP_PASSWORD;
DNSServer dnsServer;
Preferences prefs;

const int MAX_TEKS = 700;
int levelKecepatan = 8;  // 1..13

// Delay per langkah geser (ms) untuk level 1..13. Tiga level
// lambat baru di bawah (300/220/160), level 4 = level 1 lama
// (120 ms), level 13 = level 10 lama (12 ms).
const int delayPerLevel[13] = {300, 220, 160, 120, 100, 85, 70,
                               50, 40, 32, 25, 18, 12};

// ====== Font khusus 5 dan 8 LED ======
// Setiap glyph: karakter + 7 baris pola LED ("1" = menyala).
// Font 5 LED memakai 5 baris pertama, sisanya kosong.
struct Glyph {
  char karakter;
  const char* baris[8];
};

const Glyph FONT5[] = {
  {'A', {"0110", "1001", "1111", "1001", "1001", "", "", ""}},
  {'B', {"1110", "1001", "1110", "1001", "1110", "", "", ""}},
  {'C', {"0111", "1000", "1000", "1000", "0111", "", "", ""}},
  {'D', {"1110", "1001", "1001", "1001", "1110", "", "", ""}},
  {'E', {"1111", "1000", "1110", "1000", "1111", "", "", ""}},
  {'F', {"1111", "1000", "1110", "1000", "1000", "", "", ""}},
  {'G', {"0111", "1000", "1011", "1001", "0111", "", "", ""}},
  {'H', {"1001", "1001", "1111", "1001", "1001", "", "", ""}},
  {'I', {"1", "1", "1", "1", "1", "", "", ""}},
  {'J', {"0011", "0001", "0001", "1001", "0110", "", "", ""}},
  {'K', {"1001", "1010", "1100", "1010", "1001", "", "", ""}},
  {'L', {"1000", "1000", "1000", "1000", "1111", "", "", ""}},
  {'M', {"10001", "11011", "10101", "10001", "10001", "", "", ""}},
  {'N', {"1001", "1101", "1011", "1001", "1001", "", "", ""}},
  {'O', {"0110", "1001", "1001", "1001", "0110", "", "", ""}},
  {'P', {"1110", "1001", "1110", "1000", "1000", "", "", ""}},
  {'Q', {"0110", "1001", "1001", "1010", "0101", "", "", ""}},
  {'R', {"1110", "1001", "1110", "1010", "1001", "", "", ""}},
  {'S', {"0111", "1000", "0110", "0001", "1110", "", "", ""}},
  {'T', {"11111", "00100", "00100", "00100", "00100", "", "", ""}},
  {'U', {"1001", "1001", "1001", "1001", "0110", "", "", ""}},
  {'V', {"10001", "10001", "10001", "01010", "00100", "", "", ""}},
  {'W', {"10001", "10001", "10101", "11011", "10001", "", "", ""}},
  {'X', {"1001", "0110", "0110", "0110", "1001", "", "", ""}},
  {'Y', {"10001", "10001", "01010", "00100", "00100", "", "", ""}},
  {'Z', {"1111", "0001", "0110", "1000", "1111", "", "", ""}},
  {'a', {"0000", "0111", "1001", "1001", "0111", "", "", ""}},
  {'b', {"1000", "1000", "1110", "1001", "1110", "", "", ""}},
  {'c', {"0000", "0111", "1000", "1000", "0111", "", "", ""}},
  {'d', {"0001", "0001", "0111", "1001", "0111", "", "", ""}},
  {'e', {"0000", "0110", "1111", "1000", "0111", "", "", ""}},
  {'f', {"011", "010", "111", "010", "010", "", "", ""}},
  {'g', {"0000", "0111", "1001", "0111", "0110", "", "", ""}},
  {'h', {"1000", "1000", "1110", "1001", "1001", "", "", ""}},
  {'i', {"010", "000", "010", "010", "010", "", "", ""}},
  {'j', {"001", "000", "001", "001", "110", "", "", ""}},
  {'k', {"1000", "1000", "1010", "1100", "1010", "", "", ""}},
  {'l', {"010", "010", "010", "010", "011", "", "", ""}},
  {'m', {"00000", "11010", "10101", "10101", "10101", "", "", ""}},
  {'n', {"0000", "1110", "1001", "1001", "1001", "", "", ""}},
  {'o', {"0000", "0110", "1001", "1001", "0110", "", "", ""}},
  {'p', {"0000", "1110", "1001", "1110", "1000", "", "", ""}},
  {'q', {"0000", "0111", "1001", "0111", "0001", "", "", ""}},
  {'r', {"0000", "1110", "1000", "1000", "1000", "", "", ""}},
  {'s', {"0000", "0111", "0110", "0001", "1110", "", "", ""}},
  {'t', {"010", "010", "111", "010", "011", "", "", ""}},
  {'u', {"0000", "1001", "1001", "1001", "0111", "", "", ""}},
  {'v', {"0000", "1001", "1001", "1001", "0110", "", "", ""}},
  {'w', {"00000", "10001", "10101", "11011", "01010", "", "", ""}},
  {'x', {"0000", "1001", "0110", "0110", "1001", "", "", ""}},
  {'y', {"0000", "1001", "1001", "0111", "0110", "", "", ""}},
  {'z', {"0000", "1111", "0010", "0100", "1111", "", "", ""}},
  {'0', {"0110", "1001", "1011", "1101", "0110", "", "", ""}},
  {'1', {"010", "110", "010", "010", "111", "", "", ""}},
  {'2', {"0110", "1001", "0010", "0100", "1111", "", "", ""}},
  {'3', {"1110", "0001", "0110", "0001", "1110", "", "", ""}},
  {'4', {"0010", "0110", "1010", "1111", "0010", "", "", ""}},
  {'5', {"1111", "1000", "1110", "0001", "1110", "", "", ""}},
  {'6', {"0110", "1000", "1110", "1001", "0110", "", "", ""}},
  {'7', {"1111", "0001", "0010", "0100", "0100", "", "", ""}},
  {'8', {"0110", "1001", "0110", "1001", "0110", "", "", ""}},
  {'9', {"0110", "1001", "0111", "0001", "0110", "", "", ""}},
  {' ', {"000", "000", "000", "000", "000", "", "", ""}},
  {'.', {"0", "0", "0", "0", "1", "", "", ""}},
  {',', {"00", "00", "00", "01", "10", "", "", ""}},
  {'!', {"1", "1", "1", "0", "1", "", "", ""}},
  {'?', {"0110", "1001", "0010", "0000", "0010", "", "", ""}},
  {'-', {"000", "000", "111", "000", "000", "", "", ""}},
  {':', {"0", "1", "0", "1", "0", "", "", ""}},
  {';', {"00", "01", "00", "01", "10", "", "", ""}},
  {'/', {"0001", "0001", "0010", "0100", "1000", "", "", ""}},
  {'(', {"001", "010", "010", "010", "001", "", "", ""}},
  {')', {"100", "010", "010", "010", "100", "", "", ""}},
  {'\'', {"1", "1", "0", "0", "0", "", "", ""}},
  {'"', {"101", "101", "000", "000", "000", "", "", ""}},
  {'&', {"0110", "1001", "0110", "1010", "0101", "", "", ""}},
  {'+', {"000", "010", "111", "010", "000", "", "", ""}},
  {'%', {"11001", "11010", "00100", "01011", "10011", "", "", ""}},
  {'*', {"101", "010", "101", "000", "000", "", "", ""}},
  {'#', {"01010", "11111", "01010", "11111", "01010", "", "", ""}},
  {'=', {"000", "111", "000", "111", "000", "", "", ""}},
  {'<', {"001", "010", "100", "010", "001", "", "", ""}},
  {'>', {"100", "010", "001", "010", "100", "", "", ""}},
  {'_', {"000", "000", "000", "000", "111", "", "", ""}},
};
const int JUMLAH_FONT5 = sizeof(FONT5) / sizeof(FONT5[0]);

const Glyph FONT8[] = {
  {'A', {"01110", "10001", "10001", "11111", "10001", "10001", "10001", "10001"}},
  {'B', {"11110", "10001", "10001", "11110", "10001", "10001", "10001", "11110"}},
  {'C', {"01110", "10001", "10000", "10000", "10000", "10000", "10001", "01110"}},
  {'D', {"11100", "10010", "10001", "10001", "10001", "10001", "10010", "11100"}},
  {'E', {"11111", "10000", "10000", "11110", "10000", "10000", "10000", "11111"}},
  {'F', {"11111", "10000", "10000", "11110", "10000", "10000", "10000", "10000"}},
  {'G', {"01110", "10001", "10000", "10111", "10001", "10001", "10001", "01111"}},
  {'H', {"10001", "10001", "10001", "11111", "10001", "10001", "10001", "10001"}},
  {'I', {"1", "1", "1", "1", "1", "1", "1", "1"}},
  {'J', {"00111", "00010", "00010", "00010", "00010", "00010", "10010", "01100"}},
  {'K', {"10001", "10010", "10100", "11000", "10100", "10010", "10001", "10001"}},
  {'L', {"10000", "10000", "10000", "10000", "10000", "10000", "10000", "11111"}},
  {'M', {"1000001", "1100011", "1010101", "1001001", "1000001", "1000001", "1000001", "1000001"}},
  {'N', {"10001", "11001", "10101", "10011", "10001", "10001", "10001", "10001"}},
  {'O', {"01110", "10001", "10001", "10001", "10001", "10001", "10001", "01110"}},
  {'P', {"11110", "10001", "10001", "11110", "10000", "10000", "10000", "10000"}},
  {'Q', {"01110", "10001", "10001", "10001", "10101", "10010", "01101", "00001"}},
  {'R', {"11110", "10001", "10001", "11110", "10100", "10010", "10001", "10001"}},
  {'S', {"01111", "10000", "10000", "01110", "00001", "00001", "00001", "11110"}},
  {'T', {"11111", "00100", "00100", "00100", "00100", "00100", "00100", "00100"}},
  {'U', {"10001", "10001", "10001", "10001", "10001", "10001", "10001", "01110"}},
  {'V', {"10001", "10001", "10001", "10001", "10001", "10001", "01010", "00100"}},
  {'W', {"1000001", "1000001", "1000001", "1001001", "1010101", "1100011", "1000001", "1000001"}},
  {'X', {"10001", "10001", "01010", "00100", "00100", "01010", "10001", "10001"}},
  {'Y', {"10001", "10001", "01010", "00100", "00100", "00100", "00100", "00100"}},
  {'Z', {"11111", "00001", "00010", "00100", "01000", "10000", "10000", "11111"}},
  {'a', {"00000", "00000", "01110", "10001", "10001", "10001", "01111", "00000"}},
  {'b', {"10000", "10000", "11110", "10001", "10001", "10001", "11110", "00000"}},
  {'c', {"00000", "00000", "01110", "10001", "10000", "10000", "01110", "00000"}},
  {'d', {"00001", "00001", "01111", "10001", "10001", "10001", "01111", "00000"}},
  {'e', {"00000", "00000", "01110", "10001", "11111", "10000", "01110", "00000"}},
  {'f', {"0011", "0100", "0100", "1110", "0100", "0100", "0100", "0100"}},
  {'g', {"00000", "00000", "01111", "10001", "10001", "01111", "00001", "01110"}},
  {'h', {"10000", "10000", "11110", "10001", "10001", "10001", "10001", "00000"}},
  {'i', {"010", "000", "010", "010", "010", "010", "010", "000"}},
  {'j', {"001", "000", "001", "001", "001", "001", "001", "110"}},
  {'k', {"10000", "10000", "10010", "10100", "11000", "10100", "10010", "00000"}},
  {'l', {"010", "010", "010", "010", "010", "010", "010", "011"}},
  {'m', {"0000000", "0000000", "1101011", "1010101", "1010101", "1010101", "1010101", "0000000"}},
  {'n', {"00000", "00000", "11110", "10001", "10001", "10001", "10001", "00000"}},
  {'o', {"00000", "00000", "01110", "10001", "10001", "10001", "01110", "00000"}},
  {'p', {"00000", "00000", "11110", "10001", "10001", "11110", "10000", "10000"}},
  {'q', {"00000", "00000", "01111", "10001", "10001", "01111", "00001", "00001"}},
  {'r', {"00000", "00000", "10110", "11001", "10000", "10000", "10000", "00000"}},
  {'s', {"00000", "00000", "01111", "10000", "01110", "00001", "11110", "00000"}},
  {'t', {"00100", "00100", "01110", "00100", "00100", "00100", "00110", "00000"}},
  {'u', {"00000", "00000", "10001", "10001", "10001", "10001", "01111", "00000"}},
  {'v', {"00000", "00000", "10001", "10001", "10001", "10001", "01010", "00000"}},
  {'w', {"0000000", "0000000", "1000001", "1000001", "1010101", "1101011", "0100010", "0000000"}},
  {'x', {"00000", "00000", "10001", "01010", "00100", "01010", "10001", "00000"}},
  {'y', {"00000", "00000", "10001", "10001", "01010", "00100", "00100", "01100"}},
  {'z', {"00000", "00000", "11111", "00010", "00100", "01000", "11111", "00000"}},
  {'0', {"01110", "10001", "10011", "10101", "11001", "10001", "10001", "01110"}},
  {'1', {"00100", "01100", "00100", "00100", "00100", "00100", "00100", "01110"}},
  {'2', {"01110", "10001", "00001", "00010", "00100", "01000", "10000", "11111"}},
  {'3', {"11110", "00001", "00001", "01110", "00001", "00001", "00001", "11110"}},
  {'4', {"00010", "00110", "01010", "10010", "11111", "00010", "00010", "00010"}},
  {'5', {"11111", "10000", "10000", "11110", "00001", "00001", "00001", "11110"}},
  {'6', {"01110", "10000", "10000", "11110", "10001", "10001", "10001", "01110"}},
  {'7', {"11111", "00001", "00010", "00100", "00100", "00100", "00100", "00100"}},
  {'8', {"01110", "10001", "10001", "01110", "10001", "10001", "10001", "01110"}},
  {'9', {"01110", "10001", "10001", "10001", "01111", "00001", "00001", "01110"}},
  {' ', {"000", "000", "000", "000", "000", "000", "000", "000"}},
  {'.', {"0", "0", "0", "0", "0", "0", "0", "1"}},
  {',', {"00", "00", "00", "00", "00", "00", "01", "10"}},
  {'!', {"1", "1", "1", "1", "1", "1", "0", "1"}},
  {'?', {"01110", "10001", "00001", "00010", "00100", "00100", "00000", "00100"}},
  {'-', {"000", "000", "000", "111", "000", "000", "000", "000"}},
  {':', {"0", "0", "1", "0", "0", "1", "0", "0"}},
  {';', {"00", "00", "01", "00", "00", "01", "01", "10"}},
  {'/', {"00001", "00001", "00010", "00100", "01000", "10000", "10000", "00000"}},
  {'(', {"001", "010", "010", "010", "010", "010", "010", "001"}},
  {')', {"100", "010", "010", "010", "010", "010", "010", "100"}},
  {'\'', {"1", "1", "0", "0", "0", "0", "0", "0"}},
  {'"', {"101", "101", "000", "000", "000", "000", "000", "000"}},
  {'&', {"01100", "10010", "10100", "01000", "10101", "10010", "10001", "01110"}},
  {'+', {"000", "010", "010", "111", "010", "010", "000", "000"}},
  {'%', {"11001", "11010", "00010", "00100", "01000", "10110", "10011", "00000"}},
  {'*', {"101", "010", "101", "000", "000", "000", "000", "000"}},
  {'#', {"01010", "01010", "11111", "01010", "11111", "01010", "01010", "00000"}},
  {'=', {"000", "000", "111", "000", "111", "000", "000", "000"}},
  {'<', {"001", "010", "100", "000", "100", "010", "001", "000"}},
  {'>', {"100", "010", "001", "000", "001", "010", "100", "000"}},
  {'_', {"000", "000", "000", "000", "000", "000", "000", "111"}},
};
const int JUMLAH_FONT8 = sizeof(FONT8) / sizeof(FONT8[0]);
// Font 7 LED tingkat bawah: digambar dari font 8 dengan baris
// digabung supaya ekor huruf tetap utuh dalam 7 baris.
const Glyph FONT7[] = {
  {'A', {"01110", "10001", "10001", "11111", "10001", "10001", "10001", ""}},
  {'B', {"11110", "10001", "10001", "11110", "10001", "10001", "11110", ""}},
  {'C', {"01110", "10001", "10000", "10000", "10000", "10001", "01110", ""}},
  {'D', {"11100", "10010", "10001", "10001", "10001", "10010", "11100", ""}},
  {'E', {"11111", "10000", "10000", "11110", "10000", "10000", "11111", ""}},
  {'F', {"11111", "10000", "10000", "11110", "10000", "10000", "10000", ""}},
  {'G', {"01110", "10001", "10000", "10111", "10001", "10001", "01111", ""}},
  {'H', {"10001", "10001", "10001", "11111", "10001", "10001", "10001", ""}},
  {'I', {"1", "1", "1", "1", "1", "1", "1", ""}},
  {'J', {"00111", "00010", "00010", "00010", "00010", "10010", "01100", ""}},
  {'K', {"10001", "10010", "10100", "11000", "10100", "10001", "10001", ""}},
  {'L', {"10000", "10000", "10000", "10000", "10000", "10000", "11111", ""}},
  {'M', {"1000001", "1100011", "1010101", "1001001", "1000001", "1000001", "1000001", ""}},
  {'N', {"10001", "11001", "10101", "10011", "10001", "10001", "10001", ""}},
  {'O', {"01110", "10001", "10001", "10001", "10001", "10001", "01110", ""}},
  {'P', {"11110", "10001", "10001", "11110", "10000", "10000", "10000", ""}},
  {'Q', {"01110", "10001", "10001", "10001", "10101", "01101", "00001", ""}},
  {'R', {"11110", "10001", "10001", "11110", "10100", "10001", "10001", ""}},
  {'S', {"01111", "10000", "10000", "01110", "00001", "00001", "11110", ""}},
  {'T', {"11111", "00100", "00100", "00100", "00100", "00100", "00100", ""}},
  {'U', {"10001", "10001", "10001", "10001", "10001", "10001", "01110", ""}},
  {'V', {"10001", "10001", "10001", "10001", "10001", "01010", "00100", ""}},
  {'W', {"1000001", "1000001", "1000001", "1001001", "1010101", "1000001", "1000001", ""}},
  {'X', {"10001", "10001", "01010", "00100", "00100", "10001", "10001", ""}},
  {'Y', {"10001", "10001", "01010", "00100", "00100", "00100", "00100", ""}},
  {'Z', {"11111", "00001", "00010", "00100", "01000", "10000", "11111", ""}},
  {'a', {"00000", "01110", "10001", "10001", "10001", "01111", "00000", ""}},
  {'b', {"10000", "11110", "10001", "10001", "10001", "11110", "00000", ""}},
  {'c', {"00000", "01110", "10001", "10000", "10000", "01110", "00000", ""}},
  {'d', {"00001", "01111", "10001", "10001", "10001", "01111", "00000", ""}},
  {'e', {"00000", "01110", "10001", "11111", "10000", "01110", "00000", ""}},
  {'f', {"0100", "0100", "1110", "0100", "0100", "0100", "0100", ""}},
  {'g', {"00000", "01111", "10001", "10001", "01111", "00001", "01110", ""}},
  {'h', {"10000", "11110", "10001", "10001", "10001", "10001", "00000", ""}},
  {'i', {"000", "010", "010", "010", "010", "010", "000", ""}},
  {'j', {"000", "001", "001", "001", "001", "001", "110", ""}},
  {'k', {"10000", "10010", "10100", "11000", "10100", "10010", "00000", ""}},
  {'l', {"010", "010", "010", "010", "010", "010", "011", ""}},
  {'m', {"0000000", "1101011", "1010101", "1010101", "1010101", "1010101", "0000000", ""}},
  {'n', {"00000", "11110", "10001", "10001", "10001", "10001", "00000", ""}},
  {'o', {"00000", "01110", "10001", "10001", "10001", "01110", "00000", ""}},
  {'p', {"00000", "11110", "10001", "10001", "11110", "10000", "10000", ""}},
  {'q', {"00000", "01111", "10001", "10001", "01111", "00001", "00001", ""}},
  {'r', {"00000", "10110", "11001", "10000", "10000", "10000", "00000", ""}},
  {'s', {"00000", "01111", "10000", "01110", "00001", "11110", "00000", ""}},
  {'t', {"00100", "01110", "00100", "00100", "00100", "00110", "00000", ""}},
  {'u', {"00000", "10001", "10001", "10001", "10001", "01111", "00000", ""}},
  {'v', {"00000", "10001", "10001", "10001", "10001", "01010", "00000", ""}},
  {'w', {"0000000", "1000001", "1000001", "1010101", "1101011", "0100010", "0000000", ""}},
  {'x', {"00000", "10001", "01010", "00100", "01010", "10001", "00000", ""}},
  {'y', {"00000", "10001", "10001", "01010", "00100", "00100", "01100", ""}},
  {'z', {"00000", "11111", "00010", "00100", "01000", "11111", "00000", ""}},
  {'0', {"01110", "10001", "10011", "10101", "11001", "10001", "01110", ""}},
  {'1', {"00100", "01100", "00100", "00100", "00100", "00100", "01110", ""}},
  {'2', {"01110", "10001", "00001", "00010", "00100", "10000", "11111", ""}},
  {'3', {"11110", "00001", "00001", "01110", "00001", "00001", "11110", ""}},
  {'4', {"00010", "00110", "01010", "10010", "11111", "00010", "00010", ""}},
  {'5', {"11111", "10000", "10000", "11110", "00001", "00001", "11110", ""}},
  {'6', {"01110", "10000", "10000", "11110", "10001", "10001", "01110", ""}},
  {'7', {"11111", "00001", "00010", "00100", "00100", "00100", "00100", ""}},
  {'8', {"01110", "10001", "10001", "01110", "10001", "10001", "01110", ""}},
  {'9', {"01110", "10001", "10001", "10001", "01111", "00001", "01110", ""}},
  {' ', {"000", "000", "000", "000", "000", "000", "000", ""}},
  {'.', {"0", "0", "0", "0", "0", "0", "1", ""}},
  {',', {"00", "00", "00", "00", "00", "01", "10", ""}},
  {'!', {"1", "1", "1", "1", "1", "0", "1", ""}},
  {'?', {"01110", "10001", "00001", "00010", "00100", "00000", "00100", ""}},
  {'-', {"000", "000", "000", "111", "000", "000", "000", ""}},
  {':', {"0", "0", "1", "0", "0", "0", "0", ""}},
  {';', {"00", "00", "01", "00", "00", "01", "10", ""}},
  {'/', {"00001", "00001", "00010", "00100", "01000", "10000", "00000", ""}},
  {'(', {"001", "010", "010", "010", "010", "010", "001", ""}},
  {')', {"100", "010", "010", "010", "010", "010", "100", ""}},
  {'\'', {"1", "1", "0", "0", "0", "0", "0", ""}},
  {'"', {"101", "101", "000", "000", "000", "000", "000", ""}},
  {'&', {"01100", "10010", "10100", "01000", "10101", "10001", "01110", ""}},
  {'+', {"000", "010", "010", "111", "010", "000", "000", ""}},
  {'%', {"11001", "11010", "00010", "00100", "01000", "10011", "00000", ""}},
  {'*', {"101", "010", "101", "000", "000", "000", "000", ""}},
  {'#', {"01010", "01010", "11111", "01010", "11111", "01010", "00000", ""}},
  {'=', {"000", "000", "111", "000", "111", "000", "000", ""}},
  {'<', {"001", "010", "100", "000", "100", "001", "000", ""}},
  {'>', {"100", "010", "001", "000", "001", "100", "000", ""}},
  {'_', {"000", "000", "000", "000", "000", "000", "111", ""}},
};
const int JUMLAH_FONT7 = sizeof(FONT7) / sizeof(FONT7[0]);


struct Baris {
  String teks;
  int lebar = 0;
  int offsetX = 0;
  bool jalan = false;
};

// Gambar langsung ke panel seperti versi sebelum jadwal yang sudah
// terbukti tenang di hardware (clearScreen + gambar ulang).
bool frameBaru[16][96];
bool frameLama[16][96];
bool framePertama = true;
void titikFrame(int x, int y) {
  if (x >= 0 && x < LEBAR_PANEL && y >= 0 && y < 16) {
    frameBaru[y][x] = true;
  }
}
// Kirim hanya piksel yang berubah ke panel, tanpa clearScreen,
// supaya tampilan tidak berkedip tiap gambar ulang.
void kirimFrame() {
  if (mutexPanel) xSemaphoreTake(mutexPanel, portMAX_DELAY);
  for (int y = 0; y < 16; y++) {
    for (int x = 0; x < LEBAR_PANEL; x++) {
      if (framePertama || frameBaru[y][x] != frameLama[y][x]) {
        dmd.writePixel(x, y, GRAPHICS_NORMAL, frameBaru[y][x]);
        frameLama[y][x] = frameBaru[y][x];
      }
      frameBaru[y][x] = false;
    }
  }
  framePertama = false;
  if (mutexPanel) xSemaphoreGive(mutexPanel);
}

Baris baris1;  // tingkat 1, tinggi 5, y = 1
Baris baris2;  // tingkat 2 Latin, tinggi 7, y = 8
Baris barisJumat;  // teks khusus 3 menit sesudah banner Jumat
String teksJumat = "SAATNYA SHOLAT JUM'AT, UNTUK KEKHUSYUAN BERSAMA "
                   "SILAHKAN HENINGKAN ATAU MATIKAN PONSEL";

// Teks Arab tingkat bawah: dirender browser HP pengurus menjadi
// peta piksel 7 baris (1 byte per kolom), disimpan di ESP32.
// Tampil bergantian dengan teks Latin/artinya di area yang sama.
String teksArab = "";
const int MAKS_LEBAR_ARAB = 1200;
uint8_t bitmapArab[MAKS_LEBAR_ARAB];
int lebarArab = 0;
unsigned long siklusBawahMulaiMs = 0;
int faseBawahTerakhir = -1;  // 0=Arab, 1=Latin
unsigned long langkahTerakhir = 0;

// ====== Jadwal sholat ======
// Zona waktu dipilih di halaman web: 7=WIB, 8=WITA/Singapura, 9=WIT.
int zonaWaktu = 7;
// Mode tingkat 1: 0=teks manual, 1=jadwal bergantian tiap 5 detik
// lalu waktu berikutnya + hitung mundur 30 detik, 2=sholat
// berikutnya + hitung mundur bergantian.
int modeJadwal = 1;
// Koreksi menit (ihtiyat) ditambahkan ke semua waktu kecuali Imsak
// (Imsak = Subuh - 10 menit). Bawaan 2 menit gaya Kemenag; untuk
// Singapura/MUIS biasanya 0. Bisa diubah di halaman web.
int koreksiMenit = 2;
const char* NAMA_SHOLAT[6] = {"Imsak", "Subuh", "Dzuhur",
                              "Ashar", "Maghrib", "Isya'"};
int menitSholat[6] = {-1, -1, -1, -1, -1, -1};  // menit sejak 00:00
int menitOtomatis[6] = {-1, -1, -1, -1, -1, -1};
bool manualAktif = false;       // centang pengaman jam manual
int manualMenit[6] = {-1,-1,-1,-1,-1,-1};  // -1 = ikut otomatis
int tanggalJadwalTerhitung = -1;  // kunci tanggal hasil hitungan
bool jadwalValid = false;

// Buzzer: jumlah beep per waktu (0 = mati), diatur di halaman web.
int beepSholat[6] = {5, 3, 3, 3, 3, 3};  // Imsak 5, lainnya 3
// Layar mati saat sholat: durasi menit (0 = fitur mati), khusus
// Jumat Dzuhur durasi tersendiri (0 = ikut durasi biasa).
int durasiMatiMenit = 15;
int durasiMatiJumatMenit = 60;
int beepIqomahDetik = 3;  // satu bunyi panjang iqomah (0 = mati)
int kunciBeepTerakhir = -1;    // tanggal*10+indeks yang sudah beep adzan
int kunciIqomahTerakhir = -1;  // tanggal*10+indeks yang sudah beep iqomah
bool pengamatanAwalSelesai = false;  // jangan beep susulan sesudah boot
unsigned long konfirmasiResetSampaiMs = 0;  // tampil WIFI RESET 5 detik
unsigned long bootDitekanSejakMs = 0;       // tahan tombol BOOT (GPIO0)

String bersihkanTeks(const String& masukan);
String escapeHtml(const String& masukan);
int delayDariLevel(int level);
const Glyph* cariGlyph(const Glyph* font, int jumlah, char c);
int lebarTeks(const String& teks, const Glyph* font, int jumlah);
void siapkanBaris(Baris& b, const Glyph* font, int jumlah);
void gambarBaris(const Baris& b, const Glyph* font, int jumlah, int tinggi, int yAwal);
void gambarFrame();
void kirimHalaman(const String& pesan);
void tanganiSimpan();
void tanganiTidakDitemukan();
void tanganiTesBuzzer();
void bunyikanBeep(int jumlah);
void periksaWaktuSholat();

// Scan panel di tugas tersendiri, BUKAN di interrupt timer:
// scanDisplayBySPI memakai transaksi SPI bermutex (antrean FreeRTOS)
// yang tidak boleh dipanggil dari ISR -- itulah penyebab abort
// xQueueGenericReceive yang membuat ESP32 restart acak.
void tugasScan(void* parameter) {
  (void)parameter;
  for (;;) {
    if (!scanBerhenti && mutexPanel &&
        xSemaphoreTake(mutexPanel, 0) == pdTRUE) {
      dmd.scanDisplayBySPI();
      xSemaphoreGive(mutexPanel);
    }
    vTaskDelay(1);  // scan tiap 1 ms, frame penuh 250x/detik
  }
}

int delayDariLevel(int level) {
  level = constrain(level, 1, 13);
  return delayPerLevel[level - 1];
}

// Huruf besar-kecil dipertahankan persis seperti input.
// Karakter yang tidak ada di font diganti spasi.
String bersihkanTeks(const String& masukan) {
  const char* didukung =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789 .,!?-:;/()'\"&+%*#=<>_";
  String hasil;
  hasil.reserve(masukan.length());

  for (unsigned int i = 0; i < masukan.length(); i++) {
    char c = masukan[i];
    bool boleh = false;
    for (const char* p = didukung; *p; p++) {
      if (*p == c) { boleh = true; break; }
    }
    if (boleh) {
      hasil += c;
    } else if (hasil.length() > 0 && hasil[hasil.length() - 1] != ' ') {
      hasil += ' ';
    }
  }

  hasil.trim();
  if ((int)hasil.length() > MAX_TEKS) {
    hasil = hasil.substring(0, MAX_TEKS);
    hasil.trim();
  }
  return hasil;
}

String escapeHtml(const String& masukan) {
  String hasil = masukan;
  hasil.replace("&", "&amp;");
  hasil.replace("<", "&lt;");
  hasil.replace(">", "&gt;");
  hasil.replace("\"", "&quot;");
  return hasil;
}

const Glyph* cariGlyph(const Glyph* font, int jumlah, char c) {
  for (int i = 0; i < jumlah; i++) {
    if (font[i].karakter == c) return &font[i];
  }
  return NULL;
}

int lebarTeks(const String& teks, const Glyph* font, int jumlah) {
  int lebar = 0;
  for (unsigned int i = 0; i < teks.length(); i++) {
    const Glyph* g = cariGlyph(font, jumlah, teks[i]);
    if (g) lebar += (int)strlen(g->baris[0]) + 1;  // +1 jarak antar huruf
  }
  if (lebar > 0) lebar--;  // huruf terakhir tidak perlu jarak
  return lebar;
}

void siapkanBaris(Baris& b, const Glyph* font, int jumlah) {
  b.lebar = lebarTeks(b.teks, font, jumlah);
  b.jalan = (b.lebar > LEBAR_TEKS);
  // Teks panjang masuk dari kanan; teks pendek diam di tengah area teks.
  b.offsetX = b.jalan ? LEBAR_TEKS : (LEBAR_TEKS - b.lebar) / 2;
}

void gambarBaris(const Baris& b, const Glyph* font, int jumlah, int tinggi, int yAwal) {
  int x = b.offsetX;
  for (unsigned int i = 0; i < b.teks.length(); i++) {
    const Glyph* g = cariGlyph(font, jumlah, b.teks[i]);
    if (!g) continue;
    int w = strlen(g->baris[0]);
    if (x + w >= 0 && x < LEBAR_TEKS) {
      for (int gy = 0; gy < tinggi; gy++) {
        for (int gx = 0; gx < w; gx++) {
          int px = x + gx;
          if (g->baris[gy][gx] == '1' && px >= 0 && px < LEBAR_TEKS) {
            titikFrame(X_TEKS + px, yAwal + gy);
          }
        }
      }
    }
    x += w + 1;
    if (x >= LEBAR_TEKS) break;  // sisanya di luar area teks
  }
}

// ====== Jam RTC (area kiri 35 LED) ======
int jamRTC = 0, menitRTC = 0, detikRTC = 0;
int tanggalRTC = 0, bulanRTC = 0, tahunRTC = 0;
bool rtcAda = false;
unsigned long bacaRtcTerakhir = 0;
int detikTampilTerakhir = -1;
int modeJamTerakhir = -1;

int bcdKeInt(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
uint8_t intKeBcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

bool bacaRTC() {
  Wire.beginTransmission(ALAMAT_RTC);
  Wire.write(0x00);
  if (Wire.endTransmission() != 0) { rtcAda = false; return false; }
  if (Wire.requestFrom(ALAMAT_RTC, 7) != 7) { rtcAda = false; return false; }
  uint8_t d = Wire.read();
  uint8_t m = Wire.read();
  uint8_t j = Wire.read();
  Wire.read();  // hari dalam seminggu, tidak ditampilkan
  uint8_t tgl = Wire.read();
  uint8_t bln = Wire.read();
  uint8_t thn = Wire.read();
  detikRTC = bcdKeInt(d & 0x7F);
  menitRTC = bcdKeInt(m & 0x7F);
  jamRTC = bcdKeInt(j & 0x3F);  // mode 24 jam
  tanggalRTC = bcdKeInt(tgl & 0x3F);
  bulanRTC = bcdKeInt(bln & 0x1F);  // bit 7 = abad pada DS3231
  tahunRTC = 2000 + bcdKeInt(thn);
  if (tanggalRTC < 1 || tanggalRTC > 31 || bulanRTC < 1 || bulanRTC > 12) {
    tanggalRTC = 0;
    bulanRTC = 0;
    tahunRTC = 0;
  }
  rtcAda = (jamRTC < 24 && menitRTC < 60 && detikRTC < 60);
  return rtcAda;
}

// Latitude/longitude tersimpan di EEPROM AT24C32 modul RTC.
// Format di alamat 0: "LL01" + double latitude + double longitude.
double latitudeTersimpan = 0;
double longitudeTersimpan = 0;
bool koordinatAda = false;

bool bacaKoordinatEEPROM() {
  Wire.beginTransmission(ALAMAT_EEPROM);
  Wire.write(0);
  Wire.write(0);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom(ALAMAT_EEPROM, 20) != 20) return false;
  char magic[4];
  for (int i = 0; i < 4; i++) magic[i] = Wire.read();
  double lat, lon;
  uint8_t* pLat = (uint8_t*)&lat;
  uint8_t* pLon = (uint8_t*)&lon;
  for (int i = 0; i < 8; i++) pLat[i] = Wire.read();
  for (int i = 0; i < 8; i++) pLon[i] = Wire.read();
  if (magic[0] != 'L' || magic[1] != 'L' ||
      magic[2] != '0' || magic[3] != '1') return false;
  if (lat < -90 || lat > 90 || lon < -180 || lon > 180) return false;
  latitudeTersimpan = lat;
  longitudeTersimpan = lon;
  koordinatAda = true;
  return true;
}

bool tulisKoordinatEEPROM(double lat, double lon) {
  Wire.beginTransmission(ALAMAT_EEPROM);
  Wire.write(0);
  Wire.write(0);
  Wire.write('L'); Wire.write('L'); Wire.write('0'); Wire.write('1');
  uint8_t* pLat = (uint8_t*)&lat;
  uint8_t* pLon = (uint8_t*)&lon;
  for (int i = 0; i < 8; i++) Wire.write(pLat[i]);
  for (int i = 0; i < 8; i++) Wire.write(pLon[i]);
  if (Wire.endTransmission() != 0) return false;
  delay(10);  // tunggu siklus tulis EEPROM selesai
  double latLama = latitudeTersimpan;
  double lonLama = longitudeTersimpan;
  bool adaLama = koordinatAda;
  if (!bacaKoordinatEEPROM()) return false;
  bool cocok = fabs(latitudeTersimpan - lat) < 0.0000001 &&
               fabs(longitudeTersimpan - lon) < 0.0000001;
  if (!cocok) {
    latitudeTersimpan = latLama;
    longitudeTersimpan = lonLama;
    koordinatAda = adaLama;
  }
  return cocok;
}

void titikJam(int x, int y) {
  if (x >= 0 && x < LEBAR_JAM && y >= 0 && y < 16) {
    titikFrame(x, y);
  }
}

void garisJam(float x0, float y0, float x1, float y1) {
  int langkah = 16;
  for (int i = 0; i <= langkah; i++) {
    float t = (float)i / langkah;
    titikJam((int)roundf(x0 + (x1 - x0) * t),
             (int)roundf(y0 + (y1 - y0) * t));
  }
}

void jarumJam(float sudutDerajat, float panjang) {
  float rad = (sudutDerajat - 90.0f) * 3.14159265f / 180.0f;
  garisJam(17.0f, 7.5f, 17.0f + panjang * cosf(rad),
           7.5f + panjang * sinf(rad));
}

void gambarJamAnalog() {
  // Tanda jam 12 titik di keliling.
  for (int i = 0; i < 12; i++) {
    float rad = (i * 30.0f - 90.0f) * 3.14159265f / 180.0f;
    titikJam((int)roundf(17.0f + 7.0f * cosf(rad)),
             (int)roundf(7.5f + 7.0f * sinf(rad)));
  }
  jarumJam(((jamRTC % 12) + menitRTC / 60.0f) * 30.0f, 4.0f);   // jam
  jarumJam((menitRTC + detikRTC / 60.0f) * 6.0f, 6.0f);          // menit
  jarumJam(detikRTC * 6.0f, 7.0f);                               // detik
  titikJam(16, 7);
  titikJam(17, 7);
  titikJam(16, 8);
  titikJam(17, 8);
}

void gambarAngkaJam(char c, int xAwal, int yAwal) {
  const Glyph* g = cariGlyph(FONT8, JUMLAH_FONT8, c);
  if (!g) return;
  int w = strlen(g->baris[0]);
  for (int gy = 0; gy < 8; gy++) {
    for (int gx = 0; gx < w; gx++) {
      if (g->baris[gy][gx] == '1') titikJam(xAwal + gx, yAwal + gy);
    }
  }
}

// Angka sempit 3x5 untuk tanggal dd.mm.yyyy. Titik lebar 1 LED,
// jadi total 8 angka x 4 + 2 titik x 2 - 1 = 35 LED, pas di area
// jam 35. Indeks 0-9 angka, 10 = titik.
const char* ANGKA_TANGGAL[11][5] = {
  {"010", "101", "101", "101", "010"},  // 0
  {"010", "110", "010", "010", "111"},  // 1
  {"110", "001", "010", "100", "111"},  // 2
  {"110", "001", "010", "001", "110"},  // 3
  {"101", "101", "111", "001", "001"},  // 4
  {"111", "100", "110", "001", "110"},  // 5
  {"011", "100", "110", "101", "010"},  // 6
  {"111", "001", "010", "010", "010"},  // 7
  {"010", "101", "010", "101", "010"},  // 8
  {"010", "101", "011", "001", "110"},  // 9
  {"0", "0", "0", "0", "1"}             // .
};

void gambarKarakterTanggal(int indeks, int xAwal, int yAwal) {
  if (indeks < 0 || indeks > 10) return;
  int lebarKarakter = (indeks == 10) ? 1 : 3;  // titik hanya 1 LED
  for (int gy = 0; gy < 5; gy++) {
    for (int gx = 0; gx < lebarKarakter; gx++) {
      if (ANGKA_TANGGAL[indeks][gy][gx] == '1') {
        titikJam(xAwal + gx, yAwal + gy);
      }
    }
  }
}

void gambarTanggalJamDigital() {
  // Tingkat 1 (y=1..5): tanggal dd.mm.yyyy, lebar 35, mulai x=0.
  int isi[10] = {tanggalRTC / 10, tanggalRTC % 10, 10,
                 bulanRTC / 10, bulanRTC % 10, 10,
                 (tahunRTC / 1000) % 10, (tahunRTC / 100) % 10,
                 (tahunRTC / 10) % 10, tahunRTC % 10};
  int xTanggal = 0;
  for (int i = 0; i < 10; i++) {
    gambarKarakterTanggal(isi[i], xTanggal, 1);
    xTanggal += (isi[i] == 10 ? 2 : 4);  // titik 1 LED + 1 jarak
  }
  // Tingkat 2 (y=7..14): jam HH:MM font 8 LED, lebar 25, di tengah
  // area 35 sehingga mulai x=5. Titik dua berkedip tiap detik.
  gambarAngkaJam('0' + jamRTC / 10, 5, 7);
  gambarAngkaJam('0' + jamRTC % 10, 11, 7);
  if (detikRTC % 2 == 0) {
    gambarAngkaJam(':', 17, 7);
  }
  gambarAngkaJam('0' + menitRTC / 10, 19, 7);
  gambarAngkaJam('0' + menitRTC % 10, 25, 7);
}

void gambarJam() {
  if (!rtcAda) {
    gambarAngkaJam('?', 15, 4);
    return;
  }
  gambarTanggalJamDigital();  // analog dihilangkan, digital terus
}


// ====== Perhitungan jadwal sholat (astronomi, tanpa internet) ======
// Metode: Subuh matahari 20 derajat di bawah ufuk, Isya' 18 derajat
// (Kemenag RI dan MUIS Singapura sama), Ashar Syafi'i (bayangan sama
// panjang dengan benda + bayangan tengah hari), Maghrib matahari
// terbenam, Imsak = Subuh - 10 menit. Bahan: tanggal RTC,
// latitude/longitude EEPROM, zona waktu pilihan web.
double derajatKeRad(double d) { return d * 3.141592653589793 / 180.0; }
double radKeDerajat(double r) { return r * 180.0 / 3.141592653589793; }
double putar360(double a) {
  a = fmod(a, 360.0);
  return a < 0 ? a + 360.0 : a;
}

double hariJulian(int tahun, int bulan, int tanggal) {
  if (bulan <= 2) { tahun--; bulan += 12; }
  int a = tahun / 100;
  int b = 2 - a + a / 4;
  return (int)(365.25 * (tahun + 4716)) +
         (int)(30.6001 * (bulan + 1)) + tanggal + b - 1524.5;
}

// Selisih jam dari tengah hari matahari sampai matahari mencapai
// ketinggian tertentu (derajat, negatif = di bawah ufuk).
double sudutJam(double latitude, double deklinasi, double ketinggian) {
  double c = (sin(derajatKeRad(ketinggian)) -
              sin(derajatKeRad(latitude)) * sin(derajatKeRad(deklinasi))) /
             (cos(derajatKeRad(latitude)) * cos(derajatKeRad(deklinasi)));
  if (c < -1) c = -1;
  if (c > 1) c = 1;
  return radKeDerajat(acos(c)) / 15.0;
}

int bulatkanMenit(double jamDesimal, int koreksi) {
  int menit = (int)ceil(jamDesimal * 60.0) + koreksi;
  menit %= 1440;
  if (menit < 0) menit += 1440;
  return menit;
}

void hitungJadwalSholat() {
  jadwalValid = false;
  if (!rtcAda || !koordinatAda || tanggalRTC < 1) return;
  int kunci = tahunRTC * 10000 + bulanRTC * 100 + tanggalRTC;
  if (kunci == tanggalJadwalTerhitung && menitSholat[0] >= 0) {
    jadwalValid = true;
    return;
  }
  double jd = hariJulian(tahunRTC, bulanRTC, tanggalRTC) -
              longitudeTersimpan / 360.0;
  double d = jd - 2451545.0;
  double g = putar360(357.529 + 0.98560028 * d);
  double q = putar360(280.459 + 0.98564736 * d);
  double l = putar360(q + 1.915 * sin(derajatKeRad(g)) +
                      0.020 * sin(derajatKeRad(2 * g)));
  double e = 23.439 - 0.00000036 * d;
  double ra = radKeDerajat(atan2(cos(derajatKeRad(e)) *
                                 sin(derajatKeRad(l)),
                                 cos(derajatKeRad(l)))) / 15.0;
  ra = fmod(ra, 24.0);
  if (ra < 0) ra += 24.0;
  double deklinasi = radKeDerajat(asin(sin(derajatKeRad(e)) *
                                       sin(derajatKeRad(l))));
  double perataWaktu = q / 15.0 - ra;
  if (perataWaktu > 12) perataWaktu -= 24;
  double tengahHari = 12.0 + zonaWaktu - longitudeTersimpan / 15.0 -
                      perataWaktu;

  double subuh = tengahHari - sudutJam(latitudeTersimpan, deklinasi, -20);
  double maghrib = tengahHari +
                   sudutJam(latitudeTersimpan, deklinasi, -0.833);
  double isya = tengahHari + sudutJam(latitudeTersimpan, deklinasi, -18);
  double ketinggianAshar = radKeDerajat(atan(
      1.0 / (1.0 + tan(derajatKeRad(fabs(latitudeTersimpan - deklinasi))))));
  double ashar = tengahHari +
                 sudutJam(latitudeTersimpan, deklinasi, ketinggianAshar);

  menitSholat[1] = bulatkanMenit(subuh, koreksiMenit);
  menitSholat[0] = menitSholat[1] - 10;  // Imsak
  if (menitSholat[0] < 0) menitSholat[0] += 1440;
  menitSholat[2] = bulatkanMenit(tengahHari, koreksiMenit);
  menitSholat[3] = bulatkanMenit(ashar, koreksiMenit);
  menitSholat[4] = bulatkanMenit(maghrib, koreksiMenit);
  menitSholat[5] = bulatkanMenit(isya, koreksiMenit);
  for (int i = 0; i < 6; i++) {
    menitOtomatis[i] = menitSholat[i];
    if (manualAktif && manualMenit[i] >= 0) {
      menitSholat[i] = manualMenit[i];
    }
  }
  tanggalJadwalTerhitung = kunci;
  jadwalValid = true;
}

String formatMenit(int menit) {
  char buf[6];
  snprintf(buf, sizeof(buf), "%02d:%02d", menit / 60, menit % 60);
  return String(buf);
}

int lebarTeks5(const char* teks) {
  int lebar = 0;
  for (int i = 0; teks[i]; i++) {
    const Glyph* g = cariGlyph(FONT5, JUMLAH_FONT5, teks[i]);
    if (g) lebar += (int)strlen(g->baris[0]) + 1;
  }
  return lebar > 0 ? lebar - 1 : 0;
}

void gambarTeks5(const char* teks, int xAwal, int yAwal) {
  int x = xAwal;
  for (int i = 0; teks[i]; i++) {
    const Glyph* g = cariGlyph(FONT5, JUMLAH_FONT5, teks[i]);
    if (!g) continue;
    int w = strlen(g->baris[0]);
    for (int gy = 0; gy < 5; gy++) {
      for (int gx = 0; gx < w; gx++) {
        int px = x + gx;
        if (g->baris[gy][gx] == '1' && px >= 0 && px < LEBAR_TEKS) {
          titikFrame(X_TEKS + px, yAwal + gy);
        }
      }
    }
    x += w + 1;
  }
}

// Tingkat 1 jadwal: nama rata kiri menempel garis pemisah, jam rata
// kanan menempel tepi panel.
void gambarJadwalTingkat1() {
  hitungJadwalSholat();
  if (!jadwalValid) {
    gambarTeks5(koordinatAda ? "RTC?" : "Lat/Lon?", 0, 1);
    return;
  }
  int indeks = 0;
  char kanan[10];
  if (modeJadwal == 2) {
    // Sholat berikutnya; bergantian nama+jam dan hitung mundur.
    int sekarangDetik = jamRTC * 3600 + menitRTC * 60 + detikRTC;
    indeks = 0;
    int selisih = -1;
    for (int i = 0; i < 6; i++) {
      int s = menitSholat[i] * 60 - sekarangDetik;
      if (s > 0 && (selisih < 0 || s < selisih)) {
        selisih = s;
        indeks = i;
      }
    }
    if (selisih < 0) {  // sudah lewat Isya', berikutnya Imsak besok
      indeks = 0;
      selisih = menitSholat[0] * 60 + 86400 - sekarangDetik;
    }
    if ((millis() / 5000) % 2 == 0) {
      snprintf(kanan, sizeof(kanan), "%02d:%02d",
               menitSholat[indeks] / 60, menitSholat[indeks] % 60);
    } else {
      // Format pendek supaya muat di samping nama terpanjang
      // (Maghrib 34 LED): di atas 1 jam "-H:MM", di bawah 1 jam
      // "-MM:SS" yang detiknya bergerak.
      if (selisih >= 3600) {
        snprintf(kanan, sizeof(kanan), "-%d:%02d", selisih / 3600,
                 (selisih % 3600) / 60);
      } else {
        snprintf(kanan, sizeof(kanan), "-%02d:%02d", selisih / 60,
                 selisih % 60);
      }
    }
  } else {
    // Putaran 60 detik: enam jadwal masing-masing 5 detik, lalu
    // nama waktu berikutnya + hitung mundur selama 30 detik.
    int tahap = (int)((millis() / 5000) % 12);
    if (tahap < 6) {
      indeks = tahap;
      snprintf(kanan, sizeof(kanan), "%02d:%02d",
               menitSholat[indeks] / 60, menitSholat[indeks] % 60);
    } else {
      int sekarangDetik = jamRTC * 3600 + menitRTC * 60 + detikRTC;
      indeks = 0;
      int selisih = -1;
      for (int i = 0; i < 6; i++) {
        int d = menitSholat[i] * 60 - sekarangDetik;
        if (d > 0 && (selisih < 0 || d < selisih)) {
          selisih = d;
          indeks = i;
        }
      }
      if (selisih < 0) {  // lewat Isya', berikutnya Imsak besok
        indeks = 0;
        selisih = menitSholat[0] * 60 + 86400 - sekarangDetik;
      }
      if (selisih >= 3600) {
        snprintf(kanan, sizeof(kanan), "-%d:%02d", selisih / 3600,
                 (selisih % 3600) / 60);
      } else {
        snprintf(kanan, sizeof(kanan), "-%02d:%02d", selisih / 60,
                 selisih % 60);
      }
    }
  }
  gambarTeks5(NAMA_SHOLAT[indeks], 0, 1);
  gambarTeks5(kanan, LEBAR_TEKS - lebarTeks5(kanan), 1);
}

// Hari dalam seminggu dari tanggal: 0=Minggu .. 5=Jumat, 6=Sabtu.
int hariDalamSeminggu() {
  static const int geserBulan[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  int y = tahunRTC - (bulanRTC < 3 ? 1 : 0);
  return (y + y / 4 - y / 100 + y / 400 +
          geserBulan[bulanRTC - 1] + tanggalRTC) % 7;
}

// Beep tidak memblokir loop: pola dijalankan bertahap supaya
// tampilan panel tidak berhenti (pause) selama beep bunyi.
int beepSisa = 0;
bool beepSedangHidup = false;
unsigned long beepSampaiMs = 0;
int beepHidupMs = 2000;
int beepMatiMs = 1000;
void bunyikanBeep(int jumlah) {
  if (jumlah <= 0) return;
  beepSisa = jumlah;
  beepHidupMs = 2000; beepMatiMs = 1000;
  beepSedangHidup = true;
  digitalWrite(PIN_BUZZER, HIGH);
  beepSampaiMs = millis() + beepHidupMs;
}
void bunyikanBeepPanjang(int detik) {
  if (detik <= 0) return;
  beepSisa = 1;
  beepHidupMs = detik * 1000; beepMatiMs = 0;
  beepSedangHidup = true;
  digitalWrite(PIN_BUZZER, HIGH);
  beepSampaiMs = millis() + beepHidupMs;
}
void perbaruiBuzzer() {
  if (beepSisa <= 0) return;
  if ((long)(millis() - beepSampaiMs) < 0) return;
  if (beepSedangHidup) {
    digitalWrite(PIN_BUZZER, LOW);
    beepSedangHidup = false;
    beepSisa--;
    if (beepSisa > 0) beepSampaiMs = millis() + beepMatiMs;
  } else {
    beepSedangHidup = true;
    digitalWrite(PIN_BUZZER, HIGH);
    beepSampaiMs = millis() + beepHidupMs;
  }
}

// Fase sesudah waktu sholat masuk, dihitung dari jam RTC supaya
// listrik padam di tengah fase dilanjutkan dengan benar:
// 0 normal, 1 banner adzan (menit 0-1), 2 iqomah hitung mundur
// (menit 1-8), 3 teks Jumat (menit 1-4), 4 layar mati.
int faseSholat = 0;
int indeksFaseSholat = -1;
int sisaIqomahDetik = 0;

bool jumatDzuhur(int i) {
  return i == 2 && hariDalamSeminggu() == 5;
}

void hitungFaseSholat() {
  faseSholat = 0; indeksFaseSholat = -1; sisaIqomahDetik = 0;
  if (!rtcAda || !jadwalValid) return;
  int sekarang = jamRTC * 3600 + menitRTC * 60 + detikRTC;
  for (int i = 1; i < 6; i++) {
    int lewat = sekarang - menitSholat[i] * 60;
    if (lewat < 0) continue;
    if (lewat < 60) {
      faseSholat = 1; indeksFaseSholat = i; return;
    }
    if (jumatDzuhur(i)) {
      int durasi = durasiMatiJumatMenit > 0 ? durasiMatiJumatMenit
                                            : durasiMatiMenit;
      if (lewat < 240) { faseSholat = 3; indeksFaseSholat = i; return; }
      if (durasi > 0 && lewat < 240 + durasi * 60) {
        faseSholat = 4; indeksFaseSholat = i; return;
      }
    } else {
      if (lewat < 480) {
        faseSholat = 2; indeksFaseSholat = i;
        sisaIqomahDetik = 480 - lewat; return;
      }
      if (durasiMatiMenit > 0 && lewat < 480 + durasiMatiMenit * 60) {
        faseSholat = 4; indeksFaseSholat = i; return;
      }
    }
  }
}

// Dipanggil tiap pembacaan RTC: beep adzan tepat saat waktu masuk,
// beep panjang iqomah saat hitung mundur habis. Sesudah boot atau
// jam RTC diatur manual tidak ada beep susulan; fase tampilan
// tetap mengikuti jam RTC.
void periksaWaktuSholat() {
  if (!rtcAda) return;
  hitungJadwalSholat();
  if (!jadwalValid) return;
  int sekarang = jamRTC * 3600 + menitRTC * 60 + detikRTC;
  int kunciTanggal = tahunRTC * 10000 + bulanRTC * 100 + tanggalRTC;
  if (!pengamatanAwalSelesai) {
    for (int i = 0; i < 6; i++) {
      int lewat = sekarang - menitSholat[i] * 60;
      if (lewat >= 0 && lewat < 3600) {
        kunciBeepTerakhir = kunciTanggal * 10 + i;
        kunciIqomahTerakhir = kunciTanggal * 10 + i;
      }
    }
    pengamatanAwalSelesai = true;
    hitungFaseSholat();
    return;
  }
  for (int i = 0; i < 6; i++) {
    int lewat = sekarang - menitSholat[i] * 60;
    int kunci = kunciTanggal * 10 + i;
    if (lewat >= 0 && lewat < 5 && kunciBeepTerakhir != kunci) {
      kunciBeepTerakhir = kunci;
      if (beepSholat[i] > 0) bunyikanBeep(beepSholat[i]);
    }
    if (i >= 1 && !jumatDzuhur(i) && lewat >= 480 && lewat < 485 &&
        kunciIqomahTerakhir != kunci) {
      kunciIqomahTerakhir = kunci;
      bunyikanBeepPanjang(beepIqomahDetik);
    }
  }
  hitungFaseSholat();
}

bool sedangLayarMati() {
  hitungFaseSholat();
  return faseSholat == 4;
}

// Font sempit 5 LED khusus banner SAATNYA ADZAN.
struct GlyphSempit { char karakter; const char* baris[5]; };
const GlyphSempit FONT_SEMPIT[] = {
  {'S', {"111","100","111","001","111"}},
  {'A', {"010","101","111","101","101"}},
  {'T', {"111","010","010","010","010"}},
  {'N', {"101","111","111","101","101"}},
  {'Y', {"101","101","010","010","010"}},
  {'D', {"110","101","101","101","110"}},
  {'Z', {"111","001","010","100","111"}},
  {' ', {"00","00","00","00","00"}},
};
int lebarSempit(const String& teks) {
  int lebar = 0;
  for (unsigned int i = 0; i < teks.length(); i++) {
    for (auto& g : FONT_SEMPIT) if (g.karakter == teks[i]) {
      lebar += strlen(g.baris[0]) + 1; break;
    }
  }
  return lebar > 0 ? lebar - 1 : 0;
}
void gambarSempit(const String& teks, int xAwal, int yAwal) {
  int x = xAwal;
  for (unsigned int i = 0; i < teks.length(); i++) {
    for (auto& g : FONT_SEMPIT) if (g.karakter == teks[i]) {
      for (int y = 0; y < 5; y++)
        for (int j = 0; g.baris[y][j]; j++)
          if (g.baris[y][j] == '1') titikFrame(x + j, yAwal + y);
      x += strlen(g.baris[0]) + 1; break;
    }
  }
}
void gambarTengahKanan(const String& teks, const Glyph* font,
                       int jumlah, int tinggi, int yAwal) {
  int lebar = lebarTeks(teks, font, jumlah);
  int x = X_TEKS + (LEBAR_TEKS - lebar) / 2;
  for (unsigned int i = 0; i < teks.length(); i++) {
    const Glyph* g = cariGlyph(font, jumlah, teks[i]);
    if (!g) continue;
    int w = 0;
    for (int y = 0; y < tinggi; y++) w = max(w, (int)strlen(g->baris[y]));
    for (int y = 0; y < tinggi; y++)
      for (int j = 0; g->baris[y][j]; j++)
        if (g->baris[y][j] == '1') titikFrame(x + j, yAwal + y);
    x += w + 1;
  }
}
String namaBanner() {
  if (jumatDzuhur(indeksFaseSholat)) return "JUM'AT";
  String nama = NAMA_SHOLAT[indeksFaseSholat];
  nama.toUpperCase();
  return nama;
}

// Lama tampil satu fase tingkat bawah (ms): teks muat diam 5
// detik; teks berjalan sampai selesai plus jeda 2 detik.
unsigned long durasiFaseBawah(int lebar) {
  if (lebar <= LEBAR_TEKS) return 5000;
  return (unsigned long)(lebar + LEBAR_TEKS) *
             (unsigned long)delayDariLevel(levelKecepatan) + 2000;
}

// Fase tingkat bawah sekarang: 0=Arab, 1=Latin. Bila salah satu
// kosong, yang ada saja yang tampil.
int faseBawahSekarang() {
  if (lebarArab <= 0) return 1;
  if (baris2.teks.length() == 0) return 0;
  unsigned long durArab = durasiFaseBawah(lebarArab);
  unsigned long durLatin = durasiFaseBawah(baris2.lebar);
  unsigned long t = (millis() - siklusBawahMulaiMs) % (durArab + durLatin);
  return t < durArab ? 0 : 1;
}

void gambarArabBawah() {
  int offset;
  if (lebarArab <= LEBAR_TEKS) {
    offset = (LEBAR_TEKS - lebarArab) / 2;  // diam di tengah
  } else {
    // Arab dibaca kanan ke kiri: mulai rata kanan, lalu bergeser
    // ke kanan membuka bagian kiri teks sampai habis.
    unsigned long durArab = durasiFaseBawah(lebarArab);
    unsigned long t = (millis() - siklusBawahMulaiMs) % durArab;
    long langkah = (long)(t / (unsigned long)delayDariLevel(levelKecepatan));
    long maksLangkah = lebarArab - LEBAR_TEKS + 20;
    if (langkah > maksLangkah) langkah = maksLangkah;
    offset = (int)(LEBAR_TEKS - lebarArab + langkah);
  }
  for (int x = 0; x < lebarArab; x++) {
    int px = offset + x;
    if (px < 0 || px >= LEBAR_TEKS) continue;
    uint8_t kolom = bitmapArab[x];
    for (int y = 0; y < 7; y++) {
      if (kolom & (1 << y)) titikFrame(X_TEKS + px, 8 + y);
    }
  }
}

void gambarFrameIsi() {
  if ((long)(konfirmasiResetSampaiMs - millis()) > 0) {
    // Konfirmasi reset WiFi memakai seluruh lebar panel.
    String atas = "WIFI RESET";
    gambarTengahKanan(atas, FONT5, JUMLAH_FONT5, 5, 1);
    // geser ke tengah panel penuh: gambar ulang manual di bawah
    int lebarAtas = lebarTeks(atas, FONT5, JUMLAH_FONT5);
    int x = (LEBAR_PANEL - lebarAtas) / 2;
    for (unsigned int i = 0; i < atas.length(); i++) {
      const Glyph* g = cariGlyph(FONT5, JUMLAH_FONT5, atas[i]);
      if (!g) continue;
      int w = 0;
      for (int y = 0; y < 5; y++) w = max(w, (int)strlen(g->baris[y]));
      for (int y = 0; y < 5; y++)
        for (int j = 0; g->baris[y][j]; j++)
          if (g->baris[y][j] == '1') titikFrame(x + j, 1 + y);
      x += w + 1;
    }
    String bawah = "JWS_SMKN1_TB";
    int lebarBawah = lebarTeks(bawah, FONT7, JUMLAH_FONT7);
    x = (LEBAR_PANEL - lebarBawah) / 2;
    for (unsigned int i = 0; i < bawah.length(); i++) {
      const Glyph* g = cariGlyph(FONT7, JUMLAH_FONT7, bawah[i]);
      if (!g) continue;
      int w = 0;
      for (int y = 0; y < 7; y++) w = max(w, (int)strlen(g->baris[y]));
      for (int y = 0; y < 7; y++)
        for (int j = 0; g->baris[y][j]; j++)
          if (g->baris[y][j] == '1') titikFrame(x + j, 8 + y);
      x += w + 1;
    }
    return;
  }
  if (sedangLayarMati()) {
    if ((millis() / 1000) % 2 == 0) {
      titikFrame(LEBAR_PANEL - 2, 14);
      titikFrame(LEBAR_PANEL - 1, 14);
      titikFrame(LEBAR_PANEL - 2, 15);
      titikFrame(LEBAR_PANEL - 1, 15);
    }
    return;
  }
  gambarJam();
  for (int y = 0; y < 16; y++) titikFrame(X_GARIS, y);
  if (faseSholat == 1) {
    // Banner adzan 1 menit.
    String atas = "SAATNYA ADZAN";
    gambarSempit(atas, X_TEKS + (LEBAR_TEKS - lebarSempit(atas)) / 2, 1);
    gambarTengahKanan(namaBanner(), FONT7, JUMLAH_FONT7, 7, 8);
    return;
  }
  if (faseSholat == 2) {
    // Iqomah: IQOMAH rata kiri, hitung mundur rata kanan, 7 LED.
    gambarTengahKanan("IQOMAH", FONT7, JUMLAH_FONT7, 7, 5);
    // gambarTengahKanan menengahkan; gambar ulang rata kiri/kanan:
    gambarJam();
    for (int y = 0; y < 16; y++) titikFrame(X_GARIS, y);
    String kiri = "IQOMAH";
    int x = X_TEKS;
    for (unsigned int i = 0; i < kiri.length(); i++) {
      const Glyph* g = cariGlyph(FONT7, JUMLAH_FONT7, kiri[i]);
      if (!g) continue;
      int w = 0;
      for (int y = 0; y < 7; y++) w = max(w, (int)strlen(g->baris[y]));
      for (int y = 0; y < 7; y++)
        for (int j = 0; g->baris[y][j]; j++)
          if (g->baris[y][j] == '1') titikFrame(x + j, 5 + y);
      x += w + 1;
    }
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", sisaIqomahDetik / 60,
             sisaIqomahDetik % 60);
    String kanan = buf;
    x = LEBAR_PANEL - lebarTeks(kanan, FONT7, JUMLAH_FONT7);
    for (unsigned int i = 0; i < kanan.length(); i++) {
      const Glyph* g = cariGlyph(FONT7, JUMLAH_FONT7, kanan[i]);
      if (!g) continue;
      int w = 0;
      for (int y = 0; y < 7; y++) w = max(w, (int)strlen(g->baris[y]));
      for (int y = 0; y < 7; y++)
        for (int j = 0; g->baris[y][j]; j++)
          if (g->baris[y][j] == '1') titikFrame(x + j, 5 + y);
      x += w + 1;
    }
    return;
  }
  if (modeJadwal == 0) {
    gambarBaris(baris1, FONT5, JUMLAH_FONT5, 5, 1);
  } else {
    gambarJadwalTingkat1();
  }
  if (faseSholat == 3) {
    gambarBaris(barisJumat, FONT7, JUMLAH_FONT7, 7, 8);
  } else if (faseBawahSekarang() == 0) {
    gambarArabBawah();
  } else {
    gambarBaris(baris2, FONT7, JUMLAH_FONT7, 7, 8);
  }
}

void gambarFrame() {
  gambarFrameIsi();
  kirimFrame();
}

void kirimHalaman(const String& pesan) {
  String html;
  html.reserve(6400);
  html += "<!DOCTYPE html><html lang=\"id\"><head>";
  html += "<meta charset=\"utf-8\">";
  html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">";
  html += "<title>Running Text 2 Tingkat</title>";
  html += "<style>";
  html += "body{font-family:sans-serif;margin:0;padding:20px;background:#111;color:#eee}";
  html += ".kotak{max-width:480px;margin:0 auto}";
  html += "h2{margin:0 0 4px}";
  html += "p.kecil{color:#aaa;font-size:14px;margin:0 0 20px}";
  html += "label{display:block;margin:18px 0 6px;font-weight:bold}";
  html += "input[type=text],input[type=password],input[type=date],input[type=time],input[type=number],select{width:100%;box-sizing:border-box;padding:12px;font-size:18px;background:#fff;color:#000;";
  html += "border:1px solid #444;border-radius:8px;background:#222;color:#fff}";
  html += "input[type=range]{width:100%}";
  html += ".ujung{display:flex;justify-content:space-between;color:#aaa;font-size:13px}";
  html += "button{width:100%;margin-top:24px;padding:14px;font-size:17px;font-weight:bold;";
  html += "border:0;border-radius:8px;background:#e33;color:#fff}";
  html += ".opsional{margin-top:26px;padding:14px;border:1px dashed #555;border-radius:8px}";
  html += ".opsional h3{margin:0 0 4px}";
  html += ".centang{display:flex;gap:10px;align-items:flex-start;font-weight:normal}";
  html += ".centang input{width:22px;height:22px;margin-top:2px}";
  html += ".pesan{background:#173d1d;border:1px solid #2e7d32;padding:12px;";
  html += "border-radius:8px;margin-top:18px}";
  html += "</style></head><body><div class=\"kotak\">";
  html += "<h2>Running Text 2 Tingkat</h2>";
  html += "<p class=\"kecil\">Huruf besar-kecil tampil persis seperti yang diketik.</p>";

  if (pesan.length() > 0) {
    html += "<div class=\"pesan\">" + escapeHtml(pesan) + "</div>";
  }

  html += "<form action=\"/simpan\" method=\"post\" onsubmit=\"renderArab()\">";
  // Kolom teks tingkat 1 disembunyikan selama mode jadwal aktif;
  // hanya muncul bila mode manual dipilih di bawah.
  html += "<div id=\"kotakTeks1\"";
  if (modeJadwal != 0) html += " style=\"display:none\"";
  html += ">";
  html += "<label for=\"teks1\">Teks tingkat 1 (kecil, 5 LED)</label>";
  html += "<input type=\"text\" id=\"teks1\" name=\"teks1\" maxlength=\"700\" value=\"";
  html += escapeHtml(baris1.teks);
  html += "\"></div>";
  html += "<label for=\"teksArab\">Kolom 1: Teks Arab (tingkat bawah, 8 LED)</label>";
  html += "<input type=\"text\" id=\"teksArab\" name=\"teksArab\" dir=\"rtl\" maxlength=\"300\" value=\"";
  html += escapeHtml(teksArab);
  html += "\" oninput=\"renderArab()\">";
  html += "<canvas id=\"pratinjauArab\" width=\"464\" height=\"64\" ";
  html += "style=\"width:100%;background:#000;border:1px solid #444;border-radius:8px\"></canvas>";
  html += "<p class=\"kecil\">Tempel teks Arab dari internet (harakat dibuang ";
  html += "persis seperti tampil di panel. Kosongkan bila tidak dipakai.</p>";
  html += "<input type=\"hidden\" id=\"bitmapArab\" name=\"bitmapArab\">";
  html += "<label for=\"teks2\">Kolom 2: Teks Latin / arti (tingkat bawah, 8 LED)</label>";
  html += "<input type=\"text\" id=\"teks2\" name=\"teks2\" maxlength=\"700\" value=\"";
  html += escapeHtml(baris2.teks);
  html += "\">";
  html += "<label for=\"level\">Kecepatan scroll: ";
  html += "<span id=\"nilaiLevel\">" + String(levelKecepatan) + "</span>/13</label>";
  html += "<input type=\"range\" id=\"level\" name=\"level\" min=\"1\" max=\"13\" step=\"1\" value=\"";
  html += String(levelKecepatan);
  html += "\" oninput=\"document.getElementById('nilaiLevel').textContent=this.value\">";
  html += "<div class=\"ujung\"><span>Lambat</span><span>Cepat</span></div>";
  html += "<div class=\"opsional\">";
  html += "<h3>Opsional: Jam &amp; Tanggal RTC</h3>";
  html += "<p class=\"kecil\">Terisi otomatis dari perangkat ini. RTC punya baterai ";
  html += "sendiri, jadi kolom ini hanya dikirim bila dicentang.</p>";
  html += "<label for=\"tanggalRtc\">Tanggal</label>";
  html += "<input type=\"date\" id=\"tanggalRtc\" name=\"tanggalRtc\">";
  html += "<label for=\"jamRtc\">Jam</label>";
  html += "<input type=\"time\" id=\"jamRtc\" name=\"jamRtc\" step=\"1\">";
  html += "<label class=\"centang\"><input type=\"checkbox\" name=\"kirimJam\" value=\"1\">";
  html += "<span>Kirim jam &amp; tanggal ini ke RTC saat Simpan ditekan</span></label>";
  html += "<label for=\"latitude\">Latitude</label>";
  html += "<input type=\"number\" id=\"latitude\" name=\"latitude\" step=\"any\" ";
  html += "min=\"-90\" max=\"90\" placeholder=\"contoh -1.850000\" value=\"";
  if (koordinatAda) html += String(latitudeTersimpan, 6);
  html += "\">";
  html += "<label for=\"longitude\">Longitude</label>";
  html += "<input type=\"number\" id=\"longitude\" name=\"longitude\" step=\"any\" ";
  html += "min=\"-180\" max=\"180\" placeholder=\"contoh 109.970000\" value=\"";
  if (koordinatAda) html += String(longitudeTersimpan, 6);
  html += "\">";
  html += "<p class=\"kecil\">Latitude/longitude tersimpan permanen di EEPROM ";
  html += "modul RTC. Kosongkan keduanya bila tidak ingin mengubah.</p>";
  html += "<h3 style=\"margin-top:22px\">WiFi Running Text</h3>";
  html += "<label for=\"ssidWifi\">SSID WiFi</label>";
  html += "<input type=\"text\" id=\"ssidWifi\" name=\"ssidWifi\" maxlength=\"32\" value=\"";
  html += escapeHtml(ssidWifi);
  html += "\">";
  html += "<label for=\"passwordWifi\">Password WiFi baru</label>";
  html += "<input type=\"password\" id=\"passwordWifi\" name=\"passwordWifi\" ";
  html += "maxlength=\"63\" autocomplete=\"new-password\" ";
  html += "placeholder=\"Kosongkan bila tidak diubah\">";
  html += "<p class=\"kecil\">Password minimal 8 karakter. Sesudah Simpan, ";
  html += "WiFi restart dengan nama baru: sambungkan HP lagi ke SSID baru, ";
  html += "lalu buka 192.168.4.1.</p>";
  html += "<label for=\"zona\">Zona waktu</label>";
  html += "<select id=\"zona\" name=\"zona\">";
  html += "<option value=\"7\"" + String(zonaWaktu == 7 ? " selected" : "") +
          ">WIB (UTC+7)</option>";
  html += "<option value=\"8\"" + String(zonaWaktu == 8 ? " selected" : "") +
          ">WITA (UTC+8, termasuk Singapura)</option>";
  html += "<option value=\"9\"" + String(zonaWaktu == 9 ? " selected" : "") +
          ">WIT (UTC+9)</option>";
  html += "</select>";
  html += "<label for=\"modeJadwal\">Tingkat 1 menampilkan</label>";
  html += "<select id=\"modeJadwal\" name=\"modeJadwal\" ";
  html += "onchange=\"document.getElementById('kotakTeks1').style.display=";
  html += "(this.value=='0'?'block':'none')\">";
  html += "<option value=\"1\"" + String(modeJadwal == 1 ? " selected" : "") +
          ">Jadwal sholat bergantian</option>";
  html += "<option value=\"2\"" + String(modeJadwal == 2 ? " selected" : "") +
          ">Sholat berikutnya + hitung mundur</option>";
  html += "<option value=\"0\"" + String(modeJadwal == 0 ? " selected" : "") +
          ">Teks tingkat 1 manual</option>";
  html += "</select>";
  html += "<label for=\"koreksi\">Koreksi jadwal (menit)</label>";
  html += "<input type=\"number\" id=\"koreksi\" name=\"koreksi\" step=\"1\" ";
  html += "min=\"-10\" max=\"10\" value=\"" + String(koreksiMenit) + "\">";
  html += "<p class=\"kecil\">Koreksi kehati-hatian (ihtiyat). Bawaan 2 menit ";
  html += "gaya Kemenag; untuk Singapura/MUIS biasanya 0. Samakan dengan ";
  html += "masjid terdekat bila selisih.</p>";
  html += "<h3 style=\"margin-top:22px\">Jam Sholat Manual</h3>";
  html += "<label><input type=\"checkbox\" id=\"manualAktif\" ";
  html += "name=\"manualAktif\" value=\"1\"";
  if (manualAktif) html += " checked";
  html += " onchange=\"aturManual()\"> Aktifkan jam sholat manual</label>";
  html += "<p class=\"kecil\">Kolom kosong berarti ikut hitungan ";
  html += "otomatis. Selama centang mati kolom terkunci.</p>";
  hitungJadwalSholat();
  for (int i = 0; i < 6; i++) {
    html += "<label for=\"manual" + String(i) + "\">" +
            String(NAMA_SHOLAT[i]) + " manual (otomatis " +
            formatMenit(menitOtomatis[i]) + ")</label>";
    html += "<input type=\"time\" class=\"kolomManual\" id=\"manual" +
            String(i) + "\" name=\"manual" + String(i) + "\" value=\"";
    if (manualMenit[i] >= 0) html += formatMenit(manualMenit[i]);
    html += "\"";
    if (!manualAktif) html += " disabled";
    html += ">";
  }
  html += "<button type=\"button\" style=\"background:#444\" ";
  html += "onclick=\"kosongkanManual()\">Kosongkan semua jam manual</button>";
  html += "<script>function aturManual(){var a=document.getElementById('manualAktif').checked;";
  html += "document.querySelectorAll('.kolomManual').forEach(function(e){e.disabled=!a;});}";
  html += "function kosongkanManual(){document.querySelectorAll('.kolomManual')";
  html += ".forEach(function(e){e.value='';});}</script>";
  html += "<h3 style=\"margin-top:22px\">Buzzer &amp; Layar Mati</h3>";
  html += "<p class=\"kecil\">Jumlah beep saat waktu sholat masuk ";
  html += "(0 = mati). Bawaan Imsak 5, lainnya 3.</p>";
  for (int i = 0; i < 6; i++) {
    html += "<label for=\"beep" + String(i) + "\">Beep " +
            String(NAMA_SHOLAT[i]) + "</label>";
    html += "<input type=\"number\" id=\"beep" + String(i) +
            "\" name=\"beep" + String(i) +
            "\" step=\"1\" min=\"0\" max=\"10\" value=\"" +
            String(beepSholat[i]) + "\">";
  }
  html += "<label for=\"durasiMati\">Layar mati saat sholat (menit)</label>";
  html += "<input type=\"number\" id=\"durasiMati\" name=\"durasiMati\" ";
  html += "step=\"1\" min=\"0\" max=\"120\" value=\"" +
          String(durasiMatiMenit) + "\">";
  html += "<p class=\"kecil\">Sesudah banner adzan 1 menit dan iqomah ";
  html += "7 menit, layar mati selama durasi ini, hanya 2x2 LED pojok ";
  html += "kanan bawah berkedip. Isi 0 untuk mematikan fitur ini.</p>";
  html += "<label for=\"beepIqomah\">Beep iqomah (detik)</label>";
  html += "<input type=\"number\" id=\"beepIqomah\" name=\"beepIqomah\" ";
  html += "step=\"1\" min=\"0\" max=\"10\" value=\"" +
          String(beepIqomahDetik) + "\">";
  html += "<p class=\"kecil\">Satu bunyi panjang saat hitung mundur ";
  html += "iqomah habis. Bawaan 3 detik, 0 = mati.</p>";
  html += "<label for=\"teksJumat\">Teks khusus Jumat</label>";
  html += "<input type=\"text\" id=\"teksJumat\" name=\"teksJumat\" ";
  html += "maxlength=\"700\" value=\"";
  html += escapeHtml(teksJumat);
  html += "\">";
  html += "<p class=\"kecil\">Tampil berjalan 3 menit sesudah banner ";
  html += "adzan Jumat, sebelum layar mati.</p>";
  html += "<label for=\"durasiJumat\">Khusus Jumat Dzuhur (menit)</label>";
  html += "<input type=\"number\" id=\"durasiJumat\" name=\"durasiJumat\" ";
  html += "step=\"1\" min=\"0\" max=\"240\" value=\"" +
          String(durasiMatiJumatMenit) + "\">";
  html += "<p class=\"kecil\">Bawaan 60 menit. Isi 0 berarti ikut ";
  html += "durasi biasa di atas.</p>";
  hitungJadwalSholat();
  if (jadwalValid) {
    html += "<p class=\"kecil\">Jadwal hari ini: ";
    for (int i = 0; i < 6; i++) {
      html += String(NAMA_SHOLAT[i]) + " " + formatMenit(menitSholat[i]);
      if (i < 5) html += " &middot; ";
    }
    html += "</p>";
  }
  html += "</div>";
  html += "<button type=\"submit\">Simpan &amp; Tampilkan</button>";
  html += "</form>";
  html += "<form action=\"/tesbuzzer\" method=\"post\">";
  html += "<button type=\"submit\" style=\"background:#444\">Tes Buzzer (2 beep)</button>";
  html += "</form>";
  html += "<script>";
  html += "function renderArab(){";
  html += "var teks=document.getElementById('teksArab').value.trim();";
  html += "teks=teks.replace(/[\\u064B-\\u0652\\u0670\\u0640]/g,'');";
  html += "var cv=document.getElementById('pratinjauArab');";
  html += "var ctx=cv.getContext('2d');ctx.fillStyle='#000';";
  html += "ctx.fillRect(0,0,cv.width,cv.height);";
  html += "var hidden=document.getElementById('bitmapArab');";
  html += "if(!teks){hidden.value='';return;}";
  html += "var besar=document.createElement('canvas');";
  html += "besar.width=4000;besar.height=240;";
  html += "var b=besar.getContext('2d');";
  html += "b.font='bold 160px \"Noto Kufi Arabic\",\"Noto Sans Arabic\",sans-serif';";
  html += "b.textAlign='center';b.textBaseline='middle';";
  html += "b.fillStyle='#fff';b.direction='rtl';";
  html += "b.fillText(teks,2000,120);";
  html += "var data=b.getImageData(0,0,4000,240).data;";
  html += "var minX=4000,maxX=-1,minY=240,maxY=-1;";
  html += "for(var y=0;y<240;y++)for(var x=0;x<4000;x++){";
  html += "if(data[(y*4000+x)*4+3]>40){";
  html += "if(x<minX)minX=x;if(x>maxX)maxX=x;";
  html += "if(y<minY)minY=y;if(y>maxY)maxY=y;}}";
  html += "if(maxX<0){hidden.value='';return;}";
  html += "var wB=maxX-minX+1,hB=maxY-minY+1;";
  html += "var w=Math.max(1,Math.round(wB*8/hB));";
  html += "if(w>1200)w=1200;";
  html += "var kecil=document.createElement('canvas');";
  html += "kecil.width=w;kecil.height=7;";
  html += "var k=kecil.getContext('2d');";
  html += "k.drawImage(besar,minX,minY,wB,hB,0,0,w,8);";
  html += "var kd=k.getImageData(0,0,w,8).data;";
  html += "var bytes=new Uint8Array(w);";
  html += "for(var x2=0;x2<w;x2++){var kolom=0;";
  html += "for(var y2=0;y2<8;y2++){";
  html += "if(kd[(y2*w+x2)*4+3]>70)kolom|=(1<<y2);}";
  html += "bytes[x2]=kolom;}";
  html += "var bin='';for(var i=0;i<w;i++)bin+=String.fromCharCode(bytes[i]);";
  html += "hidden.value=btoa(bin);";
  html += "ctx.fillStyle='#f33';";
  html += "var skala=Math.min(8,464/Math.max(w,58));";
  html += "var ox=(464-w*skala)/2;";
  html += "for(var x3=0;x3<w;x3++)for(var y3=0;y3<8;y3++){";
  html += "if(bytes[x3]&(1<<y3)){";
  html += "ctx.beginPath();";
  html += "ctx.arc(ox+x3*skala+skala/2,y3*8+4,3,0,7);ctx.fill();}}";
  html += "}";
  html += "renderArab();";
  html += "(function(){var d=new Date();";
  html += "function p(n){return (n<10?'0':'')+n;}";
  html += "document.getElementById('tanggalRtc').value=";
  html += "d.getFullYear()+'-'+p(d.getMonth()+1)+'-'+p(d.getDate());";
  html += "document.getElementById('jamRtc').value=";
  html += "p(d.getHours())+':'+p(d.getMinutes())+':'+p(d.getSeconds());";
  html += "})();</script>";
  html += "<p class=\"kecil\" style=\"margin-top:20px\">";
  html += "Teks yang lebih lebar dari panel berjalan ke kiri, yang muat diam di tengah. ";
  html += "Satu tingkat boleh dikosongkan. Teks dan kecepatan terakhir tersimpan ";
  html += "dan tetap dipakai setelah ESP32 mati-nyala.</p>";
  html += "</div></body></html>";

  server.send(200, "text/html; charset=utf-8", html);
}

bool tulisRTC(int jam, int menit, int detik,
              int tanggal, int bulan, int tahun) {
  // Hari dalam seminggu (Sakamoto): 0=Minggu, RTC memakai 1=Minggu.
  static const int geserBulan[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  int y = tahun - (bulan < 3 ? 1 : 0);
  int hariMinggu = (y + y / 4 - y / 100 + y / 400 +
                    geserBulan[bulan - 1] + tanggal) % 7 + 1;
  Wire.beginTransmission(ALAMAT_RTC);
  Wire.write(0x00);
  Wire.write(intKeBcd(detik));
  Wire.write(intKeBcd(menit));
  Wire.write(intKeBcd(jam));
  Wire.write(intKeBcd(hariMinggu));
  Wire.write(intKeBcd(tanggal));
  Wire.write(intKeBcd(bulan));
  Wire.write(intKeBcd(tahun % 100));
  return Wire.endTransmission() == 0;
}

// Decode base64 peta piksel Arab dari browser HP.
int decodeBitmapArab(const String& b64) {
  static const char* tabel =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  int nilai[256];
  for (int i = 0; i < 256; i++) nilai[i] = -1;
  for (int i = 0; tabel[i]; i++) nilai[(uint8_t)tabel[i]] = i;
  int keluar = 0;
  int akumulator = 0;
  int bit = 0;
  for (unsigned int i = 0; i < b64.length(); i++) {
    char c = b64[i];
    if (c == '=') break;
    int v = nilai[(uint8_t)c];
    if (v < 0) continue;
    akumulator = (akumulator << 6) | v;
    bit += 6;
    if (bit >= 8) {
      bit -= 8;
      if (keluar < MAKS_LEBAR_ARAB) {
        bitmapArab[keluar++] = (uint8_t)(akumulator >> bit);
      }
    }
  }
  return keluar;
}

void tanganiSimpan() {
  String teks1Baru = bersihkanTeks(server.arg("teks1"));
  String teks2Baru = bersihkanTeks(server.arg("teks2"));
  int levelBaru = constrain(server.arg("level").toInt(), 1, 13);

  int modeDipilih = server.arg("modeJadwal").toInt();
  String arabBaru = server.arg("teksArab");
  arabBaru.trim();
  if (teks2Baru.length() == 0 && arabBaru.length() == 0 &&
      (modeDipilih == 0 && teks1Baru.length() == 0)) {
    kirimHalaman("Kedua tingkat kosong. Isi minimal satu tingkat, teks lama tetap ditampilkan.");
    return;
  }

  baris1.teks = teks1Baru;
  baris2.teks = teks2Baru;
  teksArab = server.arg("teksArab");
  teksArab.trim();
  if (teksArab.length() == 0) {
    lebarArab = 0;
  } else if (server.hasArg("bitmapArab")) {
    lebarArab = decodeBitmapArab(server.arg("bitmapArab"));
  }
  siklusBawahMulaiMs = millis();
  faseBawahTerakhir = -1;
  levelKecepatan = levelBaru;
  int zonaBaru = server.arg("zona").toInt();
  if (zonaBaru >= 7 && zonaBaru <= 9) zonaWaktu = zonaBaru;
  int modeBaru = server.arg("modeJadwal").toInt();
  if (modeBaru >= 0 && modeBaru <= 2) modeJadwal = modeBaru;
  koreksiMenit = constrain(server.arg("koreksi").toInt(), -10, 10);
  for (int i = 0; i < 6; i++) {
    String nama = "beep" + String(i);
    if (server.hasArg(nama)) {
      beepSholat[i] = constrain(server.arg(nama).toInt(), 0, 10);
    }
  }
  if (server.hasArg("durasiMati")) {
    durasiMatiMenit = constrain(server.arg("durasiMati").toInt(), 0, 120);
  }
  manualAktif = server.hasArg("manualAktif");
  for (int i = 0; i < 6; i++) {
    String v = server.arg("manual" + String(i));
    if (v.length() == 5 && v[2] == ':') {
      int jamM = v.substring(0, 2).toInt();
      int menitM = v.substring(3, 5).toInt();
      manualMenit[i] = (jamM >= 0 && jamM < 24 && menitM >= 0 &&
                        menitM < 60) ? jamM * 60 + menitM : -1;
    } else {
      manualMenit[i] = -1;
    }
  }
  tanggalJadwalTerhitung = -1;  // hitung ulang dengan manual baru
  if (false) {
  }
  if (server.hasArg("beepIqomah")) {
    beepIqomahDetik = constrain(server.arg("beepIqomah").toInt(), 0, 10);
  }
  if (server.hasArg("teksJumat")) {
    String tj = bersihkanTeks(server.arg("teksJumat"));
    if (tj.length() > 0) teksJumat = tj;
  }
  if (server.hasArg("durasiJumat")) {
    durasiMatiJumatMenit =
        constrain(server.arg("durasiJumat").toInt(), 0, 240);
  }
  tanggalJadwalTerhitung = -1;  // hitung ulang jadwal dengan setelan baru

  // SSID/password WiFi: kosong = tidak diubah.
  bool wifiBerubah = false;
  String pesanWifi = "";
  String ssidBaru = server.arg("ssidWifi");
  ssidBaru.trim();
  String passwordBaru = server.arg("passwordWifi");
  if (ssidBaru.length() > 0 && ssidBaru != ssidWifi) {
    if (ssidBaru.length() <= 32) {
      ssidWifi = ssidBaru;
      wifiBerubah = true;
    } else {
      pesanWifi += " SSID terlalu panjang, tidak diubah.";
    }
  }
  if (passwordBaru.length() > 0) {
    if (passwordBaru.length() >= 8 && passwordBaru.length() <= 63) {
      if (passwordBaru != passwordWifi) {
        passwordWifi = passwordBaru;
        wifiBerubah = true;
      }
    } else {
      pesanWifi += " Password WiFi harus 8-63 karakter, tidak diubah.";
    }
  }
  if (wifiBerubah) {
    pesanWifi += " WiFi restart dengan SSID baru, sambungkan HP lagi "
                 "ke SSID " + ssidWifi + " lalu buka 192.168.4.1.";
  }

  // Opsional: kirim jam & tanggal ke RTC hanya bila dicentang.
  String pesanJam = pesanWifi;
  if (server.arg("kirimJam") == "1") {
    String tgl = server.arg("tanggalRtc");  // YYYY-MM-DD
    String jam = server.arg("jamRtc");      // HH:MM atau HH:MM:SS
    int tahun = tgl.substring(0, 4).toInt();
    int bulan = tgl.substring(5, 7).toInt();
    int tanggal = tgl.substring(8, 10).toInt();
    int jamBaru = jam.substring(0, 2).toInt();
    int menitBaru = jam.substring(3, 5).toInt();
    int detikBaru = jam.length() >= 8 ? jam.substring(6, 8).toInt() : 0;
    bool valid = tgl.length() == 10 && jam.length() >= 5 &&
                 tahun >= 2000 && tahun <= 2099 &&
                 bulan >= 1 && bulan <= 12 &&
                 tanggal >= 1 && tanggal <= 31 &&
                 jamBaru >= 0 && jamBaru < 24 &&
                 menitBaru >= 0 && menitBaru < 60 &&
                 detikBaru >= 0 && detikBaru < 60;
    if (valid && tulisRTC(jamBaru, menitBaru, detikBaru,
                          tanggal, bulan, tahun) && bacaRTC()) {
      detikTampilTerakhir = -1;
      modeJamTerakhir = -1;
      pengamatanAwalSelesai = false;  // jangan beep di menit ini
      pesanJam += " Jam dan tanggal RTC juga sudah diperbarui.";
    } else {
      pesanJam += " Tetapi jam/tanggal RTC gagal dikirim, cek kolomnya dan wiring RTC.";
    }
  }

  // Latitude/longitude: simpan ke EEPROM bila kedua kolom terisi
  // dan berubah dari yang tersimpan.
  String latTeks = server.arg("latitude");
  String lonTeks = server.arg("longitude");
  latTeks.trim();
  lonTeks.trim();
  if (latTeks.length() > 0 && lonTeks.length() > 0) {
    double latBaru = latTeks.toDouble();
    double lonBaru = lonTeks.toDouble();
    bool berubah = !koordinatAda ||
                   fabs(latBaru - latitudeTersimpan) > 0.0000001 ||
                   fabs(lonBaru - longitudeTersimpan) > 0.0000001;
    if (latBaru < -90 || latBaru > 90 || lonBaru < -180 || lonBaru > 180) {
      pesanJam += " Latitude/longitude di luar jangkauan, tidak disimpan.";
    } else if (berubah) {
      if (tulisKoordinatEEPROM(latBaru, lonBaru)) {
        pesanJam += " Latitude/longitude tersimpan di EEPROM RTC.";
      } else {
        pesanJam += " Latitude/longitude gagal disimpan ke EEPROM RTC.";
      }
    }
  } else if (latTeks.length() > 0 || lonTeks.length() > 0) {
    pesanJam += " Latitude dan longitude harus diisi dua-duanya.";
  }

  siapkanBaris(baris1, FONT5, JUMLAH_FONT5);
  siapkanBaris(baris2, FONT7, JUMLAH_FONT7);
  barisJumat.teks = teksJumat;
  siapkanBaris(barisJumat, FONT7, JUMLAH_FONT7);
  gambarFrame();
  langkahTerakhir = millis();

  Serial.print("Tingkat 1: ");
  Serial.println(baris1.teks);
  Serial.print("Tingkat 2: ");
  Serial.println(baris2.teks);
  Serial.print("Level kecepatan: ");
  Serial.println(levelKecepatan);

  // Balas halaman dulu, baru simpan ke memori. Menulis Preferences
  // (flash) sambil timer scan panel jalan bisa membuat ESP32 crash
  // dan reboot, karena fungsi scan di interrupt membaca flash yang
  // sedang dimatikan cache-nya saat penulisan. Jadi timer scan
  // dihentikan sebentar selama penyimpanan, panel dikosongkan
  // sesaat (OE HIGH), lalu timer dinyalakan lagi.
  kirimHalaman("Tersimpan. Panel sekarang menampilkan teks dan kecepatan baru." + pesanJam);
  delay(100);  // beri waktu balasan terkirim ke HP

  digitalWrite(PIN_DMD_nOE, HIGH);
  scanBerhenti = true;
  delay(5);  // pastikan tugas scan selesai dari scan terakhir
  prefs.putString("teks1", baris1.teks);
  prefs.putString("teks2", baris2.teks);
  prefs.putString("teksArab", teksArab);
  prefs.putInt("lebarArab", lebarArab);
  if (lebarArab > 0) prefs.putBytes("bitmapArab", bitmapArab, lebarArab);
  prefs.putInt("level", levelKecepatan);
  prefs.putInt("zona", zonaWaktu);
  prefs.putInt("modeJadwal", modeJadwal);
  prefs.putInt("koreksi", koreksiMenit);
  for (int i = 0; i < 6; i++) {
    prefs.putInt(("beep" + String(i)).c_str(), beepSholat[i]);
  }
  prefs.putInt("durasiMati", durasiMatiMenit);
  prefs.putInt("beepIqomah", beepIqomahDetik);
  prefs.putBool("manualAktif", manualAktif);
  for (int i = 0; i < 6; i++)
    prefs.putInt(("manual" + String(i)).c_str(), manualMenit[i]);
  prefs.putString("teksJumat", teksJumat);
  prefs.putInt("durasiJumat", durasiMatiJumatMenit);
  prefs.putInt("level13", 1);  // penanda slider 1..13 sudah berlaku
  prefs.putString("ssidWifi", ssidWifi);
  prefs.putString("passwordWifi", passwordWifi);
  scanBerhenti = false;
  gambarFrame();
  langkahTerakhir = millis();
  if (wifiBerubah) {
    // Restart Access Point dengan SSID/password baru.
    delay(500);  // beri waktu halaman terkirim sebelum putus
    WiFi.softAPdisconnect(true);
    delay(200);
    IPAddress ipAP(192, 168, 4, 1);
    WiFi.softAPConfig(ipAP, ipAP, IPAddress(255, 255, 255, 0));
    WiFi.softAP(ssidWifi.c_str(), passwordWifi.c_str(), 6, 0, 4);
    WiFi.setTxPower(WIFI_POWER_11dBm);
    Serial.print("SSID WiFi baru: ");
    Serial.println(ssidWifi);
  }
}

void tanganiTesBuzzer() {
  bunyikanBeep(2);
  kirimHalaman("Tes buzzer selesai: 2 beep. Bila tidak terdengar, cek "
               "kaki + buzzer ke D25 dan kaki - ke GND.");
}

void tanganiAturJam() {
  long long epoch = server.arg("epoch").toInt();
  if (epoch < 1700000000LL) {
    kirimHalaman("Waktu dari HP tidak terbaca. Coba lagi.");
    return;
  }
  long long hari = epoch / 86400;
  long long sisa = epoch % 86400;
  int jam = sisa / 3600;
  int menit = (sisa % 3600) / 60;
  int detik = sisa % 60;
  // Hari sejak 1970-01-01 -> tanggal (algoritma civil-from-days).
  long long z = hari + 719468;
  long long era = (z >= 0 ? z : z - 146096) / 146097;
  unsigned long long doe = z - era * 146097;
  unsigned long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long long tahun = (long long)yoe + era * 400;
  unsigned long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  unsigned long long mp = (5 * doy + 2) / 153;
  int tanggal = (int)(doy - (153 * mp + 2) / 5 + 1);
  int bulan = (int)(mp < 10 ? mp + 3 : mp - 9);
  tahun += (bulan <= 2);
  int hariMinggu = (int)((hari + 4) % 7) + 1;  // 1=Minggu

  Wire.beginTransmission(ALAMAT_RTC);
  Wire.write(0x00);
  Wire.write(intKeBcd(detik));
  Wire.write(intKeBcd(menit));
  Wire.write(intKeBcd(jam));
  Wire.write(intKeBcd(hariMinggu));
  Wire.write(intKeBcd(tanggal));
  Wire.write(intKeBcd(bulan));
  Wire.write(intKeBcd((int)(tahun % 100)));
  uint8_t hasil = Wire.endTransmission();

  if (hasil == 0 && bacaRTC()) {
    gambarFrame();
    kirimHalaman("Jam dan tanggal RTC sudah disamakan dengan HP.");
  } else {
    kirimHalaman("RTC tidak terbaca. Cek wiring SDA D32, SCL D33, VCC 3V3, GND.");
  }
}

void tanganiTidakDitemukan() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

void setup() {
  Serial.begin(115200);
  delay(500);  // Tunggu stabilitas serial

  Wire.begin(PIN_RTC_SDA, PIN_RTC_SCL);
  Wire.setClock(100000);
  if (bacaRTC()) {
    Serial.printf("RTC terbaca: %02d:%02d:%02d tanggal %02d/%02d/%04d\n",
                  jamRTC, menitRTC, detikRTC, tanggalRTC, bulanRTC, tahunRTC);
  } else {
    Serial.println("RTC TIDAK terbaca. Cek wiring SDA D32, SCL D33, VCC 3V3, GND.");
  }
  if (bacaKoordinatEEPROM()) {
    Serial.printf("Koordinat EEPROM: %.6f, %.6f\n",
                  latitudeTersimpan, longitudeTersimpan);
  } else {
    Serial.println("Koordinat EEPROM masih kosong.");
  }

  pinMode(0, INPUT_PULLUP);  // tombol BOOT untuk reset WiFi
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);

  prefs.begin("runningtext2", false);
  ssidWifi = prefs.getString("ssidWifi", AP_SSID);
  passwordWifi = prefs.getString("passwordWifi", AP_PASSWORD);
  if (ssidWifi.length() == 0 || ssidWifi.length() > 32) ssidWifi = AP_SSID;
  if (passwordWifi.length() < 8) passwordWifi = AP_PASSWORD;
  baris1.teks = bersihkanTeks(prefs.getString("teks1", TEKS1_AWAL));
  baris2.teks = bersihkanTeks(prefs.getString("teks2", TEKS2_AWAL));
  teksArab = prefs.getString("teksArab", "");
  lebarArab = constrain(prefs.getInt("lebarArab", 0), 0, MAKS_LEBAR_ARAB);
  if (lebarArab > 0) {
    size_t dibaca = prefs.getBytes("bitmapArab", bitmapArab, lebarArab);
    if ((int)dibaca != lebarArab) lebarArab = 0;
  }
  levelKecepatan = prefs.getInt("level", 8);
  if (prefs.getInt("level13", 0) == 0) {
    // Migrasi sekali dari slider lama 1..10 ke 1..13: geser +3
    // supaya kecepatan panel tidak berubah sendiri.
    if (prefs.isKey("level")) levelKecepatan += 3;
  }
  levelKecepatan = constrain(levelKecepatan, 1, 13);
  zonaWaktu = constrain(prefs.getInt("zona", 7), 7, 9);
  modeJadwal = constrain(prefs.getInt("modeJadwal", 1), 0, 2);
  koreksiMenit = constrain(prefs.getInt("koreksi", 2), -10, 10);
  for (int i = 0; i < 6; i++) {
    beepSholat[i] = constrain(
        prefs.getInt(("beep" + String(i)).c_str(), beepSholat[i]), 0, 10);
  }
  durasiMatiMenit = constrain(prefs.getInt("durasiMati", 15), 0, 120);
  beepIqomahDetik = constrain(prefs.getInt("beepIqomah", 3), 0, 10);
  manualAktif = prefs.getBool("manualAktif", false);
  for (int i = 0; i < 6; i++)
    manualMenit[i] = constrain(
        prefs.getInt(("manual" + String(i)).c_str(), -1), -1, 1439);
  teksJumat = bersihkanTeks(prefs.getString("teksJumat", teksJumat));
  durasiMatiJumatMenit =
      constrain(prefs.getInt("durasiJumat", 60), 0, 240);
  hitungJadwalSholat();
  if (jadwalValid) {
    Serial.printf("Zona UTC+%d, jadwal hari ini:", zonaWaktu);
    for (int i = 0; i < 6; i++) {
      Serial.printf(" %s %s", NAMA_SHOLAT[i],
                    formatMenit(menitSholat[i]).c_str());
    }
    Serial.println();
  }

  // ESP32 menjadi WiFi sendiri (Access Point).
  WiFi.mode(WIFI_AP);
  IPAddress ipAP(192, 168, 4, 1);
  WiFi.softAPConfig(ipAP, ipAP, IPAddress(255, 255, 255, 0));
  WiFi.setSleep(false);  // WiFi jangan tidur, supaya HP tidak putus
  // Kanal 6, tidak disembunyikan, maksimum 4 perangkat terhubung.
  bool apBerhasil = WiFi.softAP(ssidWifi.c_str(), passwordWifi.c_str(), 6, 0, 4);
  // Daya pancar diturunkan sedikit supaya lonjakan arus WiFi tidak
  // membuat tegangan ESP32 drop dan reboot (jarak HP dekat panel).
  WiFi.setTxPower(WIFI_POWER_11dBm);
  Serial.print("Access Point ");
  Serial.println(apBerhasil ? "berhasil dibuat" : "GAGAL dibuat");
  Serial.print("SSID: ");
  Serial.println(ssidWifi);
  Serial.print("Buka di browser: http://");
  Serial.println(WiFi.softAPIP());

  dnsServer.start(53, "*", ipAP);

  server.on("/", HTTP_GET, []() { kirimHalaman(""); });
  server.on("/simpan", HTTP_POST, tanganiSimpan);
  server.on("/tesbuzzer", HTTP_POST, tanganiTesBuzzer);
  server.on("/aturjam", HTTP_POST, tanganiAturJam);
  server.onNotFound(tanganiTidakDitemukan);
  server.begin();

  mutexPanel = xSemaphoreCreateMutex();
  // Scan display di tugas core 0 (lihat tugasScan di atas).
  xTaskCreatePinnedToCore(tugasScan, "scanPanel", 4096, NULL, 2, NULL, 0);

  siapkanBaris(baris1, FONT5, JUMLAH_FONT5);
  siapkanBaris(baris2, FONT7, JUMLAH_FONT7);
  barisJumat.teks = teksJumat;
  siapkanBaris(barisJumat, FONT7, JUMLAH_FONT7);
  siklusBawahMulaiMs = millis();
  gambarFrame();
  langkahTerakhir = millis();
  Serial.println("Running text + jam RTC siap.");
  Serial.printf("Alasan reset terakhir: %d\n", (int)esp_reset_reason());
}

void loop() {
  perbaruiBuzzer();
  // Tahan tombol BOOT 5 detik sesudah panel jalan: reset
  // SSID/password ke JWS_SMKN1_TB. Jangan tahan saat menyala,
  // GPIO0 ditekan saat boot masuk mode download.
  if (digitalRead(0) == LOW) {
    if (bootDitekanSejakMs == 0) bootDitekanSejakMs = millis();
    if (millis() - bootDitekanSejakMs >= 5000) {
      bootDitekanSejakMs = 0;
      ssidWifi = "JWS_SMKN1_TB";
      passwordWifi = "12345678";
      // Pola aman yang sama seperti simpan dari web: jeda tugas
      // scan selama menulis Preferences (flash), baru lanjut.
      digitalWrite(PIN_DMD_nOE, HIGH);
      scanBerhenti = true;
      delay(5);  // pastikan tugas scan selesai dari scan terakhir
      prefs.putString("ssidWifi", ssidWifi);
      prefs.putString("passwordWifi", passwordWifi);
      scanBerhenti = false;
      WiFi.softAPdisconnect(true);
      delay(200);
      IPAddress ipAP(192, 168, 4, 1);
      WiFi.softAPConfig(ipAP, ipAP, IPAddress(255, 255, 255, 0));
      WiFi.softAP(ssidWifi.c_str(), passwordWifi.c_str(), 6, 0, 4);
      WiFi.setTxPower(WIFI_POWER_11dBm);
      konfirmasiResetSampaiMs = millis() + 5000;
      gambarFrame();
      Serial.println("WiFi reset ke JWS_SMKN1_TB");
      while (digitalRead(0) == LOW) delay(10);
    }
  } else {
    bootDitekanSejakMs = 0;
  }
  dnsServer.processNextRequest();
  server.handleClient();

  // Diagnostik tiap 10 detik di Serial Monitor: bila angka uptime
  // kembali kecil, ESP32 reboot; bila uptime terus naik tetapi HP
  // putus, yang melepas koneksi adalah HP-nya.
  static unsigned long logTerakhir = 0;
  if (millis() - logTerakhir >= 10000) {
    logTerakhir = millis();
    Serial.printf("Uptime %lu detik, perangkat terhubung %d, heap bebas %u\n",
                  millis() / 1000, WiFi.softAPgetStationNum(),
                  (unsigned)ESP.getFreeHeap());
  }

  // Perbarui jam tiap detik dan saat berganti mode analog/digital.
  unsigned long sekarangMs = millis();
  if (sekarangMs - bacaRtcTerakhir >= 200) {
    bacaRtcTerakhir = sekarangMs;
    bacaRTC();
    periksaWaktuSholat();
    if (detikRTC != detikTampilTerakhir) {
      detikTampilTerakhir = detikRTC;
      gambarFrame();
    }
  }

  int faseBawah = faseBawahSekarang();
  if (faseBawah != faseBawahTerakhir) {
    faseBawahTerakhir = faseBawah;
    siapkanBaris(baris2, FONT7, JUMLAH_FONT7);
  barisJumat.teks = teksJumat;
  siapkanBaris(barisJumat, FONT7, JUMLAH_FONT7);
    gambarFrame();
  }
  if ((modeJadwal == 0 && baris1.jalan) ||
      (faseSholat == 3 && barisJumat.jalan) ||
      (faseBawah == 1 && baris2.jalan) ||
      (faseBawah == 0 && lebarArab > LEBAR_TEKS)) {
    unsigned long sekarang = millis();
    if (sekarang - langkahTerakhir >= (unsigned long)delayDariLevel(levelKecepatan)) {
      langkahTerakhir = sekarang;
      if (modeJadwal == 0 && baris1.jalan) {
        baris1.offsetX--;
        if (baris1.offsetX < -baris1.lebar) baris1.offsetX = LEBAR_TEKS;
      }
      if (faseSholat == 3 && barisJumat.jalan) {
        barisJumat.offsetX--;
        if (barisJumat.offsetX < -barisJumat.lebar) barisJumat.offsetX = LEBAR_TEKS;
      }
      if (faseBawah == 1 && baris2.jalan) {
        baris2.offsetX--;
        if (baris2.offsetX < -baris2.lebar) baris2.offsetX = LEBAR_TEKS;
      }
      gambarFrame();
    }
  }

  delay(1);
}
