// Xion reference firmware for the ESP8266 (Wemos D1 mini). Spec: https://github.com/J0bot/xion
//
//   Wi-Fi     joins XION_WIFI if given, else opens its own access point named after the device (password XION_AP_MDP, 8+ chars)
//   name      <name>.local (mDNS)
//   beacon    its status as JSON, broadcast in UDP on port 8731 every 5 s (what `xb xerbot` listens to)
//   HTTP      /  (status JSON: identity, CubionLink, neighbours)   /healthz
//   UART      115200 baud: status JSON every 10 s; commands, one per line: "?" (status), "ping", "wifi <ssid><TAB><password>" (stored
//             in EEPROM, then reboot; `xb xerbot wifi` sends this computer's Wi-Fi), "wifi-oublier"
//   commands  the same commands over HTTP: /cmd?l=<command> (Wi-Fi changes are refused there: serial only, the board in hand)
//   nearby    CubionLink v0.2 over ESP-NOW (https://github.com/J0bot/cubion, software/protocol/CubionLink-v0.md):
//               HELLO [MAGIC 0x3141592653589793 : 8][PI_DEPTH : 1][CFC_VERSION : 1][PROTOCOL_VERSION : 1][UID : 16][RESOURCES : 8][CRC : 2]
//               other packets [MAGIC : 8][TYPE : 1][TTL : 1][SRC_UID : 16][DST_UID : 16][...]
//               0x02 HEARTBEAT every 100 ms, 0x03 GOODBYE after 500 ms of silence, 0x04 PI (the digits beyond 16)
//   π         PI_DEPTH = year - 2000, stored in EEPROM; +1 only when the device crosses New Year (00:00 Europe/Zurich) powered on and
//             time-synchronised (NTP): a forgotten device keeps its count, which dates it. 9,080 digits of π in flash (pi_chiffres.h).
//   screen    an I2C OLED (SH1106/SSD1306 at 0x3C, D2 = SDA, D1 = SCL) always shows the π count and the year
//   UID       no ID ROM on this board: the MAC (6 bytes) + the chip id (4 bytes), zero-padded, last byte 0x82
//
// Build and flash: `xb xerbot flasher [--wifi NAME --mdp PASSWORD] [--nom xion-3]`, or PlatformIO directly
// (XION_NOM, XION_WIFI, XION_MDP, XION_AP_MDP as environment variables). Passwords never go into a file.
// No maintained Rust toolchain exists for the ESP8266; the ESP32 family gets the Rust implementation.
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <ESP8266WebServer.h>
#include <WiFiUdp.h>
#include <espnow.h>
#include <EEPROM.h>
#include <Wire.h>
#include <time.h>
#include <U8g2lib.h>
#include "pi_chiffres.h"

#ifndef XION_NOM
#define XION_NOM "xion-3"
#endif
#ifndef XION_WIFI
#define XION_WIFI ""
#endif
#ifndef XION_MDP
#define XION_MDP ""
#endif
#ifndef XION_AP_MDP
#define XION_AP_MDP ""
#endif

static String nom = strlen(XION_NOM) ? XION_NOM : "xion-3";
ESP8266WebServer web(80);
WiFiUDP udp;
const uint16_t PORT_BONJOUR = 8731;

