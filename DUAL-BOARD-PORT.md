# Dual-board port: 2.8" + 3.5" from one binary

Working notes for `feature/dual-board-2.8-3.5`. Not part of the shipped docs — `docs/` is the
GitHub Pages install site and is deliberately untouched by this branch.

One firmware supports both CYD boards and picks between them at boot, so the install page keeps a
single button and the user never chooses a screen size.

| | 2.8" ESP32-2432S028R | 3.5" ESP32-3248S035R |
|---|---|---|
| Panel | ILI9341 240x320 | ST7796 320x480 |
| Display SPI | sclk 14, mosi 13, miso 12, dc 2, cs 15 | **identical** |
| Backlight | GPIO 21 | GPIO 27 |
| Touch | XPT2046 on its own HSPI (25/32/39, cs 33) | XPT2046 **sharing** the display bus (14/13/12, cs 33) |
| `invert` / `offset_rotation` | `true` / `6` | `false` / `0` |

## How detection works

`BoardDetect::Detect()` bit-bangs an XPT2046 read on the **3.5" wiring only**, before `tft.init()`.

It asks *"does this bus answer at all?"* — never *"does it look untouched?"*. Z1/Z2 are pressure
channels, so their values move with the panel (idle ≈ 0 / 4090, pressed ≈ 514 / 2205). An earlier
version keyed on the idle signature and misdetected the board whenever a finger was on the screen
at boot — which is not a corner case, because holding a finger during boot is exactly how the
firmware asks you to force a touch recalibration. Presence is now "not all three channels on the
same rail": a flat zero is the pulldown on an empty bus, all ones is a bus stuck high.

Only the 3.5" bus is probed. The 2.8" bus uses GPIO39, an input-only pin with no internal pull
resistors, so on a 3.5" board it floats and "it stayed quiet" would prove nothing. Asking a single
question that fails safe means anything unexpected leaves the firmware on the 2.8" path it has
always taken.

`main.cpp` honours a stored `board` config key (`auto` / `28` / `35`) that overrides the probe.

### ⚠ The XPT2046 PENIRQ trap

**Never send this chip a control byte whose low two bits (PD1/PD0) are anything but `00`.** Any
other power-down mode switches PENIRQ off; LovyanGFX then waits forever for a pen-down that never
arrives, so the panel draws perfectly and every touch read returns nothing.

The state lives in the touch controller, not the ESP32, so it **survives an ESP32 reset** —
including the RTS reset esptool and serial monitors perform. Once a bad probe latches it, every
later test inherits the dead chip and bisecting by commenting code out gives false negatives on
things that were never the cause. **Only a power cycle clears it.** Probe with `0xB0`/`0xC0` and
finish with one more PD=00 conversion to leave PENIRQ armed.

## Layout

`ScreenLayout::Initialise(tft)` derives the radar square and every chrome anchor from the live
panel size. Values are `inline` variables rather than functions purely so the ~30 call sites, many
of which read them through `using namespace ScreenLayout::Land`, did not all have to change.

Portrait: header strip (34) + radar square + footer strip (46), square centred in what is left.
Landscape: square is the full height, flush top-left, all chrome in the column to its right, whose
vertical anchors are scaled from the 240px-tall column they were tuned for.

**The 2.8" must stay bit-identical.** `tools/check_layout.py` asserts the formulas reduce exactly
to the shipped v1.19 constants. Run it after touching anything in `ScreenLayout`:

```
python tools/check_layout.py     # exits non-zero on any mismatch
```

## Sprite sizing: contiguous block, not free heap

The radar sprite is 8bpp, so 320x320 is only 102KB and free heap stays comfortable — but it is
carved from the same DRAM region a TLS handshake needs 35-45KB of. A full-size square on the 3.5"
left just 40KB once the system was warm and **every HTTPS fetch died** with `SSL - Memory
allocation failed`, while free heap still read a reassuring 90KB.

ESP32 DRAM is segmented, so shrinking 320 → 304 → 288 freed nothing at all; only 272 landed in a
different region and restored a 65KB warm block. `setup()` therefore measures
`ESP.getMaxAllocHeap()` *after* allocating and shrinks until it clears a floor, clamped at
`MIN_RADAR = 240` so the 2.8" — which asks for exactly 240 — can never enter the shrink path.

Note the 2.8" is already tight: an OpenWeatherMap fetch on real hardware ran with a largest block
of 42996 and still succeeded. That narrow pre-existing margin is why the bigger sprite tipped over.

## Verification status

**Tested and working on real hardware:**

- **3.5"** (MAC `a4:f0:0f:61:7b:d0`, no SD card), **portrait**: detected, 320x480, sprite 272x272,
  touch calibrated with every button responding, HTTPS clean, tracking live aircraft.
- **2.8"** (MAC `20:50:0d:34:ae:44`, has an SD card), **landscape**: probe reads a flat
  `Z1=0 Z2=0 X=0`, detection lands on Cyd28, `320x240 landscape, radar 240px at (0,0)`, sprite stays
  240x240, stored calibration still valid, screen confirmed visually identical to v1.18/v1.19.
  Backed up and restored byte-for-byte; that board is back on **v1.18**, what it actually ran.

### Every path has now run on hardware

The 3.5" was taken through all of it: **portrait**, **landscape (480x320)**, **orientation
`opposite`**, the **aircraft detail overlay**, and **both modals** (WiFi reset and the QEX
data-source picker). Touch confirmed hitting its targets in each, including after the 180° flip.

