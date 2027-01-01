# ESP8266 Offline MP3 Player 🎵

This is an offline MP3 player I built around a NodeMCU ESP8266, a microSD card socket, an audio amplifier, and physical buttons.

I wanted to keep the hardware simple, so I used a **bare SD-card socket wired directly to the ESP8266** instead of a ready-made SD-card module. I also added a **browser-based web remote** for controlling playback from a phone or computer.

The ESP8266 creates its own Wi-Fi network for the remote, so no internet connection or Wi-Fi router is needed.

## ✨ Features

- Plays MP3 files stored on a microSD card.
- Supports a **bare microSD socket** connected directly through SPI.
- Has an offline web remote that opens in a phone browser.
- Physical buttons for play/pause, previous, next, and volume.
- Web controls for playback, track selection, seeking, and volume.
- Shuffle and repeat modes.
- Upload MP3 files through the web page.
- Shows SD-card information and includes an option to recheck the card.
- Battery level indication using multiple ADC samples and software filtering.
- Shows an indication when the battery input appears to be disconnected.
- **Battery charging detection is not available:** the player estimates battery voltage/level only. It cannot tell whether the battery is currently charging or not.
- Wi-Fi is off when the player starts, to avoid keeping the access point running when it is not needed.

## 🌐 Using the web remote

1. Turn on the player.
2. Wi-Fi is off at startup. Hold the **Next** button to turn on the access point.
3. Connect your phone to the player's Wi-Fi:
   - **Name:** `ESP-MP3`
   - **Password:** `12345678`
4. Open **http://192.168.4.1/** in your browser.
5. The player page should open, and you can control the music from there.

Your phone may say that the Wi-Fi network has no internet. That is normal because the ESP8266 is only hosting the local control page.

> The password shown here is the default in my firmware. Change it in the code if you use or share this project.

## 🎛️ Physical button controls

| Button | Action |
|---|---|
| Play/Pause | Play or pause |
| Previous | Previous track |
| Volume − | Decrease volume |
| Next | Next track |
| Volume + | Increase volume |

Some buttons also have double-press and long-press actions:

- **Play/Pause:** double press resumes from the saved position.
- **Previous:** double press seeks backward; hold to turn Wi-Fi off.
- **Next:** double press seeks forward; hold to turn Wi-Fi on.
- **Volume − / Volume +:** holding changes the volume repeatedly.

### Button combinations

| Buttons pressed together | Action |
|---|---|
| Play/Pause + Next | Toggle shuffle |
| Play/Pause + Previous | Change repeat mode |
| Volume − + Volume + | Mute / unmute |
| Previous + Next | Restart current track |
| Previous + Volume + | Play a random track |
| Next + Volume − | Play the first track |

Release both buttons before using a combination again.

## 🔌 Wiring

### SD-card socket

The SD card uses SPI:

| NodeMCU pin | SD socket signal |
|---|---|
| D2 | CS |
| D5 | SCK |
| D6 | MISO |
| D7 | MOSI |

Connect the socket's power and ground correctly too. This project uses a **bare socket**, so check the exact socket pinout before wiring it. A bare socket does not automatically provide level shifting or power regulation.

### Audio

The firmware uses `AudioOutputI2SNoDAC`. The audio signal comes from **RX / GPIO3** and goes to the amplifier input. Connect the grounds together as required by the amplifier.

Do not connect a speaker directly to an ESP8266 GPIO pin.

### Physical buttons

| Button | NodeMCU pin | Connect when pressed |
|---|---|---|
| Play/Pause | D1 / GPIO5 | GND |
| Previous | D0 / GPIO16 | 3V3 |
| Volume − | D3 / GPIO0 | GND |
| Next | D4 / GPIO2 | GND |
| Volume + | D8 / GPIO15 | 3V3 |

**Important:** Some of these pins affect the ESP8266 boot mode. D3/GPIO0 and D4/GPIO2 must be HIGH during reset, while D8/GPIO15 must be LOW. Avoid holding these buttons while powering on or resetting the board.

