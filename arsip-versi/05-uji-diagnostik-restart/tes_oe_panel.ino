/*
  Tes pin OE panel P10.
  Upload sketch ini, ESP32 dari USB, panel dari PSU 5V,
  GND ESP32 WAJIB disambung ke GND panel/PSU.

  Hasil yang benar: panel bergantian mati total 2 detik,
  lalu menyala full 2 detik, berulang.
  Kalau panel menyala full terus tidak pernah mati:
  sinyal OE dari D22 tidak sampai ke panel, atau GND
  ESP32-panel belum bersama, atau kabel data salah posisi.
*/
const int PIN_OE = 22;

void setup() {
  Serial.begin(115200);
  pinMode(PIN_OE, OUTPUT);
  Serial.println("Tes OE mulai");
}

void loop() {
  digitalWrite(PIN_OE, HIGH);  // nOE aktif rendah: HIGH = panel mati
  Serial.println("OE HIGH - panel harus MATI");
  delay(2000);
  digitalWrite(PIN_OE, LOW);   // LOW = panel menyala
  Serial.println("OE LOW - panel harus MENYALA FULL");
  delay(2000);
}