The 2.8" was then re-flashed and re-checked, because the landscape work landed two commits after
its first validation: detection still reports `absent -> Cyd28`, geometry is still `320x240
landscape, radar 240px at (0,0)`, the sprite never enters the shrink path, and the chrome buttons
are confirmed still side by side rather than stacked. Restored to v1.18 byte-for-byte afterwards.

**Three defects were found by reading the code rather than by running it**, which is worth
remembering the next time this port is extended:

1. The detail overlay's Back button was pinned to `y=280`, a 320-tall value that would have floated
   mid-screen on the 3.5".
2. The sprite-shrink path re-placed the square only in portrait, so in landscape the chrome column
   stayed anchored to the full-size square — the heap-forced 320→272 shrink would have opened a
   48px black gap. `ScreenLayout::SetRadarSize()` now moves square and column together.
3. `COL_L`/`COL_R` were the column's own edges, which stranded the wifi, zoom and weather-refresh
   controls at the far sides of a column that is only wide because the radar gave up room.

Absolute anchors survived a deliberate sweep more than once here. Assume more are hiding in any
path that has not been opened.

## Settled

- **The `board` override now has a UI.** "Display board" in the config form, defaulting to automatic
  detection. Adding a field means touching seven places, not one: the HTML, the GET handler's read,
  the template lambda's capture list, its placeholder branches, the `/save` write, the JSON export
  and `SaveSourceSelection()`. The last two matter most — `SaveSourceSelection()` re-stages the
  entire config when the on-device QEX modal saves, and the JSON export is what reaches the SD card,
  so a key missing from either is silently dropped rather than merely unsaved. The read path needs
  nothing: `GetStoredString()` looks keys up generically in NVS or the cached SD JSON.
  Verified on hardware: with the override set, the `[BoardDetect] wiring...` probe line disappears
  from the boot log entirely, which is the proof that detection is bypassed rather than merely
  agreed with.

- **`SdCardManager::End()` keeps its unconditional teardown.** Reading the library settled it:
  `SDFS::begin()` calls `SPI.begin()` before it knows whether a card exists, and nothing in the
  library ever undoes it — the mount-failure branch unwinds only the card, and a successful
  `SD.end()` does the same two calls and stops. `SPI.end()` here is the only thing that returns the
  bus. It is housekeeping rather than a fix: it was a suspect for the 3.5" touch bug and was
  cleared (the cause was PENIRQ, see BoardDetect). Kept because on the 3.5" the display, touch and
  SD all share VSPI, and it is the configuration verified on both boards.

## Known issues, not addressed

- **Radar is 272px on a 320px-wide panel.** Two ways out: reorder the sprite allocation to before
  the SD/config/LittleFS work so it lands in a cleaner region (cheap to try, but `setup()` ordering
  has real dependencies — SD must precede the display), or render in bands instead of one sprite
  (fixes it properly, but rewrites the draw pipeline).
- **A corrupted touch calibration locks the UI out completely.** Every tap maps off-screen —
  negative coordinates — and no button responds. The only escape is holding a finger during boot,
  which samples touch at one exact instant and is easy to miss; it failed repeatedly during this
  work and needed a temporary forced recalibration to break out. Sampling that check over a ~600ms
  window would make the hatch reachable. **Pre-existing, not caused by this branch.** Left alone
  because it changes shipped 2.8" behaviour.

## Release checklist (nothing done yet)

Structurally nothing changes — it stays one binary and one install button.

- [x] Exercise every 3.5" path on hardware, and re-check the 2.8" afterwards
- [x] Settle the open decisions (see Settled above)
- [ ] Announce the 3.5" on the install page — `docs/index.html` still says
      `ESP32-2432S028R (CYD)` in the footer and never mentions the 3.5" anywhere, so a 3.5" owner
      has no way to know the firmware serves them. Left alone until release on purpose: v1.19 is
      live and really is 2.8"-only, so claiming otherwise now would be false.
- [ ] Same in `PUBLIC_README` inside `release.py` ("para a placa **ESP32 CYD** (ESP32-2432S028R)"),
      which is regenerated on every release
- [ ] Bump `include/Version.h`
- [ ] Rebuild and refresh `docs/*.bin`, `docs/manifest.json`, `docs/version.json` via `release.py`
      (which lives **outside** the repo on purpose)
- [x] Mention 3.5" support in `README.md`

## Bench workflow

PlatformIO's own tools, no extra installs:

```
PY=~/.platformio/penv/Scripts/python.exe
ESPTOOL=~/.platformio/packages/tool-esptoolpy@2.40900.250804/esptool.py

# full backup / restore of a board (read-only backup; restore is byte-for-byte, hash verified)
$PY $ESPTOOL --port COM9 --baud 460800 read_flash 0 0x400000 backup.bin
$PY $ESPTOOL --port COM9 --baud 460800 write_flash 0x0 backup.bin

pio run --target upload --upload-port COM9
```

Gotchas that cost real time:

- **921600 baud failed on the 2.8"**; 460800 worked on both boards.
- **PlatformIO cannot build LovyanGFX from a long path on Windows** — its relative includes blow
  past MAX_PATH (260). The repo's own path is short enough; scratch projects under
  `%LOCALAPPDATA%\Temp\claude\...` are not. Build throwaway sketches from `%TEMP%\p35` or similar.
- **`getTouchRaw()` reports nothing even when touch works fine.** Do not use it as evidence of
  anything; poll `getTouch()` instead.
- When touch mysteriously dies after any raw SPI poking, **power-cycle before concluding anything**
  (see the PENIRQ trap above).
