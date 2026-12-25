# ESP32-S3 WiFi Motor Control

The ESP32-S3 version of [`../esp32-motor-control`](../esp32-motor-control).
It has the same web page and the same behavior. The only change is the
motor pins, because the ESP32-S3 has no GPIO 25–27.

See the [original README](../esp32-motor-control/README.md) for the
parts list, how to use the page, and the 12V power wiring.

## Wiring

| IBT-2 pin          | ESP32-S3 pin |
|--------------------|--------------|
| RPWM               | GPIO 4       |
| LPWM               | GPIO 5       |
| R_EN + L_EN (tied) | GPIO 6       |
| VCC                | 3V3          |
| GND                | GND **and** 12V supply GND (common ground) |
| B+ / B-            | 12V supply + / -  |
| M+ / M-            | Motor terminals   |

## Flashing

1. In the Arduino IDE, open `esp32s3_motor_control.ino`.
2. Under **Tools → Board**, pick **ESP32S3 Dev Module** (or your exact
   S3 board), and select its port.
3. If your USB cable is in the port labelled **USB** (not **UART/COM**),
   set **Tools → USB CDC On Boot → Enabled**. Otherwise nothing shows in
   the Serial Monitor (the motor still works).
4. Optional: to join your home WiFi, copy `secrets.example.h` to
   `secrets.h` in this folder and fill it in. `secrets.h` is git-ignored.
5. Upload, then open the Serial Monitor (115200 baud) to see which
   address to open in your browser.

From the command line:

```sh
arduino-cli compile --fqbn esp32:esp32:esp32s3 \
  --board-options CDCOnBoot=cdc esp32s3-motor-control
```
