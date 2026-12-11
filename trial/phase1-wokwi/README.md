# Phase 1: ESP32-S3 face on Wokwi (simulator)

Files: `sketch.ino` (firmware), `diagram.json` (wiring), `libraries.txt` (Arduino libraries).

## Run it in Wokwi

1. Go to https://wokwi.com and create a new **ESP32-S3** project.
2. Replace `sketch.cpp`/`sketch.ino` with the contents of `sketch.ino`.
3. Open `libraries.txt` in the project (or add the libraries from the Library Manager) so that Adafruit GFX and Adafruit SSD1306 are included.
4. Replace the `diagram.json` with the one here, then click **Start the simulation**.
5. Click the green button to cycle moods. Open the Serial Monitor and type `mood happy` to set one directly.

## Check before relying on it

- **Pin names:** Wokwi's ESP32-S3 part names (`GND.1`, `3V3`, etc.) may differ from what is written here. If a wire won't attach, click the pin in the editor and use the name it shows.
- **Touch sensor:** Wokwi has no TTP223, so the pushbutton stands in for it. Both give a digital high/low, so the code is the same.
- **Audio:** I have not verified whether Wokwi simulates the I2S mic (INMP441) or amplifier (MAX98357A). Audio needs real hardware, so this phase covers only the face and the touch input.
- **Wi-Fi/HTTPS:** not covered here; that is Phase 4.

## Hardware later

Wiring for the real board matches the diagram: OLED SDA on GPIO8, SCL on GPIO9, touch sensor signal on GPIO4 (set it to `INPUT_PULLUP` only if the module's output is open-drain; a TTP223 pushes its output high, so use a plain `INPUT` and change the `LOW`/`HIGH` check in `handleButton()` if the sensor reads inverted).
