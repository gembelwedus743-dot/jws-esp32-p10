/*
  Running Text ESP32 + DMD32 P10 (3 panel, 96 x 16) - 2 tingkat + AP WiFi
  ------------------------------------------------------------------------
  Tingkat 1 : tinggi 5 LED (baris y=1..5)
  Tingkat 2 : tinggi 8 LED (baris y=7..14)
  Susunan   : margin 1 + 5 + jeda 1 + 8 + margin 1 = 16 LED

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
  5. Teks yang lebih lebar dari 96 LED berjalan (scroll) ke kiri.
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
  - Sketch ini memakai API timer gaya lama yang sama dengan kode
    berhasil (alarm 100), jadi gunakan versi core ESP32 dan
    library DMD32 yang sama dengan komputer yang sudah terbukti
    berhasil. Jangan update core dulu sebelum diuji.
  - Level kecepatan 5 = langkah tiap 50 ms, sama dengan kode berhasil.
*/

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <DMD32.h>

// ====== Pengaturan yang boleh diubah ======
const char* AP_SSID     = "RunningText-Banyuabang";
const char* AP_PASSWORD = "banyuabang123";  // minimal 8 karakter
const char* TEKS1_AWAL  = "Selamat datang di";
const char* TEKS2_AWAL  = "Banyuabang";
// ==========================================

#define DISPLAYS_ACROSS 3
#define DISPLAYS_DOWN 1
#define LEBAR_PANEL (32 * DISPLAYS_ACROSS)  // 96

DMD dmd(DISPLAYS_ACROSS, DISPLAYS_DOWN);
hw_timer_t* timer = NULL;

WebServer server(80);
DNSServer dnsServer;
Preferences prefs;

const int MAX_TEKS = 100;
int levelKecepatan = 5;  // 1..10

// Delay per langkah geser (ms) untuk level 1..10.
const int delayPerLevel[10] = {120, 100, 85, 70, 50, 40, 32, 25, 18, 12};

// ====== Font khusus 5 dan 8 LED ======
// Setiap glyph: karakter + 8 baris pola LED ("1" = menyala).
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
  {'I', {"111", "010", "010", "010", "010", "010", "010", "111"}},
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

struct Baris {
  String teks;
  int lebar = 0;
  int offsetX = 0;
  bool jalan = false;
};

Baris baris1;  // tingkat 1, tinggi 5, y = 1
Baris baris2;  // tingkat 2, tinggi 8, y = 7
unsigned long langkahTerakhir = 0;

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

void IRAM_ATTR triggerScan() {
  dmd.scanDisplayBySPI();
}

int delayDariLevel(int level) {
  level = constrain(level, 1, 10);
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
  b.jalan = (b.lebar > LEBAR_PANEL);
  // Teks panjang masuk dari kanan; teks pendek diam di tengah.
  b.offsetX = b.jalan ? LEBAR_PANEL : (LEBAR_PANEL - b.lebar) / 2;
}

void gambarBaris(const Baris& b, const Glyph* font, int jumlah, int tinggi, int yAwal) {
  int x = b.offsetX;
  for (unsigned int i = 0; i < b.teks.length(); i++) {
    const Glyph* g = cariGlyph(font, jumlah, b.teks[i]);
    if (!g) continue;
    int w = strlen(g->baris[0]);
    if (x + w >= 0 && x < LEBAR_PANEL) {
      for (int gy = 0; gy < tinggi; gy++) {
        for (int gx = 0; gx < w; gx++) {
          int px = x + gx;
          if (g->baris[gy][gx] == '1' && px >= 0 && px < LEBAR_PANEL) {
            dmd.writePixel(px, yAwal + gy, GRAPHICS_NORMAL, true);
          }
        }
      }
    }
    x += w + 1;
    if (x >= LEBAR_PANEL) break;  // sisanya di luar panel kanan
  }
}

void gambarFrame() {
  dmd.clearScreen(true);
  gambarBaris(baris1, FONT5, JUMLAH_FONT5, 5, 1);
  gambarBaris(baris2, FONT8, JUMLAH_FONT8, 8, 7);
}

