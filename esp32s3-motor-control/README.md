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

If the IDE offers to move the sketch into a folder named
`esp32s3_motor_control`, say yes (see below for why), and keep
`secrets.h` next to the `.ino` in that new folder.

## Compiling from the command line (optional)

Arduino requires a sketch's folder to have exactly the same name as its
`.ino` file. This folder is `esp32s3-motor-control` (dashes) but the
sketch is `esp32s3_motor_control.ino` (underscores), so `arduino-cli`
refuses to open it here with "main file missing from sketch". Copy the
sketch (and your `secrets.h`, if you made one) into a folder with the
matching name first. From the repository root:

```sh
mkdir -p build/esp32s3_motor_control
cp esp32s3-motor-control/esp32s3_motor_control.ino build/esp32s3_motor_control/
cp esp32s3-motor-control/secrets.h build/esp32s3_motor_control/ 2>/dev/null || true

arduino-cli compile --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc \
  build/esp32s3_motor_control
```

On Windows (Command Prompt), the same steps are:

```bat
mkdir build\esp32s3_motor_control
copy esp32s3-motor-control\esp32s3_motor_control.ino build\esp32s3_motor_control\
copy esp32s3-motor-control\secrets.h build\esp32s3_motor_control\

arduino-cli compile --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc build\esp32s3_motor_control
```

Add `--upload -p <port>` (e.g. `-p COM18` or `-p /dev/ttyACM0`) to
flash the board in the same step. `CDCOnBoot=cdc` is for the board's
native **USB** port; drop it (use `--fqbn esp32:esp32:esp32s3`) if
you're using the **UART/COM** port. If you edit `secrets.h` later, copy
it into `build/esp32s3_motor_control/` again before recompiling.

If `arduino-cli` isn't on your PATH, the Arduino IDE ships a copy, e.g.
on Windows at
`%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe`.
