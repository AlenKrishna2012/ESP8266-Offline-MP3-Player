# ESP8266 Offline MP3 Player 🎵

**A standalone ESP8266 MP3 player with a directly wired bare SD-card socket, an offline Wi-Fi web remote, physical button controls, shuffle/repeat modes, and battery monitoring.**

Turn a NodeMCU ESP8266 into a compact music player. Music is read from a microSD card; the ESP8266 creates its own Wi-Fi access point so a phone can control playback from a browser. **No internet connection, cloud service, or router is required.**

> This repository contains a hobby electronics project. The firmware is reported working on its author's hardware. Board variants, wiring, SD sockets, and library versions can behave differently, so check the wiring and test safely before powering your build.

## ✨ Features

- **Bare SD-card socket support:** uses the ESP8266's SPI interface and the Arduino SD library. The design can use a bare microSD socket wired directly to the NodeMCU instead of requiring a prebuilt SD-card module. Use a 3.3 V-compatible socket/card interface and verify the socket pinout.
- **Offline browser remote:** the ESP8266 hosts its own Wi-Fi access point and serves the player interface locally.
- **No internet needed:** connect a phone directly to the player's access point and open the local IP address.
- **MP3 playback from SD:** scans the card for MP3 tracks and plays them through the audio output.
- **Web controls:** playback, track selection, seek, volume, shuffle, loop mode, SD information, recheck, and MP3 upload.
- **Physical buttons:** play/pause, previous, next, volume up, and volume down.
- **Button combinations:** quick simultaneous presses provide extra controls (see below).
- **Shuffle and repeat:** shuffle, loop off, loop all, and loop one.
- **Battery indication:** filtered ADC readings, approximate battery percentage, and disconnected indication. The ADC scaling must be calibrated for the actual NodeMCU board and external divider.
- **Wi-Fi off at startup:** the access point is enabled only when requested using the configured button action.

## 🌐 Using the offline web remote

1. Power on the player. Wi-Fi is off by default.
2. Use the configured **Next long-press** action to enable the ESP8266 access point.
3. On your phone, connect to:
   - **Wi-Fi name:** `ESP-MP3`
   - **Default password:** `12345678`
4. Open this address in your browser: **http://192.168.4.1/**
5. Use the web player to control playback and manage tracks on the SD card.

The web interface is hosted by the ESP8266 itself. Your phone may show “No internet”; that is expected while connected directly to the player.

**Security note:** change the default AP password in the firmware before sharing or deploying the device. This is a local hobby-device control page, not an internet-facing service.

## 🎛️ Physical button controls

| Button | Short press | Double press / long press |
|---|---|---|
| Play/Pause | Play or pause | Double press resumes the saved position |
| Previous | Previous track | Double press seeks backward; long press turns Wi-Fi off |
| Volume − | Decrease volume | Hold to decrease repeatedly |
| Next | Next track | Double press seeks forward; long press turns Wi-Fi on |
| Volume + | Increase volume | Hold to increase repeatedly |

### Simultaneous button combinations

| Press together | Action |
|---|---|
| Play/Pause + Next | Toggle shuffle |
| Play/Pause + Previous | Cycle loop mode |
| Volume − + Volume + | Mute / unmute |
| Previous + Next | Restart current track |
| Previous + Volume + | Play a random track |
| Next + Volume − | Play the first track |

The combinations are detected as simultaneous presses; release both buttons before using the same combination again.

## 🔌 Hardware and wiring

### Main connections

| NodeMCU pin | Connection |
|---|---|
| D2 | SD-card chip select (CS) |
| D5 | SD-card SPI clock (SCK) |
| D6 | SD-card SPI MISO |
| D7 | SD-card SPI MOSI |
| RX / GPIO3 | Audio signal output from `AudioOutputI2SNoDAC` to the amplifier input |
| GND | Common ground |

The SD socket also needs the correct 3.3 V supply and ground connections. **Check the exact pinout of your bare socket before wiring it.** Do not assume the physical pin order from a different socket or breakout.

The firmware uses these physical buttons:

| Function | NodeMCU pin | Electrical press |
|---|---|---|
| Play/Pause | D1 / GPIO5 | Connect to GND |
| Previous | D0 / GPIO16 | Connect to 3V3 |
| Volume − | D3 / GPIO0 | Connect to GND |
| Next | D4 / GPIO2 | Connect to GND |
| Volume + | D8 / GPIO15 | Connect to 3V3 |

**Boot-pin warning:** D3/GPIO0 and D4/GPIO2 must be HIGH during reset; D8/GPIO15 must be LOW during reset. Do not hold these buttons while powering on or resetting. GPIO16 (D0) uses the ESP8266-specific `INPUT_PULLDOWN_16`, not a normal internal pull-up. The firmware also reconfigures D4 and D8 after audio initialization; verify this behaviour on your exact board.

### Audio amplifier

The firmware uses `AudioOutputI2SNoDAC`, with its audio signal on RX/GPIO3. Connect this signal and a suitable common ground to the amplifier input according to the amplifier board's documentation. Do not connect a speaker directly to the ESP8266 GPIO.

### Battery monitoring

Battery monitoring uses A0 and software filtering. **Do not connect a battery directly to A0 based only on the example scale in the sketch.** NodeMCU boards have different A0 input ranges and divider circuits. Verify your board's A0 circuit and design a suitable external divider so the ADC input never exceeds its permitted voltage. Calibrate the firmware reading against a multimeter. Battery percentage is an estimate, not a precision fuel gauge or charging detector.

For a more detailed pin list, see [docs/wiring.md](docs/wiring.md).

## 🧰 Software requirements

- Arduino IDE
- ESP8266 board support package
- ESP8266Audio library (provides `AudioFileSourceSD.h`, `AudioGeneratorMP3.h`, and `AudioOutputI2SNoDAC.h`)
- ESP8266 core libraries: ESP8266WiFi, ESP8266WebServer, SPI, SD, and EEPROM

Select the NodeMCU ESP8266 board profile that matches your hardware, install the required libraries, open `MP3_player.ino`, and upload it.

## 💾 SD-card preparation

- Format the card as FAT16 or FAT32.
- Copy MP3 files to the card.
- Insert the card before powering on the player.
- The firmware scans for MP3 files and reports SD-card information in the web interface.

Use a card and socket that operate at 3.3 V logic. Some bare sockets expose only the card contacts and need correct external wiring; they do not automatically provide level shifting or power regulation.

## 📁 Repository layout

```
ESP8266-Offline-MP3-Player/
├── MP3_player.ino
├── README.md
├── LICENSE
└── docs/
    └── wiring.md
```

## ⚠️ Notes and limitations

- The default access-point password is intentionally documented here; change it before distributing your firmware.
- Battery voltage scaling depends on the exact NodeMCU board and external divider. Calibrate before relying on low-battery behaviour.
- Boot-strap pins need their required reset levels; avoid pressing the affected buttons during startup.
- Audio output and amplifier wiring must be checked against the amplifier module's input requirements.
- This is a hobby project, not a certified consumer audio or battery-management product.

## 📜 License

Released under the [MIT License](LICENSE). You may use, modify, and distribute the project under the terms of that license; retain the copyright and license notice.

---

**Search keywords:** ESP8266 MP3 player, NodeMCU music player, offline MP3 player, bare microSD socket SPI, SD card audio player, ESP8266 web remote, Arduino MP3 player, offline Wi-Fi audio control.
