# Xion v0 Specification (draft, 2026-12-07)

The xion is the communication layer of a xerboxion. This document specifies what is implemented today; anything marked (proposed) is
not decided yet. Rule of evolution: backward compatible, always.

## 1. Base: CubionLink

Between two devices that can exchange bytes directly, the first message is a CubionLink `HELLO`
([CubionLink v0.2](https://github.com/J0bot/cubion/blob/main/software/protocol/CubionLink-v0.md)). The transport does not matter:
RS-485 on cube faces, ESP-NOW, UDP, USB serial, BLE. The xion adds what is needed when devices are not face to face.

## 2. π: the age of a device

- `PI_DEPTH = year − 2000` (26 in 2026, 27 from 2027-01-01 00:00 Europe/Zurich, the same instant for every device; 7,077 in 9077).
- Stored in non-volatile memory. A device adds one digit only if it crosses New Year powered on and time-synchronised. A device that
  was off keeps its number: the count dates it (a device at 27 in 2029 has been asleep since 2027).
- Each device counts with its own clock; a travelling device drifts from the Earth count, and the gap is meaningful.
- A device keeps at least 9,077 digits of π ([pi/pi-9080.txt](../pi/pi-9080.txt)).
- A device with a screen always shows its count and the year; one without exposes them in its status document (§ 4).

## 3. The beacon (local network)

Every 5 seconds a device broadcasts its status document (§ 4) as one UDP datagram to port **8731** (the subnet broadcast address; in
access-point mode, 192.168.4.255). Listeners (for example `xb xerbot`) bind port 8731 and collect the documents. A device also registers
`<name>.local` in mDNS, with the service `_xion._tcp` on port 80.

## 4. The status document

Served as JSON on `GET /` (HTTP, port 80), sent in the beacon, and printed on the UART (115200 baud) every 10 s or on `?`.

```json
{
  "nom": "xion-3",
  "puce": "ESP8266",
  "mac": "AA:BB:CC:DD:EE:FF",
  "wifi": "réseau",
  "ip": "192.168.1.42",
  "rssi": -61,
  "uptime": 3600,
  "memoire": 41000,
  "cubionlink": { "version": 0, "pi_depth": 26, "annee": 2026, "uid": "<32 hex>" },
  "voisins": [ { "uid": "<32 hex>", "mac": "aa:bb:cc:dd:ee:ff", "pi_depth": 26, "commune": 26 } ]
}
```

Readers ignore fields they do not know. `GET /healthz` answers `{"status":"ok","nom":"…"}`.

## 5. The consoles

Every device may run terminal sessions (tmux today). The xion lists them and can send a line to one session or to all:

- if the session is waiting for a command (a shell), the first word must exist; a one-letter typo (insertion, deletion, substitution or
  swap) is corrected and reported; otherwise nothing is sent;
- if a program runs in it (an editor, an agent), the text is sent as is, like a message.

(proposed) Sessions of other devices appear in the same list through the xion.

## 6. The history

Everything the xion does (a line sent to a console, a service started or stopped, a device flashed) becomes one entry:

```json
{ "t": "2026-12-07T05:21:44Z", "machine": "<hostname>", "quoi": "tmux <session>", "texte": "<what was sent>" }
```

Each entry is encrypted with OpenPGP for the owner's **public** key only and stored as `<xerboxion>/xion/historique/<nanoseconds>.gpg`.
The device never holds the private key (it lives on the owner's personal cube, a USB key): it can write the history, never read it. Nothing
is kept in clear; without a key, nothing is kept. Encrypted entries can be copied anywhere (other devices, backups) without revealing
anything. (proposed) Replication of the entries between the owner's devices over the network.

## 7. Levels

Programming languages are high level or low level. The xion counts its own levels, each in its own dimension: high level, low level,
then `xb`, then `.xos`, then **the xion level**, where every protocol (USB, UART, I²C, radio) is native. (proposed) The first run of
`xb xion` asks what to add to this device and analyses what is available.

## 8. Plugins

A xion is plugins: plug + ion. Each link, driver or service is a plugin with a manifest of what it gives and what it needs; two plugins
together are a xion. (proposed) The plugin manifest reuses the CubionLink catalogue (§ docking, step 4): name, direction, type, unit,
rate, glyph.

## 9. Naming

Devices are named `xion-<n>` for now (base-64 names proposed later). The name is the hostname, the mDNS name, and the access-point SSID.
