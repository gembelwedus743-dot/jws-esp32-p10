/*
  Running Text ESP32 + DMD32 P10 (3 panel) - versi AP WiFi
  ----------------------------------------------------------
  Pengembangan dari esp32sederhana.ino (kode yang sudah berhasil jalan).
  Kode asli tidak diubah; file ini versi terpisah.

  Cara pakai:
  1. Upload sketch ini ke ESP32 (wiring sama persis dengan kode berhasil).
  2. Dari HP, sambung ke WiFi:
       SSID     : RunningText-Banyuabang
       Password : banyuabang123
  3. Buka browser ke http://192.168.4.1
     (di sebagian HP halaman login muncul sendiri)
  4. Isi teks baru, atur kecepatan scroll (1 = lambat, 10 = cepat),
     tekan "Simpan & Tampilkan". Teks langsung berganti di panel.
  5. Teks dan kecepatan terakhir tersimpan di memori ESP32,
     jadi tetap dipakai setelah ESP32 mati-nyala.

  Catatan:
  - Ganti AP_SSID dan AP_PASSWORD di bawah sesuai kebutuhan.
    Password WiFi minimal 8 karakter.
  - Siapa pun yang tahu password WiFi bisa mengubah teks.
  - Sketch ini memakai API timer gaya lama yang sama dengan kode
    berhasil, jadi gunakan versi core ESP32 dan library DMD32
    yang sama dengan komputer yang sudah terbukti berhasil.
    Jangan update core dulu sebelum diuji.
  - Level kecepatan 5 = delay 50 ms, sama dengan kode berhasil.
*/

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <DMD32.h>
#include "fonts/SystemFont5x7.h"
#include "fonts/Arial_black_16.h"

// ====== Pengaturan yang boleh diubah ======
const char* AP_SSID     = "RunningText-Banyuabang";
const char* AP_PASSWORD = "banyuabang123";  // minimal 8 karakter
const char* TEKS_AWAL   = "DESA BANYUABANG";
// ==========================================

#define DISPLAYS_ACROSS 3
#define DISPLAYS_DOWN 1
DMD dmd(DISPLAYS_ACROSS, DISPLAYS_DOWN);

hw_timer_t* timer = NULL;

WebServer server(80);
DNSServer dnsServer;
Preferences prefs;

const int MAX_TEKS = 100;
String teksAktif;
int levelKecepatan = 5;               // 1..10, 5 = sama dengan kode berhasil
char bufferTeks[MAX_TEKS + 1];        // buffer tetap untuk drawMarquee
unsigned long langkahTerakhir = 0;

// Delay per langkah geser (ms) untuk level 1..10.
// Semakin kecil delay, semakin cepat teks berjalan.
const int delayPerLevel[10] = {120, 100, 85, 70, 50, 40, 32, 25, 18, 12};

String bersihkanTeks(const String& masukan);
String escapeHtml(const String& masukan);
int delayDariLevel(int level);
void mulaiMarquee();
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

