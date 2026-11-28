# Do Not Disturb Desk Traffic Light

A small 3D-printed traffic light that sits on my desk and tells the people at home whether they can come talk to me.

![Red, yellow and green](images/cover.jpg)

| Color | Meaning |
|---|---|
| 🔴 Red | On a call, or audio is playing in my headphones. Don't come in. |
| 🟡 Yellow | In a focus block. Interrupt only if it matters. Blinks in the last 5 minutes. |
| 🟢 Green | Come find me. |
| Off | I'm away from the computer. |

The light only shows what the other person *can't* see. Just sitting at the computer isn't yellow, because they can see that.

## How it works

The board doesn't make any decisions. You set the color from a web page on your phone, or a computer sets it over USB. Both work at the same time.

### From your phone (no computer needed)

1. Plug the light into any USB power. On first power-up the green light breathes softly: that means it is waiting for Wi-Fi.
2. On your phone, join the Wi-Fi network **TrafficLight-XXXX**. The setup page should pop up; if not, open `http://192.168.4.1`.
3. Tap your home network (2.4 GHz only) and type its password. The page shows the light's new address.
4. Switch your phone back to your home Wi-Fi and open **http://trafficlight.local** (or the IP address it showed). Bookmark it.

Tap red, yellow or green. A color set from the page stays on until you change it, or for 30 min / 1 h / 2 h if you pick a timer. There is also blinking yellow, off, and a brightness slider.

To move it to another network, tap **Wi-Fi settings** on the page, or hold the board's **BOOT** button for 3 seconds. If you skip Wi-Fi setup and a computer is driving the light over USB, the hotspot closes after 10 minutes so it doesn't broadcast forever; send `W` over serial or hold BOOT for 3 seconds to reopen it. If your router is down when the light powers up, it opens the setup hotspot and keeps retrying your saved network once a minute; when the router is back, the hotspot closes by itself.

### From a computer over USB

For automation (turn red when the microphone is on, and so on), a script sends one letter over USB serial, about once a second:

| Letter | Effect |
|---|---|
| `R` | red |
| `Y` | yellow |
| `B` | blinking yellow |
| `G` | green |
| `O` | off |
| `?` | board replies `traffic-light` (to find the right serial port) |
| `I` | board prints its IP address |
| `W` | forget Wi-Fi and reopen the setup hotspot |

If nothing arrives for 15 seconds, a color set over USB turns itself off. That way it never gets stuck on an old color when the laptop sleeps or the cable comes out. While a computer is sending letters, it wins; the web page shows "controlled over USB".

Because all the rules live on the computer, you can change them without reflashing.

### The rules I use (checked in order)

1. **Red**: manual red (keyboard shortcut), the microphone is in use (dictation apps don't count), or real sound is coming out of the headphones
2. **Off**: no keyboard or mouse input for 5 minutes
3. **Yellow**: inside a focus block (a Google Calendar Focus Time event, or one started from a shortcut)
4. **Green**: everything else

My own sender script is tied to my personal setup, so it isn't here. The protocol is simple enough that a few lines will drive the light:

```python
# pip install pyserial
import serial, time
port = serial.Serial("/dev/cu.usbmodem1101", 115200)   # your port will differ
while True:
    port.write(b"G")      # replace with your own logic
    time.sleep(1)
```

## Parts

- Seeed Studio XIAO ESP32-C3
- 5 LEDs of WS2812B strip, 60 LEDs/m, **one uncut piece** (LEDs 0 / 2 / 4 light green / yellow / red; 1 and 3 stay off)
- 3 short wires, USB-C cable
- Filament: clear PETG for the lenses, black PLA for the body

Wiring: strip DIN → **D1**, 5V → 5V, GND → GND. Don't use D0: it's a boot strapping pin, and a strip on it can stop the board from booting.

Thread the wires through the pole **before** you solder.

| Strip on the back cover | Strip going into the housing | XIAO soldered |
|---|---|---|
| ![Strip on the back cover](images/strip-on-cover.jpg) | ![Strip going into the housing](images/strip-in-housing.jpg) | ![XIAO soldered](images/xiao-soldered.jpg) |

The strip sits in a channel on the inside of the back cover, so the LEDs line up with the lenses on their own.

## Firmware

[`firmware/traffic_light_fw/traffic_light_fw.ino`](firmware/traffic_light_fw/traffic_light_fw.ino). Needs the Adafruit NeoPixel library; Wi-Fi, the web server and the setup hotspot come with the ESP32 Arduino core.

```bash
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C3 firmware/traffic_light_fw
arduino-cli upload  --fqbn esp32:esp32:XIAO_ESP32C3 -p <port> firmware/traffic_light_fw
```

On power-up it flashes green, yellow, red once, so you can check the LEDs line up. Wi-Fi settings are saved on the board unencrypted; hold BOOT for 3 seconds to wipe them before giving the light away.

## 3D model

[`cad/traffic_light.scad`](cad/traffic_light.scad) is the full OpenSCAD source. Export each part:

```bash
cd cad
for p in housing cover lenses pole base plate; do
  openscad -D "part=\"$p\"" -o "$p.stl" traffic_light.scad
done
```

No supports needed. Print the lenses in clear PETG and everything else in black PLA. The pole screws into the base; the other parts push in and hold on crush ribs, so no glue.

## License

[CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/) — free to build, remix and share with credit, as long as it is not for commercial use (no selling prints, kits or files).
