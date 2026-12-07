# Xion

> Everything that connects, in one layer.

The xion is the communication layer that every device of a xerboxion carries: a phone, a PC, a Raspberry Pi, a microcontroller, a cube.
Wherever two devices can reach each other (a cable, a radio, a network), the xion finds the link, opens it the same way, and keeps it.

Its base is **CubionLink**, the protocol between cubes ([J0bot/cubion](https://github.com/J0bot/cubion)): before any device is part of a
xion, two cubes already speak CubionLink face to face. The xion is what grows on top: more links, more devices, one network.

MIT License. Open standard, open implementation.

---

## What is in the xion

| layer | what | status |
|---|---|---|
| **CubionLink** | the base: `HELLO` opened by π, heartbeat, goodbye, routing, resources ([spec](https://github.com/J0bot/cubion/blob/main/software/protocol/CubionLink-v0.md)) | v0.2, implemented (ESP8266) |
| **π** | the digit count of π = the year − 2000; it dates every device ([spec](spec/XION-v0.md#π-the-age-of-a-device)) | implemented |
| **nearby** | ESP-NOW between microcontrollers | implemented (ESP8266) |
| **local network** | a status beacon in UDP, mDNS names, HTTP status | implemented |
| **serial and buses** | UART, USB, I²C, SPI, RS-485 | UART implemented; others planned |
| **radio** | Bluetooth LE, Wi-Fi, and every wave through a software-defined radio | planned |
| **wide area** | 4G/5G, GSM, satellite | planned |
| **consoles** | terminal sessions on every device, reachable as one: send to one, or to all | implemented (tmux) |
| **history** | everything the xion does, kept encrypted for its owner only | implemented (OpenPGP) |
| **plugins** | a xion is plugins: plug + ion; each link, driver or service is one | in progress |

## The goal: the whole xion in Rust

The xion is meant to be written entirely in Rust, from the microcontroller to the PC: one core (`clp`, the CubionLink protocol, and
`coeur`, a minimal node, both `no_std`) with an adapter per device. Today:

| part | language | next |
|---|---|---|
| `xb xion`, `xb xerbot`, tmux, the history, π | Rust (in `xb`) | done |
| ESP8266 reference firmware | C++ (Arduino) | stays: the ESP8266 has no maintained Rust toolchain |
| ESP32 (C3, S3, C6) | | Rust with `esp-hal` (proposed, next) |
| RP2040, SAMD21, STM32 | | Rust with their HAL crates (proposed) |
| `clp` and `coeur` crates | | Rust, `no_std`, shared by every target (proposed) |

## Repository

- [`spec/XION-v0.md`](spec/XION-v0.md): the xion specification (the beacon, the status document, π, the history, the consoles, the levels).
- [`firmware/esp8266/`](firmware/esp8266/): the reference firmware for the ESP8266 (Wi-Fi, mDNS, UDP beacon, HTTP, UART, CubionLink over
  ESP-NOW, π on an OLED). PlatformIO.
- [`pi/pi-9080.txt`](pi/pi-9080.txt): 9,080 digits of π (the leading 3 included), enough until the year 11079.

## Using it

The `xb` command line ([xerboxion-builds](https://github.com/J0bot/xerboxion-builds/releases)) speaks the xion:

```
xb xerbot                 the devices here: USB boards, and every xion beaconing on the network
xb xerbot flasher         flash the xion on an ESP8266 plugged in USB
xb xion pi                the π count of this device and the next increment
xb xion tmux              the consoles; xb xion tmux <session> <text>, or tout <text> for all
xb xion historique        the encrypted history (read it with your key: xb xion historique lire)
```

## Backward compatibility

The xion never breaks an older device. A device that does not know a field ignores it; a device that does not know a packet type ignores
it; two devices always negotiate down to what both understand (the π depth, the protocol version). Fields reserved today must be zero
and ignored. See the CubionLink rules in [J0bot/cubion](https://github.com/J0bot/cubion).
