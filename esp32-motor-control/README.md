# ESP32 Wireless 12V Motor Control

Wirelessly control a 12V DC motor from your phone's browser. The ESP32
drives the motor through an IBT-2 (BTS7960) H-bridge module and serves
the control page itself over WiFi (its own hotspot, or your home WiFi —
see below).

Tap **FORWARD** / **REVERSE** to start moving in that direction — the
motor keeps running with no need to hold the button down — plus a
**STOP** button, a speed slider (0-100%), 4 editable preset speed
buttons, and a customizable background (solid color or your own photo).

> **No automatic stop.** The motor keeps running at its last speed
> until you tap **STOP** or cut power — even if WiFi drops, the phone
> goes out of range, or the page is closed or backgrounded.

### Preset speed buttons

Tap one of the 4 preset buttons (default 25/50/75/100%) to jump the
speed slider straight to that value — if the motor is already running,
the new speed is sent immediately. Tap **✎ Edit presets**, then tap any
preset to type in a new value (0-100); tap **Done** to finish editing.
Your presets are saved in the browser's local storage, so they persist
across page reloads on that device (per browser/device — they aren't
synced anywhere).

### Background: color or your own photo

The controls sit on a frosted glass card so they stay readable over
anything behind them. Pick one of the 5 color swatches or use the
color well for any custom solid color, or tap **Choose image…** to use
a photo from your phone or computer instead — it's automatically
resized and compressed in the browser (max 1600px, JPEG) before being
saved, so even a large photo stays reasonably small. Tap **Clear
image** to go back to the solid color. Both are saved in local
storage, so they persist across reloads on that device (per
browser/device, not synced to other devices or to the ESP32 itself).

## Parts list

- ESP32 dev board (ESP32-DevKitC, WROOM-32, etc.) **or** an ESP32-S3
  board (ESP32-S3-DevKitC-1, etc.). The same sketch works on both; it
  picks the right pins for the board you select in the Arduino IDE.
- IBT-2 module (BTS7960-based 43A H-bridge driver) — this is what "BT-2"
  usually refers to
- 12V DC motor
- 12V power supply/battery sized for your motor's current draw
- Common ground wiring between the ESP32, the IBT-2 logic side, and the
  12V supply

## Wiring

| IBT-2 pin         | ESP32         | ESP32-S3      |
|-------------------|---------------|---------------|
| RPWM              | GPIO 27       | GPIO 4        |
| LPWM              | GPIO 26       | GPIO 5        |
| R_EN + L_EN (tied)| GPIO 25       | GPIO 6        |

The ESP32-S3 has no GPIO 25–27, so it uses GPIO 4/5/6 instead. The rest
of the wiring is the same for both boards:

| IBT-2 pin        | Connects to                                  |
|-------------------|-----------------------------------------------|
| VCC               | ESP32 3V3                                     |
| GND               | ESP32 GND **and** 12V supply GND (common ground) |
| B+                | 12V supply +                                  |
| B-                | 12V supply -                                  |
| M+ / M-           | Motor terminals                               |

```
                +-------------------+
                |       ESP32       |
                |                   |
                |  GPIO27 (RPWM) ---|-------> IBT-2 RPWM      (S3: GPIO4)
                |  GPIO26 (LPWM) ---|-------> IBT-2 LPWM      (S3: GPIO5)
                |  GPIO25 (EN)   ---|-------> IBT-2 R_EN + L_EN (S3: GPIO6)
                |  3V3           ---|-------> IBT-2 VCC
                |  GND           ---|----+--> IBT-2 GND
                +-------------------+    |
                                          |
                12V supply (-) ----------+
                12V supply (+) --------------> IBT-2 B+
                                12V supply (-) -> IBT-2 B-

                IBT-2 M+ / M- -----------------> Motor
```

**Important:** the ESP32's GND, the IBT-2's logic GND, and the 12V
supply's GND must all be tied together (a common ground), or the PWM
signals will be unreliable.

The BTS7960 chips on the IBT-2 already include internal free-wheeling
protection, so no external flyback diode is needed. Still, size your
12V supply and any fuse/wiring for the motor's actual stall current,
and keep the motor's power wiring separate from the ESP32's logic
wiring.

## Flashing the ESP32

1. In the Arduino IDE, install **esp32 by Espressif Systems** via
   Boards Manager (version 3.0.0 or newer — the sketch uses the newer
   pin-based `ledcAttach()`/`ledcWrite()` API).
   - If you're on the older 2.x core, replace the PWM setup in
     `driverInit()` with the legacy channel-based API:
     ```cpp
     ledcSetup(0, PWM_FREQ_HZ, PWM_RESOLUTION_BITS);
     ledcSetup(1, PWM_FREQ_HZ, PWM_RESOLUTION_BITS);
     ledcAttachPin(PIN_RPWM, 0);
     ledcAttachPin(PIN_LPWM, 1);
     ```
     and change `ledcWrite(PIN_RPWM, speed)` calls to use the channel
     number (`ledcWrite(0, speed)` / `ledcWrite(1, speed)`) instead of
     the pin number.
2. Open `esp32_motor_control.ino`.
3. Select your board and port under **Tools**:
   - Original ESP32: e.g. **ESP32 Dev Module**.
   - ESP32-S3: e.g. **ESP32S3 Dev Module**. If you plug the USB cable
     into the port labelled **USB** (not **UART/COM**), also set
     **Tools → USB CDC On Boot → Enabled**, or nothing shows up in the
     Serial Monitor (the motor still works either way).
4. (Optional) change `AP_SSID` / `AP_PASSWORD` at the top of the sketch.
   The password must be at least 8 characters.
5. Upload.

### Using it

1. Power on the ESP32 and the 12V supply.
2. On your phone, connect to the WiFi network `ESP32-Motor` (password
   `motor1234`, unless you changed them).
3. Open a browser and go to `http://192.168.4.1/`.
4. Tap **FORWARD** or **REVERSE** to start driving the motor in that
   direction — it keeps running on its own; adjust the slider to change
   speed while it runs; tap **STOP** (or the other direction button) to
   stop or switch direction.

## Compiling from the command line (optional)

If you prefer `arduino-cli` over the Arduino IDE, the sketch needs to
sit in a folder with the same name as the `.ino` file, so copy it out
first:

```sh
arduino-cli config add board_manager.additional_urls \
  https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32

mkdir -p build/esp32_motor_control
cp esp32_motor_control.ino build/esp32_motor_control/

arduino-cli compile --fqbn esp32:esp32:esp32 build/esp32_motor_control
```

For an ESP32-S3, use `--fqbn esp32:esp32:esp32s3` instead (add
`--board-options CDCOnBoot=cdc` if you're using the board's native USB
port).

Add `--upload -p <port>` (e.g. `-p /dev/ttyUSB0` or `-p COM3`) to
flash the board in the same step.

## Switching to your home WiFi instead of a hotspot

If you'd rather have the ESP32 join your existing WiFi network (so you
can control it from any device already on that network), copy
`secrets.example.h` to `secrets.h` in the same folder and fill in your
network name and password:

```cpp
#define STA_SSID "YOUR_WIFI_SSID"
#define STA_PASSWORD "YOUR_WIFI_PASSWORD"
```

`secrets.h` is listed in `.gitignore`, so your password stays off GitHub.
On boot the ESP32 tries your WiFi for 15 seconds; if it can't connect
(or `secrets.h` is missing) it falls back to its own `ESP32-Motor`
hotspot. The Serial Monitor (115200 baud) prints which address to open.