// Font Arial_Black_16 belum tentu punya huruf kecil dan simbol lengkap,
// jadi teks dijadikan huruf besar dan karakter asing dibuang.
String bersihkanTeks(const String& masukan) {
  String hasil;
  hasil.reserve(masukan.length());

  for (unsigned int i = 0; i < masukan.length(); i++) {
    char c = masukan[i];
    if (c >= 'a' && c <= 'z') c = c - 'a' + 'A';

    bool boleh =
      (c >= 'A' && c <= 'Z') ||
      (c >= '0' && c <= '9') ||
      c == ' ' || c == '.' || c == ',' || c == '!' || c == '?' ||
      c == '-' || c == ':' || c == '/' || c == '(' || c == ')' ||
      c == '\'' || c == '&' || c == '+' || c == '%';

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

void mulaiMarquee() {
  teksAktif.toCharArray(bufferTeks, sizeof(bufferTeks));
  dmd.selectFont(Arial_Black_16);
  dmd.clearScreen(true);
  dmd.drawMarquee(bufferTeks, strlen(bufferTeks), (32 * DISPLAYS_ACROSS) - 1, 0);
  langkahTerakhir = millis();
}

void kirimHalaman(const String& pesan) {
  String html;
  html.reserve(3600);
  html += "<!DOCTYPE html><html lang=\"id\"><head>";
  html += "<meta charset=\"utf-8\">";
  html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">";
  html += "<title>Running Text</title>";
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
  html += "<h2>Running Text</h2>";
  html += "<p class=\"kecil\">Ubah teks dan kecepatan scroll panel LED.</p>";

  if (pesan.length() > 0) {
    html += "<div class=\"pesan\">" + escapeHtml(pesan) + "</div>";
  }

  html += "<form action=\"/simpan\" method=\"post\">";
  html += "<label for=\"teks\">Teks</label>";
  html += "<input type=\"text\" id=\"teks\" name=\"teks\" maxlength=\"100\" required value=\"";
  html += escapeHtml(teksAktif);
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
  html += "Teks dijadikan huruf besar. Teks dan kecepatan terakhir ";
  html += "tersimpan dan tetap dipakai setelah ESP32 mati-nyala.</p>";
  html += "</div></body></html>";

  server.send(200, "text/html; charset=utf-8", html);
}

void tanganiSimpan() {
  String teksBaru = bersihkanTeks(server.arg("teks"));
  int levelBaru = constrain(server.arg("level").toInt(), 1, 10);

  if (teksBaru.length() == 0) {
    kirimHalaman("Teks kosong atau isinya tidak didukung font. Teks lama tetap ditampilkan.");
    return;
  }

  bool teksBerubah = (teksBaru != teksAktif);
  teksAktif = teksBaru;
  levelKecepatan = levelBaru;

  Serial.print("Teks baru: ");
  Serial.println(teksAktif);
  Serial.print("Level kecepatan: ");
  Serial.println(levelKecepatan);

  if (teksBerubah) {
    mulaiMarquee();  // teks baru langsung jalan dari awal
  }

  // Balas halaman dulu, baru simpan ke memori. Menulis Preferences
  // (flash) sambil timer scan panel jalan bisa membuat ESP32 crash
  // dan reboot. Timer scan dihentikan sebentar selama penyimpanan.
  kirimHalaman("Tersimpan. Panel sekarang menampilkan teks dan kecepatan baru.");
  delay(100);  // beri waktu balasan terkirim ke HP

  digitalWrite(PIN_DMD_nOE, HIGH);
  timerAlarmDisable(timer);
  prefs.putString("teks", teksAktif);
  prefs.putInt("level", levelKecepatan);
  timerAlarmEnable(timer);
}

void tanganiTidakDitemukan() {
  // Semua alamat lain diarahkan ke halaman utama (gaya captive portal).
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

void setup() {
  Serial.begin(115200);
  delay(500);  // Tunggu stabilitas serial

  // Ambil teks dan kecepatan terakhir yang tersimpan.
  prefs.begin("runningtext", false);
  teksAktif = bersihkanTeks(prefs.getString("teks", TEKS_AWAL));
  if (teksAktif.length() == 0) teksAktif = TEKS_AWAL;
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

  // DNS captive portal: alamat apa pun diarahkan ke ESP32,
  // supaya halaman pengaturan muncul sendiri di sebagian HP.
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

  mulaiMarquee();
  Serial.println("Running text siap.");
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();

  // Marquee tanpa delay() panjang, supaya halaman web tetap dilayani
  // sambil teks berjalan.
  unsigned long sekarang = millis();
  if (sekarang - langkahTerakhir >= (unsigned long)delayDariLevel(levelKecepatan)) {
    langkahTerakhir = sekarang;
    if (dmd.stepMarquee(-1, 0)) {  // Jika marquee selesai, ulang
      mulaiMarquee();
    }
  }

  delay(1);
}
