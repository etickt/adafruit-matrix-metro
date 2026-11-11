# Adafruit MatrixPortal M4 (ADABOX 016) — WMATA Navy Yard Northbound Sign

A standalone project for the **Adafruit Matrix Portal Starter Kit (ADABOX 016 Essentials)** driving a **64×32 HUB75 RGB LED Matrix**.

Queries the live WMATA StationPrediction API for **Navy Yard–Ballpark (`F05`, Group `1` Northbound)** every 20 seconds and renders the 4-row station board:
* **Top Header (Red):** `LN   DEST      MIN`
* **Next 3 Northbound Trains:**
  * 2px vertical line color bar (**Green** for Green Line)
  * `DEST` (`Greenblt` / `MtVernSq`) in **Amber**
  * `MIN` right-aligned in **Amber** (or blinking **Red** for `ARR` / `BRD`)

## Configuration (`secrets.h` / `secrets.py`)

Wi-Fi and WMATA API credentials are kept out of version control:

1. Copy the template file:
   * **PlatformIO:** copy `include/secrets.example.h` to `include/secrets.h`
   * **Arduino IDE:** copy `sketch/secrets.example.h` to `sketch/secrets.h`
   * **CircuitPython:** copy `circuitpython/secrets.example.py` to `circuitpython/secrets.py`
2. Fill in your `WIFI_SSID`, `WIFI_PASSWORD`, and `WMATA_API_KEY`.

## Project Structure

* [`platformio.ini`](./platformio.ini) & [`src/main.cpp`](./src/main.cpp) — PlatformIO project for `adafruit_matrix_portal_m4` (uses `Adafruit Protomatter`, `Adafruit GFX`, `WiFiNINA`, and `ArduinoJson`).
* [`sketch/sketch.ino`](./sketch/sketch.ino) — Arduino IDE / `arduino-cli` sketch.
* [`circuitpython/code.py`](./circuitpython/code.py) — Drop-in CircuitPython script in case your MatrixPortal M4 is running CircuitPython (`CIRCUITPY` USB drive).
