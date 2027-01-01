# Wiring reference

This is a pin reference for the firmware in `MP3_player.ino`. Verify your exact NodeMCU board and bare microSD socket pinout before wiring.

## Bare microSD socket (SPI)

| SD socket signal | NodeMCU |
|---|---|
| CS / DAT3 | D2 |
| SCK / CLK | D5 |
| MISO / DO | D6 |
| MOSI / DI | D7 |
| VCC | Regulated 3.3 V |
| GND | GND |

The project uses the Arduino `SD.h` library and SPI. A bare socket does not necessarily include a regulator or level shifters. Use 3.3 V-compatible wiring and keep the SPI wiring short and sound.

## Buttons

| Function | Pin | Press connection |
|---|---|---|
| Play/Pause | D1 / GPIO5 | GND |
| Previous | D0 / GPIO16 | 3V3 |
| Volume − | D3 / GPIO0 | GND |
| Next | D4 / GPIO2 | GND |
| Volume + | D8 / GPIO15 | 3V3 |

### Boot requirements

- D3/GPIO0 must be HIGH at reset.
- D4/GPIO2 must be HIGH at reset.
- D8/GPIO15 must be LOW at reset.
- Do not hold these buttons during power-on or reset.
- D0/GPIO16 uses `INPUT_PULLDOWN_16`; it does not have a normal internal pull-up.

## Audio

The sketch uses `AudioOutputI2SNoDAC` and routes the signal to RX/GPIO3. Connect it to the input of a suitable amplifier as specified by that amplifier's documentation. Use a common ground. Never drive a speaker directly from the ESP8266 pin.

## Battery ADC

A0 measurement requires a divider appropriate for the exact board. NodeMCU variants differ in their onboard A0 divider and maximum external input voltage. Do not connect a battery until you have verified the A0 circuit and calculated a safe divider. Calibrate the firmware scale with a multimeter.
