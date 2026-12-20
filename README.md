# DIY Gear Indicator

**An RP2040-powered, USB-connected gear display for sim racing, with a large red seven-segment digit and two independent shift-light LEDs.**

Built for **SimHub** and **SimTools GameDash**. A single firmware supports both applications automatically, so switching between them does not require reflashing the RP2040.

**Firmware:** Dual v6 · **SimHub plugin:** v1.8 · **Hardware:** RP2040 · **Power:** USB 5 V

---

## Contents

- [Features](#features)
- [Hardware](#hardware)
- [Firmware installation](#firmware-installation)
- [SimTools GameDash setup](#simtools-gamedash-setup)
- [Serial protocol reference](#serial-protocol-reference)
- [SimHub setup](#simhub-setup)
- [Power management](#power-management)
- [Troubleshooting](#troubleshooting)
- [Project files and status](#project-files-and-status)

## Features

| Feature | Description |
| :--- | :--- |
| **Gear display** | Large 2.3-inch red seven-segment display for gears 1–9, neutral and reverse |
| **Dual software support** | Automatically handles SimHub Standard Serial and SimTools GameDash ASCII messages |
| **Shift lights** | Two red LEDs warn when the engine reaches the configured RPM threshold |
| **Independent brightness** | Separate brightness adjustments for the display and shift lights |
| **Neutral delay** | Suppresses short neutral indications during gear changes without delaying the next engaged gear |
| **Smooth flashing** | Generates the shift-light blink rhythm on the RP2040 rather than relying on telemetry update timing |
| **USB-powered** | On-board 5 V to 12 V step-up regulator with an adjustable hardware current-limiting switch |
| **Power management** | Phase-staggered PWM, coordinated load limiting and automatic shutdown on loss of data |
| **SimHub device integration** | Custom settings tab, live preview and a built-in hardware test mode |

## Hardware

### Main components

| Component | Purpose |
| :--- | :--- |
| RP2040-Zero or compatible RP2040 board | USB connection, telemetry decoding and control |
| Foryard FYS-23011BUHR-21 | 2.3-inch common-anode red seven-segment display |
| STP16CP05MTR | 16-channel constant-current LED sink driver |
| Pololu U3V16F12 / #4945 | 12 V step-up converter |
| AP22653W6-7 | High-side power switch with programmable current limit and fault output |
| Two red LEDs | Shift-light indicators |
| 1 kΩ R-EXT | Nominal 20 mA on-state current per driver output |
| 82 kΩ R-ILIM | Hardware current-limit programming on the AP22653 |

```mermaid
flowchart LR
    PC["PC / racing sim"] -->|"USB data"| MCU["RP2040"]
    USB["USB 5 V"] --> SW["AP22653 current-limited switch"]
    USB --> MCU
    SW --> BOOST["Pololu 12 V boost"]
    BOOST --> DISP["7-segment display"]
    SW --> SHIFT["Two shift LEDs"]
    MCU -->|"CLK / SDI / LE / OE"| DRIVER["STP16CP05"]
    DISP --> DRIVER
    SHIFT --> DRIVER
    MCU -->|"Enable"| SW
    SW -->|"Fault"| MCU
```

The display has a common anode connected to the 12 V supply. The STP16CP05 sinks current from the individual LED cathodes. The shift LEDs are supplied from the switched 5 V rail. All circuitry shares a common ground.

### RP2040 pinout

GPIO numbers below refer to the **RP2040 GPIO numbers**, not the physical board pad numbers.

| GPIO | Signal | Connection |
| ---: | :--- | :--- |
| GP2 | CLK | STP16CP05 clock |
| GP3 | SDI | STP16CP05 serial data |
| GP4 | LE | STP16CP05 latch enable |
| GP5 | OE | STP16CP05 output enable, active LOW |
| GP6 | BOOST_EN | AP22653 enable, active HIGH |
| GP7 | FAULT | AP22653 fault output, active LOW |

### Segment mapping

The firmware is configured for the rotated display used on the current PCB revision (`DISPLAY_ROTATED_180 = true`).

| Segment | Driver output |
| :---: | :---: |
| A | OUT3 |
| B | OUT4 |
| C | OUT5 |
| D | OUT0 |
| E | OUT1 |
| F | OUT2 |
| G | OUT6 |
| Shift light 1 | OUT8 |
| Shift light 2 | OUT9 |

The decimal point is not used. If the physical display orientation is changed, verify the segment mapping before operation.

### Enclosure

The prototype uses a black 3D-printed enclosure with a thin, light-transmitting PLA front. This creates a dark appearance when the display is off, without requiring a separate acrylic window. The achievable transmission depends on the filament and wall thickness. A smooth build plate gives a smoother visible front; test the material and layer count first.

## Firmware installation

### Requirements

- [Arduino IDE](https://www.arduino.cc/en/software)
- [Arduino-Pico core by Earle F. Philhower](https://github.com/earlephilhower/arduino-pico)
- A USB data cable

### Flash the RP2040

1. Open **File → Preferences** in Arduino IDE.
2. Add the following URL under **Additional Boards Manager URLs**:

   ```text
   https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json
   ```

3. Install the Raspberry Pi Pico/RP2040 board package in Boards Manager.
4. Open `GearIndicator_Dual_v6.ino` and select the board matching your RP2040-Zero or compatible hardware.
5. Under **Tools → USB Stack**, select **Pico SDK**. The sketch uses the USB API of this core.
6. Close SimHub, GameDash and any serial terminals before uploading.
7. Upload the firmware and reconnect the device.

No external LED library is required.

If normal upload is unavailable, enter the board's BOOTSEL mode by holding BOOT while connecting USB (or use the board's equivalent BOOT/RESET sequence). An RP2040 bootloader volume is normal; upload the matching UF2 or use the Arduino upload flow.

The running firmware identifies itself as **`SHd, Gear Indicator`** with a board-specific USB serial number.

> [!IMPORTANT]
> The same firmware works with SimHub and GameDash. Only one host application can open the COM port at a time. Close the other application before switching.

---

## SimTools GameDash setup

[SimTools](https://simtools.us/) can drive the Gear Indicator through a standard USB serial connection. **No SimHub installation, custom SimHub plugin or additional RP2040 firmware is required when using GameDash.**

This section covers both the separate Game Dash application in **SimTools 2** and the integrated **Dash** configuration in **SimTools 3**. It does not describe the separate SymProjects SimDash product.

### What gets transmitted?

GameDash reads gear and RPM data from the game plugin and inserts the values into a short ASCII message.

```text
!G<GEAR>,<RPM_PERCENT>,<DISPLAY_BRIGHTNESS>,<NEUTRAL_DELAY>,<SHIFT_BRIGHTNESS>;
```

For example, the following is a complete message as received by the RP2040:

```text
!G4,98,100,180,10;
```

This means **gear 4**, engine speed at **98% of maximum RPM**, maximum display brightness, a **180 ms** neutral delay and **10% shift-light brightness**.

The RP2040 handles the display rendering, neutral filtering, shift-light flashing and power management locally. GameDash does not need to generate individual segment or blink states.

### 1. Configure the serial connection

| Setting | Value |
| :--- | :--- |
| Interface | Serial / COM |
| COM port | Select the port assigned to your Gear Indicator |
| Baud rate | **115200** |
| Data bits | 8 |
| Parity | None |
| Stop bits | 1 |
| Flow control | None |
| Output | Printable ASCII / integer text fields, not binary or hexadecimal |
| Output rate | **20 ms** recommended; 50 ms also works as a starting point |
| Startup output | Leave empty |
| Shutdown output | `!OFF;` |

Check Windows Device Manager if you are unsure which COM port is assigned. Ports may differ between computers.

### 2. Find the game's telemetry fields

The two useful inputs are:

- **Gear** — the current selected gear.
- **RPM percent** — engine speed relative to maximum RPM, on a scale from 0 to 100.

Start a supported game and confirm that the respective telemetry values update.

> [!NOTE]
> The available dash values depend on the SimTools game plugin. A game may provide gear without providing normalized RPM. In that case the gear display still works; send a fixed RPM value of 0 to disable the shift lights.

### SimTools 3 — integrated Dash

1. Install the appropriate game plugin and the Serial Interface plugin if required.
2. Open the **Dash** configuration for the game.
3. In the **Position** section, select **Gear** and note its displayed Dash Code.
4. In the **RPM** section, select **Max Percent**, if provided, and note its Dash Code.
5. Click **Output Settings** for the dash project you want to use.
6. Configure its serial connection using the table above.
7. Enter the output template in **Interface - Output**:

   ```text
   !G<GEAR_CODE>,<RPM_CODE>,100,180,10;
   ```

   Replace `GEAR_CODE` and `RPM_CODE` with the actual codes shown in your SimTools interface, retaining the angle brackets. The names above are placeholders, not literal SimTools commands.

8. Set **Output Rate** to 20 ms, enter `!OFF;` as **Shutdown - Output**, and save the profile.
9. Start the game and verify that the displayed gear follows the in-game gear.

If the RPM value is not available, use this simpler template:

```text
!G<GEAR_CODE>,0,100,180,0;
```

For details on Dash Codes, output rules and the output configuration interface, see the [official SimTools v3 manual](https://simtools.us/wp-content/uploads/2024/02/SimTools-v3.pdf#page=108).

### SimTools 2 — separate Game Dash application

1. Install the **Game Dash** companion application and the appropriate SimTools 2 game plugin.
2. In SimTools Game Manager, open **Dash** settings and enable Game Dash output. This requires a license that supports Game Dash.
3. Start Game Dash and the configured game.
4. Find the fields named `Dash1`, `Dash2`, `Dash3`, etc. that show the live gear and normalized RPM. The assignments depend on the game plugin.
5. Select the serial interface and enter the connection settings above.
6. Configure **Interface Output** with the corresponding fields.

For example, **only if** gear is in `Dash3` and RPM percent is in `Dash4`:

```text
!G<Dash3>,<Dash4>,100,180,10;
```

For gear only:

```text
!G<Dash3>,0,100,180,0;
```

Use the actual field numbers from your game. Save and enable the output, and check that the display responds.

See the [SimTools v2.5 manual, Game Dash section](https://simtools.us/wp-content/uploads/2020/10/SimToolsUserManual-v2.5.pdf#page=98) and [official downloads](https://simtools.us/downloads-links/).

### Configuring the shift lights

The GameDash implementation uses the following default settings:

| Setting | Default |
| :--- | :--- |
| Activation threshold | 95% of maximum RPM |
| Blink rate | 5 Hz |
| Shift-light brightness | 10% when omitted |
| Activation in neutral or reverse | Disabled |

The RPM field must contain a normalized value in the range **0–100**, not engine speed in raw RPM.

If your game only supplies raw engine speed, use the GameDash command editor/output rules to convert that value to percent. For example, with a fixed maximum of 8,000 RPM, the conversion is:

```text
rpm_percent = clamp(rpm / 8000 * 100, 0, 100)
```

In SimTools 3, equivalent output rules for that example are:

```text
MAP 0 8000 0 100
CLAMP 0 100
ROUND 0
```

Choose the correct maximum RPM for the car. If the source already reports 0–100%, do not scale it a second time. If it reports a 0–1 fraction, multiply by 100. Verify the resulting value in the output tester.

For the custom PCB, **1–10% GameDash shift-light brightness is the recommended starting range**; the two individual red LEDs are very bright. Start with a low value and check operation under maximum display load.

> [!IMPORTANT]
> GameDash brightness values are direct protocol percentages, not the rescaled SimHub slider. A GameDash shift value of 10 corresponds approximately to 100% on the SimHub v1.8 shift-light slider. The GameDash threshold and blink rate are firmware constants (`GAMEDASH_SHIFT_PERCENT` and `GAMEDASH_FLASH_HZ`); they are not adjustable by the five-field message.

### Neutral delay and gear changes

Some games briefly report neutral while a transmission is changing gears. The neutral delay avoids displaying this transient indication.

```text
Game telemetry:   3 ───── N ── 4 ─────────
Gear Indicator:   3 ────────── 4 ─────────
                          <180 ms
```

- A new forward or reverse gear appears without an intentional filtering delay.
- Neutral is displayed as a dash (`-`) only if it persists for the configured interval.
- The delay applies only to transitions into neutral.
- Set the delay to 0 to disable this filter.

The actual display response still depends on telemetry and serial update timing.

## Serial protocol reference

The ASCII interface also works with a serial terminal or a custom application. It automatically becomes active upon receipt of a valid message.

### Command format

```text
!Ggear[,rpmPercent[,displayBrightness[,neutralDelayMs[,shiftBrightness]]]];
```

The square brackets in this reference denote optional trailing fields; do not transmit the brackets. Each message starts with `!G`, ends with `;`, and uses commas as field separators. No checksum, acknowledgment or line ending is required. Decimal fractions are accepted and truncated by the firmware; use a period as the decimal separator.

| Field | Accepted values | Default when omitted |
| :--- | :--- | :--- |
| Gear | 1–9, 0/N/-, R/-1/255 | Required |
| RPM percent | 0–100 | 0 |
| Display brightness | 0–100 | 65 |
| Neutral delay | 0–500 ms | 180 |
| Shift-light brightness | 0–100 | 10 |

The firmware imposes additional physical PWM and load limits. Values above 50 for shift-light brightness are capped by the firmware; 10 is the recommended practical maximum for this hardware.

| Message | Result |
| :--- | :--- |
| `!G3;` | Show gear 3 using default settings |
| `!G8,0,50,180,0;` | Show 8 at 50% brightness, shift lights off |
| `!G4,98,100,180,10;` | Show 4 with active shift lights |
| `!G0,0,65,180,0;` | Show neutral as a dash after the delay |
| `!G-1;` | Show reverse as a lowercase-style `r` |
| `!G3,0,100,0,0;` | Disable neutral delay and shift lights |
| `!OFF;` | Turn off the display, shift lights and switched supply |

> [!TIP]
> For a basic terminal test, close SimHub/GameDash, open the COM port at 115200 baud and send `!G8,0,50,180,0;`. The output is intentionally timed out after **1.5 seconds** without another valid GameDash message. Enable periodic transmission for continuous testing. Allow roughly 250 ms for the boost supply to start.

If your game uses a different gear numbering convention, configure output rules to translate it to these values. In particular, some games use different numerical representations for reverse and neutral.

---

## SimHub setup

SimHub uses the same USB firmware through its native Standard Serial device interface. The companion plugin supplies a dedicated **Ganganzeige** (Gear Indicator) device settings tab.

### Required SimHub files

- `GearIndicatorPlugin_v1.8.zip` — source and local installer for the current plugin.
- `Gear Indicator.shdp` — exported installable SimHub device definition.
- `Gear Indicator - Plugin.ledsprofile` — included in the plugin package, if the imported definition does not already have the correct profile selected.

The original definition was exported for SimHub 9.13.8 or newer; compatibility with every subsequent SimHub version has not been verified. The plugin is designed for one Gear Indicator per PC.

### Installation on a new PC

1. Install [SimHub](https://www.simhubdash.com/).
2. Extract the latest plugin package to a normal folder. Do not extract it into SimHub's Plugin SDK folder.
3. Fully exit SimHub, including its system tray icon.
4. Right-click `Install.cmd` and select **Run as administrator**.
5. Start SimHub and approve the custom plugin if prompted.
6. In **My Devices → Installed Devices**, import `Gear Indicator.shdp`.
7. Connect the Gear Indicator and use **Add new device** to add it.
8. Open the **Ganganzeige** tab.

The installer compiles `User.GearIndicator.dll` locally against the installed SimHub assemblies. It does not flash the RP2040 or download external packages. A compatible C# compiler and the required Windows/.NET Framework assemblies must be available. The project targets .NET Framework 4.8.

If the gear profile is not active, temporarily enable **Erweiterte SimHub-Reiter anzeigen** (Show advanced SimHub tabs). In **LEDs → Individual LEDs**, import and select `Gear Indicator - Plugin.ledsprofile` and choose **Individual profile only**. Set SimHub's native master brightness to 100% and leave the RGB balance neutral. The custom tab then provides the intended brightness adjustments.

> [!NOTE]
> The plugin encodes the requested blink frequency in the unused green/blue channels of the two virtual shift LEDs. The physical LEDs remain red. Do not disable those color channels in SimHub's native color settings. The firmware generates the actual blink timing, so it remains smooth even with irregular telemetry updates.

### Available settings

| Setting | Range | Default |
| :--- | :--- | :--- |
| Display brightness | 0–100% | 100% |
| Shift-light brightness | 0–100% | 100% |
| Neutral delay | 0–500 ms | 180 ms |
| Shift lights enabled | On / Off | On |
| Shift RPM threshold | 70–100% | 95% |
| Blink frequency | 1–15 Hz | 5 Hz |
| Test mode | Gear and simulated RPM | Off |

The shift-light slider uses a reduced brightness range: **100% in the plugin corresponds to 10% direct LED intensity**. In plugin v1.8, the lowest nonzero intensity is clamped to the stable minimum; slider positions 1–6% therefore produce the same very low brightness. Legacy settings are mapped automatically.

The test mode is useful for checking the display and shift lights without launching a game. It ends when leaving the settings tab.

### Updating an existing installation

Close SimHub and run the latest plugin's `Install.cmd` again. The existing device definition, profile and stored settings can be retained. Firmware v6 is compatible with plugin v1.8; a plugin-only update does not require reflashing.

On another PC with a compatible SimHub version, the locally compiled `User.GearIndicator.dll` can also be installed together with the device definition and correct profile. Use the latest DLL, not the older DLL from a previous installation bundle.

---

## Power management

The prototype is designed around a **500 mA USB current budget**. This is a design target, not a measured guarantee for all USB hosts, configurations or hardware revisions.

The display uses seven high-current segments, so switching all of them at the same instant can exceed the current-limited supply's practical peak capability even when the average current looks acceptable.

Current firmware addresses this by:

- Staggering segment PWM phases across a 4 ms frame (250 Hz).
- Limiting the physical display duty cycle to **85%** with the 1 kΩ R-EXT resistor.
- Limiting the number of simultaneously active segments during a shift-light PWM pulse to **three**.
- Staggering the two shift LEDs to prevent simultaneous shift-light peaks.
- Blanking the display when a fault occurs and shutting down the switched supply if the fault persists.
- Automatically shutting down on loss of valid data (GameDash: 1.5 s; SimHub: 10 s).

A small reduction in display brightness during bright shift-light flashes is intentional: it frees current headroom for the shift lights.

Additional decoupling may help with transient loads. A 100 µF / 25 V low-ESR capacitor at the 12 V output is a reasonable starting point for testing; a 47–100 µF capacitor rated at least 10 V can also be considered on the switched 5 V rail. Check polarity, inrush current, voltage stability and temperature. Do not connect a large capacitor directly across unprotected USB VBUS or bypass the AP22653.

> [!WARNING]
> Reducing PWM duty reduces average current but does not reduce the LED's on-state current. Keep the hardware current protection enabled. Verify the maximum load (digit 8, shift lights active) and the supply rails on your assembled board before increasing limits. A USB meter may miss short current peaks; use an oscilloscope with a suitable current-sense setup for precise measurements.

## Troubleshooting

| Symptom | What to check |
| :--- | :--- |
| COM port is busy | Close the other telemetry application and any serial terminal |
| GameDash shows the wrong gear | Check the actual dash field and the game's neutral/reverse numbering |
| GameDash display switches off | Confirm periodic valid output, correct serial format and the terminating semicolon |
| Shift lights do not flash | Confirm normalized RPM reaches 95% in GameDash, or the configured threshold in SimHub |
| GameDash rejects a value | Use numbers in the expected ranges, a period for decimals, no percent sign, and valid gear codes |
| SimHub does not discover the device | Verify firmware, USB data cable, correct Pico SDK USB stack and imported device definition |
| SimHub custom tab is missing | Check the latest plugin DLL, imported device definition and correct descriptor |
| SimHub preview works but hardware does not | Check selected profile, native brightness, switched 5 V, 12 V and FAULT |
| Flash rhythm is uneven in SimHub | Use firmware v6 with plugin v1.8; keep RGB balance neutral |
| Voltage sags or the boost converter makes noise | Reduce load, verify solder joints, switched 5 V and 12 V, and inspect current peaks |
| Arduino IDE reports UF2/unknown board | Select the correct RP2040 board, enter BOOTSEL if needed, and upload the proper firmware |

## Project files and status

Use the following current release assets when publishing or installing the project:

| Filename | Contents |
| :--- | :--- |
| `GearIndicator_Dual_v6.zip` | RP2040 firmware v6; also includes the earlier v1.6 plugin source |
| `GearIndicatorPlugin_v1.8.zip` | Latest SimHub plugin source, LED profile and Windows installer |
| `Gear Indicator.shdp` | Exported SimHub installable device definition |

For SimHub, use the **v1.8 plugin** instead of the older plugin bundled with the firmware archive.

The prototype has been operated successfully with SimHub and tested in a racing game (Race 07). The firmware's serial parsing, PWM scheduling, local flash timing, neutral filtering and fault handling have also been checked using host-side C++ simulations. The GameDash configuration depends on the individual game plugin; its end-to-end operation with every SimTools version and game has not been verified.

### Further reading

- [SimHub](https://www.simhubdash.com/)
- [SimTools downloads and manuals](https://simtools.us/downloads-links/)
- [Arduino-Pico installation instructions](https://arduino-pico.readthedocs.io/en/stable/install.html)
- [STP16CP05 datasheet](https://www.st.com/resource/en/datasheet/stp16cp05.pdf)
- [AP22653 datasheet](https://www.diodes.com/datasheet/download/AP22652_AP22653_AP22652A_AP22653A.pdf)
- [Pololu U3V16F12 step-up regulator](https://www.pololu.com/product/4945)

---

*An independent DIY sim-racing hardware project. Not affiliated with SimHub or SimTools.*