D0/GPIO16 uses the ESP8266-specific `INPUT_PULLDOWN_16`; it does not have the usual internal pull-up.

More wiring details are in [docs/wiring.md](docs/wiring.md).

## 🔋 Battery monitoring

The battery reading is taken through A0. The firmware takes 40 ADC samples, one every 50 ms. It sorts the samples, removes the four highest and four lowest readings, averages the remaining 32 samples, and applies software smoothing (90% previous filtered value + 10% new reading). The page can also indicate when the battery input appears to be disconnected.

**Charging status is not checked.** There is no charging-detection circuit or charging-state measurement in this project, so the display cannot report whether the battery is charging, fully charged, or discharging. It only estimates the battery voltage/level from the A0 reading.

The voltage conversion needs to be calibrated for the exact NodeMCU board and divider being used. **Do not connect a battery directly to A0 without checking the board's input range and using a suitable voltage divider.** Check the voltage with a multimeter before relying on the reading.

This is only an approximate battery indication, not a precision battery gauge.

## 🧰 Arduino IDE setup

These are the Arduino IDE settings used for the NodeMCU ESP8266 in this project.

1. Install the **ESP8266 board package** in Arduino IDE.
2. Select **Tools → Board → ESP8266 Boards → NodeMCU 1.0 (ESP-12E Module)**.
3. Use these Tools menu settings:

| Arduino IDE setting | Selection |
|---|---|
| Board | NodeMCU 1.0 (ESP-12E Module) |
| Upload Speed | 115200 |
| CPU Frequency | 80 MHz |
| Crystal Frequency | 26 MHz |
| Flash Size | 4MB (FS: 2MB OTA: ~1019KB), if this matches the board's flash |
| lwIP Variant | v2 Lower Memory (IPv4; IPv6 disabled) |
| Debug Port | Disabled |
| Debug Level | None |
| Erase Flash | Only Sketch |

**About FS:** This project stores music on the external microSD card and does not use the ESP8266's internal LittleFS/SPIFFS filesystem. The FS value in the Flash Size menu only reserves part of the ESP8266's onboard flash; it is not the SD-card format. A 4MB flash layout is typical for NodeMCU boards, but check your exact board before selecting it.

**About lwIP / IPv4:** Select **v2 Lower Memory**. In the ESP8266 core this is the IPv4-only lwIP v2 option and uses less RAM than the higher-bandwidth option. If your installed core shows slightly different labels, choose the IPv4 / v2 Lower Memory equivalent.

If uploading at 115200 works reliably, keep it there. A faster upload speed may work on some boards, but is not required.

### Libraries

Install the **ESP8266Audio** library. The other libraries used here (`ESP8266WiFi`, `ESP8266WebServer`, `SPI`, `SD`, and `EEPROM`) are included with the ESP8266 Arduino core.

Download or open [`MP3_player.ino`](MP3_player_firmware/MP3_player.ino), select the board and settings above, then upload the sketch. If setting it up locally, place the file in a sketch folder named `MP3_player` so the folder and main `.ino` filename match.

## 💾 Preparing the SD card

1. Format the microSD card as FAT16 or FAT32.
2. Copy your MP3 files to the card.
3. Insert the card before turning on the player.
4. The firmware scans the card for MP3 files.

Use a card interface that is suitable for 3.3 V logic.

## 📁 Project files

```
ESP8266-Offline-MP3-Player/
├── MP3_player_firmware/
│   └── MP3_player.ino
├── docs/
│   └── wiring.md
├── README.md
└── LICENSE
```

## ⚠️ Notes

- Check the pinout of your own SD socket before wiring it.
- Check the A0 input range and calibrate the battery reading for your board.
- Battery charging detection is not implemented.
- Be careful with the ESP8266 boot pins when using the physical buttons.
- Check your amplifier's input requirements before connecting the audio signal.
- This is a personal hobby electronics project. Different ESP8266 boards or components may require slightly different wiring or settings.

## 📜 License

This project is released under the [MIT License](LICENSE).