const uint8_t MAGIC[8] = {0x31, 0x41, 0x59, 0x26, 0x53, 0x58, 0x97, 0x93};
// l'année de cette version du firmware : la profondeur de départ (année − 2000) d'un appareil neuf
const int ANNEE_FW = (__DATE__[7] - '0') * 1000 + (__DATE__[8] - '0') * 100 + (__DATE__[9] - '0') * 10 + (__DATE__[10] - '0');
uint16_t piDepth = ANNEE_FW - 2000;   // le vrai nombre (jusqu'à 7 077 en 9077)
int anneeVue = 0;                     // l'année vue à l'heure pendant CE démarrage (0 = pas encore d'heure)
const uint8_t T_PI = 0x04;
U8G2_SH1106_128X64_NONAME_F_HW_I2C *oled = nullptr;
struct Memo { uint32_t magic; uint16_t depth; uint16_t annee; };
// le Wi-Fi reçu par le port série (xb xerbot wifi) : en EEPROM, à l'octet 16 ; il passe avant celui de la compilation
struct WifiMemo { uint32_t magic; char ssid[33]; char mdp[65]; };
WifiMemo wifiMemo;
String ligne;
uint8_t piByte() { return piDepth > 255 ? 255 : (uint8_t)piDepth; }
#define PI_DEPTH piByte()
const uint8_t CFC_VERSION = 0, PROTOCOL_VERSION = 0, T_HEARTBEAT = 0x02, T_GOODBYE = 0x03, LONG_HELLO = 37;
uint8_t UID[16];
uint8_t RESSOURCES[8];

struct Voisin { uint8_t uid[16]; uint8_t mac[6]; uint8_t depth; uint8_t commune; uint8_t res[8]; unsigned long vu; bool vivant; };
Voisin voisins[16];
int nVoisins = 0;
unsigned long dernierBonjour = 0, dernierEtat = 0, dernierBattement = 0;
bool point = false;
int aDireHello = 0;               // un HELLO à envoyer (hors du rappel ESP-NOW)
uint8_t perdu[16]; bool aDireAdieu = false;