void kirimHalaman(const String& pesan) {
  String html;
  html.reserve(4200);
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
  html += "input[type=text]{width:100%;box-sizing:border-box;padding:12px;font-size:18px;";
  html += "border:1px solid #444;border-radius:8px;background:#222;color:#fff}";
  html += "input[type=range]{width:100%}";
  html += ".ujung{display:flex;justify-content:space-between;color:#aaa;font-size:13px}";
  html += "button{width:100%;margin-top:24px;padding:14px;font-size:17px;font-weight:bold;";
  html += "border:0;border-radius:8px;background:#e33;color:#fff}";
  html += ".pesan{background:#173d1d;border:1px solid #2e7d32;padding:12px;";
  html += "border-radius:8px;margin-top:18px}";
  html += "</style></head><body><div class=\"kotak\">";
  html += "<h2>Running Text 2 Tingkat</h2>";
  html += "<p class=\"kecil\">Huruf besar-kecil tampil persis seperti yang diketik.</p>";

  if (pesan.length() > 0) {
    html += "<div class=\"pesan\">" + escapeHtml(pesan) + "</div>";
  }

  html += "<form action=\"/simpan\" method=\"post\">";
  html += "<label for=\"teks1\">Teks tingkat 1 (kecil, 5 LED)</label>";
  html += "<input type=\"text\" id=\"teks1\" name=\"teks1\" maxlength=\"100\" value=\"";
  html += escapeHtml(baris1.teks);
  html += "\">";
  html += "<label for=\"teks2\">Teks tingkat 2 (besar, 8 LED)</label>";
  html += "<input type=\"text\" id=\"teks2\" name=\"teks2\" maxlength=\"100\" value=\"";
  html += escapeHtml(baris2.teks);
  html += "\">";
  html += "<label for=\"level\">Kecepatan scroll: ";
  html += "<span id=\"nilaiLevel\">" + String(levelKecepatan) + "</span>/10</label>";
  html += "<input type=\"range\" id=\"level\" name=\"level\" min=\"1\" max=\"10\" step=\"1\" value=\"";
  html += String(levelKecepatan);
  html += "\" oninput=\"document.getElementById('nilaiLevel').textContent=this.value\">";
  html += "<div class=\"ujung\"><span>Lambat</span><span>Cepat</span></div>";
  html += "<button type=\"submit\">Simpan &amp; Tampilkan</button>";
  html += "</form>";
  html += "<p class=\"kecil\" style=\"margin-top:20px\">";
  html += "Teks yang lebih lebar dari panel berjalan ke kiri, yang muat diam di tengah. ";
  html += "Satu tingkat boleh dikosongkan. Teks dan kecepatan terakhir tersimpan ";
  html += "dan tetap dipakai setelah ESP32 mati-nyala.</p>";
  html += "</div></body></html>";

  server.send(200, "text/html; charset=utf-8", html);
}

void tanganiSimpan() {
  String teks1Baru = bersihkanTeks(server.arg("teks1"));
  String teks2Baru = bersihkanTeks(server.arg("teks2"));
  int levelBaru = constrain(server.arg("level").toInt(), 1, 10);

  if (teks1Baru.length() == 0 && teks2Baru.length() == 0) {
    kirimHalaman("Kedua tingkat kosong. Isi minimal satu tingkat, teks lama tetap ditampilkan.");
    return;
  }

  baris1.teks = teks1Baru;
  baris2.teks = teks2Baru;
  levelKecepatan = levelBaru;

  siapkanBaris(baris1, FONT5, JUMLAH_FONT5);
  siapkanBaris(baris2, FONT8, JUMLAH_FONT8);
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
  kirimHalaman("Tersimpan. Panel sekarang menampilkan teks dan kecepatan baru.");
  delay(100);  // beri waktu balasan terkirim ke HP

  digitalWrite(PIN_DMD_nOE, HIGH);
  timerAlarmDisable(timer);
  prefs.putString("teks1", baris1.teks);
  prefs.putString("teks2", baris2.teks);
  prefs.putInt("level", levelKecepatan);
  timerAlarmEnable(timer);
  gambarFrame();
  langkahTerakhir = millis();
}

void tanganiTidakDitemukan() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

void setup() {
  Serial.begin(115200);
  delay(500);  // Tunggu stabilitas serial

  prefs.begin("runningtext2", false);
  baris1.teks = bersihkanTeks(prefs.getString("teks1", TEKS1_AWAL));
  baris2.teks = bersihkanTeks(prefs.getString("teks2", TEKS2_AWAL));
  levelKecepatan = constrain(prefs.getInt("level", 5), 1, 10);

  // ESP32 menjadi WiFi sendiri (Access Point).
  WiFi.mode(WIFI_AP);
  IPAddress ipAP(192, 168, 4, 1);
  WiFi.softAPConfig(ipAP, ipAP, IPAddress(255, 255, 255, 0));
  bool apBerhasil = WiFi.softAP(AP_SSID, AP_PASSWORD);
  Serial.print("Access Point ");
  Serial.println(apBerhasil ? "berhasil dibuat" : "GAGAL dibuat");
  Serial.print("SSID: ");
  Serial.println(AP_SSID);
  Serial.print("Buka di browser: http://");
  Serial.println(WiFi.softAPIP());

  dnsServer.start(53, "*", ipAP);

  server.on("/", HTTP_GET, []() { kirimHalaman(""); });
  server.on("/simpan", HTTP_POST, tanganiSimpan);
  server.onNotFound(tanganiTidakDitemukan);
  server.begin();

  // Timer scan display: persis sama dengan kode yang sudah berhasil,
  // termasuk angka alarm 100.
  uint8_t cpuClock = ESP.getCpuFreqMHz();
  timer = timerBegin(0, cpuClock, true);
  timerAttachInterrupt(timer, &triggerScan, true);
  timerAlarmWrite(timer, 100, true);
  timerAlarmEnable(timer);

  siapkanBaris(baris1, FONT5, JUMLAH_FONT5);
  siapkanBaris(baris2, FONT8, JUMLAH_FONT8);
  gambarFrame();
  langkahTerakhir = millis();
  Serial.println("Running text 2 tingkat siap.");
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();

  if (baris1.jalan || baris2.jalan) {
    unsigned long sekarang = millis();
    if (sekarang - langkahTerakhir >= (unsigned long)delayDariLevel(levelKecepatan)) {
      langkahTerakhir = sekarang;
      if (baris1.jalan) {
        baris1.offsetX--;
        if (baris1.offsetX < -baris1.lebar) baris1.offsetX = LEBAR_PANEL;
      }
      if (baris2.jalan) {
        baris2.offsetX--;
        if (baris2.offsetX < -baris2.lebar) baris2.offsetX = LEBAR_PANEL;
      }
      gambarFrame();
    }
  }

  delay(1);
}