uint16_t crc16(const uint8_t *d, int n) {
  uint16_t c = 0xFFFF;
  for (int i = 0; i < n; i++) { c ^= (uint16_t)d[i] << 8; for (int k = 0; k < 8; k++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1; }
  return c;
}

// les chiffres de π du MAGIC (un chiffre par quartet) jusqu'à la profondeur d
bool piCorrect(const uint8_t *m, int d) {
  for (int i = 0; i < d && i < 16; i++) {
    uint8_t a = (m[i / 2] >> (i % 2 ? 0 : 4)) & 0xF, b = (MAGIC[i / 2] >> (i % 2 ? 0 : 4)) & 0xF;
    if (a != b) return false;
  }
  return true;
}

uint8_t tous[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

void envoyerPi();
void envoyerHello() {
  uint8_t p[LONG_HELLO];
  memcpy(p, MAGIC, 8); p[8] = PI_DEPTH; p[9] = CFC_VERSION; p[10] = PROTOCOL_VERSION;
  memcpy(p + 11, UID, 16); memcpy(p + 27, RESSOURCES, 8);
  uint16_t c = crc16(p, 35); p[35] = c >> 8; p[36] = c & 0xFF;
  esp_now_send(tous, p, LONG_HELLO);
  envoyerPi();
}

void envoyerPaquet(uint8_t type, const uint8_t *dst, const uint8_t *charge, int n);
void envoyerPi() {
  if (piDepth <= 16) return;
  uint8_t c[202];
  c[0] = piDepth >> 8; c[1] = piDepth & 0xFF;
  int n = min((int)piDepth - 16, 200);
  for (int k = 0; k < n; k++) c[2 + k] = pgm_read_byte(PI_CHIFFRES + 16 + k);
  envoyerPaquet(T_PI, nullptr, c, 2 + n);
}

void envoyerPaquet(uint8_t type, const uint8_t *dst, const uint8_t *charge, int n) {
  uint8_t p[250];
  memcpy(p, MAGIC, 8); p[8] = type; p[9] = 64;
  memcpy(p + 10, UID, 16);
  if (dst) memcpy(p + 26, dst, 16); else memset(p + 26, 0xFF, 16);
  if (n > 0) memcpy(p + 42, charge, n);
  esp_now_send(tous, p, 42 + n);
}

String hex(const uint8_t *d, int n) { String s; char b[3]; for (int i = 0; i < n; i++) { snprintf(b, 3, "%02x", d[i]); s += b; } return s; }

String mac(const uint8_t *m) {
  char b[18];
  snprintf(b, sizeof b, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}

int trouver(const uint8_t *uid) { for (int i = 0; i < nVoisins; i++) if (memcmp(voisins[i].uid, uid, 16) == 0) return i; return -1; }

void entendu(uint8_t *m, uint8_t *data, uint8_t len) {
  if (len < 10 || memcmp(data, MAGIC, 2) != 0) return;   // pas même « 3.1 » : ce n'est pas du CubionLink
  if (len == LONG_HELLO) {
    uint16_t c = crc16(data, 35);
    if (data[35] != (c >> 8) || data[36] != (c & 0xFF)) return;
    uint8_t commune = min(data[8], PI_DEPTH);
    if (!piCorrect(data, commune)) return;               // π faux à la profondeur commune : on ne s'amarre pas
    int i = trouver(data + 11);
    if (i < 0) { if (nVoisins == 16) return; i = nVoisins++; aDireHello = 1; }
    else if (!voisins[i].vivant) aDireHello = 1;
    memcpy(voisins[i].uid, data + 11, 16); memcpy(voisins[i].mac, m, 6); memcpy(voisins[i].res, data + 27, 8);
    voisins[i].depth = data[8]; voisins[i].commune = commune; voisins[i].vu = millis(); voisins[i].vivant = true;
    return;
  }
  if (len < 42 || memcmp(data, MAGIC, 8) != 0) return;
  int i = trouver(data + 10);
  if (data[8] == T_PI && i >= 0 && len >= 44) {
    // [profondeur : 2][les chiffres 17… en ASCII] : on vérifie jusqu'à la profondeur commune
    uint16_t sa = (data[42] << 8) | data[43];
    uint16_t commune = min(sa, piDepth);
    int n = min((int)commune - 16, len - 44);
    for (int k = 0; k < n; k++) if (data[44 + k] != (char)pgm_read_byte(PI_CHIFFRES + 16 + k)) { voisins[i].vivant = false; return; }
    voisins[i].commune = commune > 255 ? 255 : commune;
    return;
  }
  if (data[8] == T_HEARTBEAT && i >= 0) { voisins[i].vu = millis(); if (!voisins[i].vivant) aDireHello = 1; voisins[i].vivant = true; }
  if (data[8] == T_GOODBYE && len >= 58) { int j = trouver(data + 42); if (j >= 0) voisins[j].vivant = false; }
}

String etat() {
  String s = "{\"nom\":\"" + nom + "\",\"puce\":\"ESP8266\",\"mac\":\"" + WiFi.macAddress() + "\",";
  s += "\"wifi\":\"" + String(point ? "point d'accès" : "réseau") + "\",\"ip\":\"" + (point ? WiFi.softAPIP().toString() : WiFi.localIP().toString()) + "\",";
  s += "\"rssi\":" + String(point ? 0 : WiFi.RSSI()) + ",\"uptime\":" + String(millis() / 1000) + ",\"memoire\":" + String(ESP.getFreeHeap()) + ",";
  s += "\"cubionlink\":{\"version\":" + String(PROTOCOL_VERSION) + ",\"pi_depth\":" + String(piDepth) + ",\"annee\":" + String(anneeVue) + ",\"uid\":\"" + hex(UID, 16) + "\"},\"voisins\":[";
  bool prem = true;
  for (int i = 0; i < nVoisins; i++) {
    if (!voisins[i].vivant) continue;
    if (!prem) s += ",";
    prem = false;
    s += "{\"uid\":\"" + hex(voisins[i].uid, 16) + "\",\"mac\":\"" + mac(voisins[i].mac) + "\",\"pi_depth\":" + String(voisins[i].depth) + ",\"commune\":" + String(voisins[i].commune) + "}";
  }
  return s + "]}";
}

// Une commande (une ligne), d'où qu'elle vienne : le port série (serie = vrai) ou HTTP (/cmd?l=…). Le Wi-Fi ne se change que par le port
// série : il faut tenir la carte en main ; par le réseau, n'importe qui sur le même Wi-Fi pourrait la débrancher de son réseau.
String commande(const String &ligne, bool serie) {
  if (ligne == "?" || ligne == "etat") return etat();
  if (ligne == "ping") return "{\"pong\":" + String(millis()) + "}";
  if (ligne.startsWith("wifi ") || ligne == "wifi-oublier") {
    if (!serie) return "{\"refuse\":\"le Wi-Fi se change par le port série\"}";
    if (ligne == "wifi-oublier") {
      memset(&wifiMemo, 0, sizeof wifiMemo); EEPROM.put(16, wifiMemo); EEPROM.commit();
      Serial.println("{\"ok\":\"wifi-oublier\"}");
      delay(200);
      ESP.restart();
    }
    int tab = ligne.indexOf('\t');
    String ss = tab > 5 ? ligne.substring(5, tab) : ligne.substring(5);
    String mp = tab > 5 ? ligne.substring(tab + 1) : "";
    memset(&wifiMemo, 0, sizeof wifiMemo);
    wifiMemo.magic = 0x57494649;
    ss.toCharArray(wifiMemo.ssid, sizeof wifiMemo.ssid);
    mp.toCharArray(wifiMemo.mdp, sizeof wifiMemo.mdp);
    EEPROM.put(16, wifiMemo); EEPROM.commit();
    Serial.println("{\"ok\":\"wifi\",\"ssid\":\"" + ss + "\"}");   // jamais le mot de passe
    delay(200);
    ESP.restart();
  }
  if (ligne.length() == 0) return "";
  return "{\"inconnu\":\"" + ligne + "\"}";
}

void setup() {
  Serial.begin(115200);
  delay(200);
  EEPROM.begin(160);
  EEPROM.get(16, wifiMemo);
  bool wifiRecu = wifiMemo.magic == 0x57494649 && wifiMemo.ssid[0];
  WiFi.mode(WIFI_AP_STA);
  WiFi.hostname(nom);
  if (wifiRecu || strlen(XION_WIFI)) {
    if (wifiRecu) WiFi.begin(wifiMemo.ssid, wifiMemo.mdp); else WiFi.begin(XION_WIFI, XION_MDP);
    for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) delay(250);
  }
  if (WiFi.status() != WL_CONNECTED) {
    point = true;
    WiFi.softAP(nom.c_str(), strlen(XION_AP_MDP) >= 8 ? XION_AP_MDP : nullptr);
  } else {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
  }
  MDNS.begin(nom.c_str());
  MDNS.addService("xion", "tcp", 80);
  web.on("/", []() { web.send(200, "application/json", etat()); });
  web.on("/cmd", []() { web.send(200, "application/json", commande(web.arg("l"), false)); });
  web.on("/healthz", []() { web.send(200, "application/json", "{\"status\":\"ok\",\"nom\":\"" + nom + "\"}"); });
  web.begin();
  udp.begin(PORT_BONJOUR);
  Memo mm; EEPROM.get(0, mm);
  if (mm.magic == 0x3141) piDepth = mm.depth; else { mm = {0x3141, piDepth, (uint16_t)ANNEE_FW}; EEPROM.put(0, mm); EEPROM.commit(); }
  configTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");
  Wire.begin(4, 5);
  Wire.beginTransmission(0x3C);
  if (Wire.endTransmission() == 0) { oled = new U8G2_SH1106_128X64_NONAME_F_HW_I2C(U8G2_R0); oled->begin(); }
  // l'UID (128 bits) : la MAC et l'identifiant de la puce ; les ressources (v0) : 1 cœur, RAM < 1 Mo (1), stockage < 1 Go (2)
  uint8_t m6[6]; WiFi.macAddress(m6); memset(UID, 0, 16); memcpy(UID, m6, 6);
  uint32_t id = ESP.getChipId(); memcpy(UID + 6, &id, 4); UID[15] = 0x82;
  memset(RESSOURCES, 0, 8); RESSOURCES[0] = 0x01 | (1 << 4); RESSOURCES[1] = 0x02;
  if (esp_now_init() == 0) {
    esp_now_set_self_role(ESP_NOW_ROLE_COMBO);
    esp_now_register_recv_cb(entendu);
    esp_now_add_peer(tous, ESP_NOW_ROLE_COMBO, 0, nullptr, 0);
  }
  envoyerHello();   // le premier message : π
  Serial.println(etat());
}

void loop() {
  MDNS.update();
  web.handleClient();
  unsigned long t = millis();
  if (aDireHello) { aDireHello = 0; delay(random(1, 40)); envoyerHello(); }
  if (t - dernierBattement >= 100) {
    dernierBattement = t;
    envoyerPaquet(T_HEARTBEAT, nullptr, nullptr, 0);
    for (int i = 0; i < nVoisins; i++) {
      if (voisins[i].vivant && t - voisins[i].vu > 500) {   // 5 battements manqués : débranché
        voisins[i].vivant = false;
        envoyerPaquet(T_GOODBYE, nullptr, voisins[i].uid, 16);
      }
    }
  }
  if (t - dernierBonjour > 5000) {
    dernierBonjour = t;
    envoyerHello();   // pour qui arrive (et pour xb) ; la spec fait HELLO au branchement, ici le « branchement » est radio
    IPAddress diff = point ? IPAddress(192, 168, 4, 255) : IPAddress((uint32_t)WiFi.localIP() | ~(uint32_t)WiFi.subnetMask());
    udp.beginPacket(diff, PORT_BONJOUR);
    udp.print(etat());
    udp.endPacket();
  }
  if (t - dernierEtat > 10000) { dernierEtat = t; Serial.println(etat()); }
  static unsigned long dernierPi = 0;
  if (t - dernierPi > 1000) {
    dernierPi = t;
    time_t now = time(nullptr);
    struct tm lt; localtime_r(&now, &lt);
    int an = lt.tm_year + 1900;
    if (an >= 2026) {
      if (anneeVue && an == anneeVue + 1) {   // le Nouvel An, passé allumé et à l'heure : un chiffre de π de plus
        piDepth++;
        Memo mm = {0x3141, piDepth, (uint16_t)an}; EEPROM.put(0, mm); EEPROM.commit();
        envoyerHello();
      }
      anneeVue = an;
    }
    if (oled) {   // l'écran : le nombre de chiffres de π, en grand, et l'année
      oled->clearBuffer();
      oled->setFont(u8g2_font_logisoso32_tn);
      String d = String(piDepth);
      oled->drawStr((128 - oled->getStrWidth(d.c_str())) / 2, 40, d.c_str());
      oled->setFont(u8g2_font_6x10_tf);
      char l[40];
      snprintf(l, sizeof l, "pi %c%c%c%c%c%c%c%c%c  %s", pgm_read_byte(PI_CHIFFRES), '.', pgm_read_byte(PI_CHIFFRES + 1), pgm_read_byte(PI_CHIFFRES + 2), pgm_read_byte(PI_CHIFFRES + 3), pgm_read_byte(PI_CHIFFRES + 4), pgm_read_byte(PI_CHIFFRES + 5), pgm_read_byte(PI_CHIFFRES + 6), pgm_read_byte(PI_CHIFFRES + 7), anneeVue ? String(anneeVue).c_str() : "----");
      oled->drawStr(0, 60, l);
      oled->drawStr(0, 9, nom.c_str());
      oled->sendBuffer();
    }
  }
  // le port série : des commandes, une par ligne (xb les envoie) : « ? » l'état ; « wifi <ssid><TAB><mot de passe> » ; « wifi-oublier »
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '?' && ligne.length() == 0) { Serial.println(etat()); continue; }
    if (c == '\r') continue;
    if (c != '\n') { if (ligne.length() < 128) ligne += c; continue; }
    Serial.println(commande(ligne, true));
    ligne = "";
  }
}
