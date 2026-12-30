# S3-Radar-360

[![Latest stable release](https://img.shields.io/github/v/release/halfmanbear/S3-Radar-360)](https://github.com/halfmanbear/S3-Radar-360/releases/latest) [![Total release downloads](https://img.shields.io/github/downloads/halfmanbear/S3-Radar-360/total)](#firmware-downloads)

A live aircraft radar for the **[GeekMagic Radar 360 (RD03)](#install-the-firmware)**, the ready-made desk display with an ESP32-S3 and a 2.1" round 360×360 screen. It shows the planes around you, taken from free community ADS-B feeds, with the latest rain beneath them. No receiver or antenna needed — just Wi-Fi.

<p align="center">
  <img src="docs/images/display-hero.png" width="100%" alt="Three radar screens showing Heathrow air traffic with rain and sweep, flight BAW117 from London to New York, and current weather with a three-day forecast">
</p>

The [preview tools](#readme-images) render the firmware and web page using fixed example traffic, weather and device details. The local map uses a saved OpenStreetMap extract around London Heathrow. The wide views use the built-in Natural Earth data.

## Firmware downloads

The release files for the **GeekMagic Radar 360 (RD03)** are ready to use without compiling. From v0.16.0, S3-Radar-360 installs through GeekMagic's own web updater: no opening the case, no serial adapter. See the [hardware test results](#status-of-the-rd03-build).

| What's on the radar now? | Download | How to install |
|---|---|---|
| Original GeekMagic firmware | [Install image (.bin)](https://github.com/halfmanbear/S3-Radar-360/releases/latest/download/s3-radar-360-rd03-install.bin) | [Upload it in GeekMagic's web page](#install-the-firmware). It starts as a trial, and the original firmware stays in place until you replace it. |
| S3-Radar-360 v0.16.0 or later | [Update package (.pru)](https://github.com/halfmanbear/S3-Radar-360/releases/latest/download/s3-radar-360-rd03.pru) | [Upload it in the web interface](#updating-the-firmware) and tap the radar button. Settings and maps are kept. |
| S3-Radar-360 v0.15.x or earlier | — | These versions used their own flash layout. Restore your stock backup over serial first, then install as above: see [docs/recovery.md](docs/recovery.md#moving-from-v015-or-earlier). |

Each release also lists SHA-256 checksums. Compare the entry for your file before installation. On macOS use `shasum -a 256 FILE`, on Linux use `sha256sum FILE`, or in Windows PowerShell use `Get-FileHash FILE -Algorithm SHA256`.

> The older binaries under `firmware/` target other boards. Do not flash them to the Radar 360.

## About this fork

S3-Radar-360 is a fork of [ShadowStacker/C3-Radar](https://github.com/ShadowStacker/C3-Radar), itself a port of [MatixYo/ESP32-Plane-Radar](https://github.com/MatixYo/ESP32-Plane-Radar). C3-Radar runs on a hand-wired ESP32-C3 or S3 SuperMini; this fork runs on the RD03 only, and adds:

- RD03 board support: GeekMagic's own flash layout, 8 MB PSRAM and the function button. It installs from GeekMagic's web page and keeps the original firmware as a fallback.
- Rain from RainViewer: the latest frame under the traffic, and a double-tap weather playback page with current conditions, a 3-day forecast and a rain scale.
- Military, police and air ambulance symbols, and adaptive labels for busy skies.
- An optional radar sweep and a clock.
- QR codes to join the setup hotspot and to open the web page.
- Daily GitHub release notifications. Every web update requires a physical tap.
- A faster display mode that redraws only the parts of the screen that change.

## Contents

- [Firmware downloads](#firmware-downloads) · [Hardware test results](#status-of-the-rd03-build)
- [Features](#features)
- [What you need](#what-you-need) · [Install the firmware](#install-the-firmware) ([trial](#the-trial), [going back to GeekMagic](#going-back-to-geekmagic)) · [First-time setup](#first-time-setup)
- [Reading the display](#reading-the-display) · [The button](#the-button)
- [The web page](#the-web-page): [locations](#locations), [map](#the-map), [aircraft options](#aircraft-options), [weather, sweep and clock](#weather-sweep-and-clock), [themes](#colour-themes), [updates](#updating-the-firmware), [health](#device-health), [network](#network-settings)
- [Troubleshooting](#troubleshooting)
- [Build from source](#build-from-source)

## Features

**On the display**

- Sharp 360×360 graphics: smooth fonts and rings, compass ticks, runways of large airports.
- Aircraft drawn by type — airliner, wide-body, four-engine, business jet, turboprop, light aircraft, fighter, military transport, glider or helicopter — pointing along their heading, coloured by altitude (steady: small climbs and gaps in the data don't flicker the colour), with a speed line ahead and a trail behind.
- An aircraft card: press the button for the nearest aircraft's callsign, registration, full type, altitude, heading, speed, squawk and route with country flags; press again for the next one.
- Tags with callsign, type and altitude, plus a climb or descent arrow. Tags never overlap: in busy airspace, farther aircraft drop to one line or none.
- Military aircraft as a gold diamond, police (`P`) and air ambulance (`+`) symbols, and a military-only mode.
- Adaptive labels: in busy skies, callsigns only, with one aircraft's full tag rotating every five seconds.
- Emergency alerts for squawk 7500, 7600 and 7700: flashing rings, a red squawk line and an `EMERGENCY` badge.
- A local map under the traffic: coastline, lakes, rivers, borders, motorways, main roads, town names and airfields.
- Latest rain from RainViewer under the traffic, and a double-tap weather playback page with current conditions, a 3-day forecast from Open-Meteo and a Light to Heavy rain scale. Snow shows lavender to violet and hail-strength cores magenta.
- An optional radar sweep and a clock with a UK timezone preset.
- Five colour themes and a fully custom palette, with an optional switch to Daylight between sunrise and sunset.

**On the web page**

- A live copy of the screen that you can drag to move the radar.
- Saved locations, each with its own map.
- A switch for every tag line, the speed line, the trail and each map layer.
- Firmware updates over Wi-Fi that keep all your settings: check GitHub for a new release or upload a `.pru` file, then confirm with a tap on the radar.
- A health readout: memory, redraw time, Wi-Fi signal, data feed.

**Under the hood**

- Automatic backup data feeds if the main one stops answering.
- A backup Wi-Fi network (web page → Network), joined when the main one can't be reached after three tries. The radar goes back to the main network on its next restart; the 20 s reset hold clears the backup too.
- Easy Wi-Fi setup through the device's own hotspot, with QR codes to join it and to open the web page afterwards.
- Every radar gets its own name and address, so several can share a network.
- Crash-loop protection: after repeated crashes the radar starts in a safe mode that keeps the web page reachable.

## What you need

Already running S3-Radar-360 v0.16.0 or later? Use a browser on the same network and follow [Updating the firmware](#updating-the-firmware).

| Part | Notes |
|---|---|
| GeekMagic Radar 360 (RD03) | ESP32-S3-WROOM-1 N16R8 (16 MB flash, 8 MB PSRAM), a 2.1" round GC9B72 360×360 screen and one function button. Installation is tested from the stock **radar21en V0.4.63** firmware; other stock versions are untested. |
| USB-C cable | Power |
| A computer or phone on the same Wi-Fi network as the radar | To open GeekMagic's web page and upload the install image |

Serial programming through the P1 header is only for recovery and development: see [docs/recovery.md](docs/recovery.md).

## Install the firmware

S3-Radar-360 goes into the second firmware slot that GeekMagic's layout already has. The bootloader, the partition table, GeekMagic's settings and its map files stay as they are, and so does the original firmware in the other slot.

1. Download [`s3-radar-360-rd03-install.bin`](#firmware-downloads).
2. Open the radar's GeekMagic web page (its address appears after a double press, or try `http://radar.local`).
3. Under **Firmware update**, choose the file and click **Start update**. Wait for **Update complete. Restarting**. Keep the power connected.
4. The radar restarts into S3-Radar-360 on trial. On GeekMagic V0.4.63 it joins the same Wi-Fi network and uses the same location as GeekMagic, saved as the place "GeekMagic", so aircraft and weather appear straight away. With another stock version, or if that network fails, it shows **Join Wi-Fi**: see [First-time setup](#first-time-setup). Street maps for short ranges come from the web page's **Map** section.
5. On S3-Radar-360's web page, click **Keep this firmware** within 30 minutes.

### The trial

Until you click **Keep this firmware**, the installation is a trial. The radar shows a **TRIAL** badge with the minutes left, and the web page shows a banner. The radar goes back to the original GeekMagic firmware, with its settings, if any of these happens first:

- it restarts for any reason, including a power cut;
- 30 minutes pass;
- you hold the button for 8 seconds (the screen counts down from 3 seconds);
- you click **Return to original firmware** in the banner.

![Radar with the TRIAL badge, the 8-second hold countdown, and the tap to return to the original firmware](docs/images/install.png)

The bootloader's own rollback does this, so it also works if S3-Radar-360 fails to start at all. Updates and the web page's restart button are off during the trial.

### Going back to GeekMagic

After you keep S3-Radar-360, the original firmware stays in the other slot until an update replaces it. To start it again, open **Firmware update** on the web page, click **Return to original firmware** and tap the radar button. GeekMagic starts with its own settings. To come back, install S3-Radar-360 again from GeekMagic's web page.

The first update after installation is written over the original firmware. The web page warns you before it does that. After that update, the only way back to GeekMagic is a serial restore of your own backup: see [docs/recovery.md](docs/recovery.md).

## First-time setup

![Wi-Fi setup with a join QR code, connecting, connected with a settings QR code, and failure screens](docs/images/status-screens.png)

1. Power the board. The screen shows **Join Wi-Fi** with a QR code.
2. On your phone, scan the QR code to join the setup network. Or join the Wi-Fi network shown under it, **`PlaneRadar-XXXX`** (the last four characters differ per device).
3. A setup page should open by itself. If it doesn't, browse to `http://192.168.4.1`.
4. Choose **Configure WiFi**, pick your home network and enter its password.
5. Optionally enter your latitude and longitude on the same form. You can also do this later from the web page, which is easier. Until you do, the radar is centred on Redmond Municipal Airport, Oregon.
6. Save. The device shows **Open radar settings** with a QR code and its web address. Scan the code or type the address to open the web page. The radar starts after 15 seconds or a tap.

## Reading the display

![Radar at the 10 km range around London Heathrow: local roads, waterways, runways and simulated traffic](docs/images/display-10km.png)

| On screen | Meaning |
|---|---|
| Centre dot | Your location |
| Rings | Distance; the label on the right is the distance of the third ring. Ranges are 5, 10, 15, 25, 50, 100 and 200 km. From 50 km a built-in map of coastlines, lakes, country borders and cities replaces the downloaded one, and runways are hidden beyond 50 km. |
| Aircraft shape | The type of aircraft, pointing where the nose points: airliner, wide-body, four-engine, business jet, turboprop, light aircraft, fighter, military transport, glider or helicopter. Without type data, the shape comes from the feed's size category. |
| Gold aircraft with a gold ring, and a card | The aircraft on the aircraft card (see [The button](#the-button)) |
| Aircraft colour | Altitude: orange (low) → yellow → green → cyan → blue → purple (high). The web page shows the full scale. Bright orange in every theme: on the ground, when **Aircraft on the ground** is on. |
| Gold diamond | Military aircraft flagged by the feed |
| Blue `P` | Police aircraft |
| Teal `+` | Medical aircraft |
| Flashing red rings, red `SQ 7700` line | An aircraft declaring an emergency: 7500 hijack, 7600 radio failure, 7700 general. Always shown, even in military-only mode. |
| White ring around one aircraft | Adaptive labels: in busy skies most aircraft show only a callsign, and one ringed aircraft shows its full tag. If that tag doesn't fit beside it, its details appear in a pill near the top. The choice moves on every five seconds. |
| Line ahead of an aircraft | Direction of travel; longer means faster |
| Dots behind an aircraft | Where it has just been |
| Tag | Callsign, aircraft type, and altitude (feet, flight level or metres) with ▲ climbing or ▼ descending |
| Dots on the rim | Aircraft beyond the outer ring, shown at the correct bearing |
| Teal lines and four-letter codes | Runways and codes of airports |
| Thin blue, amber and dashed purple lines, grey names | The map: water, roads, borders and towns |
| Time at the top | Clock (`--:--` until the time is known) |
| Green sweep | Radar sweep, if switched on |
| Coloured rain beneath the map | Latest rain, if **Show latest weather** is on |
| `EMERGENCY` badge | At least one aircraft in view is declaring an emergency |
| `MIL ONLY` badge | The military-only filter is on |
| `CACHED` badge | The last refresh is overdue (it failed); the aircraft shown are carried forward from the last good list |
| `NO DATA` badge | No aircraft data for 30 seconds (up to 50 seconds on the 50–200 km ranges, which refresh less often); aircraft are hidden |
| `OFFLINE` badge | Wi-Fi is down; the radar reconnects by itself |

Aircraft on the ground are hidden unless **Aircraft on the ground** is on; airport service vehicles and towers are never shown. Colours in this table are those of the default theme.

### The button

The RD03 has a single function button. It is separate from IO0, so pressing it never enters the ROM loader.

| Action | Effect |
|---|---|
| Short press | Open the aircraft card on the nearest aircraft; each further press moves it to the next aircraft out. The card closes after 15 seconds without a press. On the weather page, it shows or hides the weather cards. The press takes effect 300 ms later, in case a second tap follows. Also confirms a pending firmware update, and returns to the radar from the **Open radar settings** screen. |
| Double-tap within 300 ms | Switch between the aircraft radar and weather playback |
| Hold 1.5 seconds | Next range (5 → 10 → 15 → 25 → 50 → 100 → 200 km), and close the card. Keep holding to step on once a second; let go at the range you want. |
| Hold 8 seconds, during a [trial installation](#the-trial) | Go back to the original GeekMagic firmware. From 3 seconds the screen counts down. |
| Hold 20 seconds | Erase Wi-Fi, location and all settings (including the theme), then restart in setup mode. Stored maps are kept. Not available during a trial. |

The card shows the callsign and registration, the full type name, altitude with a climb or descent arrow, heading, ground speed, squawk, and the route when [adsbdb](https://www.adsbdb.com/) knows it, with each airport's code, city and country flag. Routes are looked up only for the aircraft on the card.

## The web page

Once the radar is on your network, scan the QR code or open the address shown on the **Open radar settings** screen at start-up: either the IP address or the name, such as `http://plane-radar-a1b2.local`.

<img src="docs/images/web-desktop.png" alt="Web page on a computer" width="640"> <img src="docs/images/web-phone.png" alt="Web page on a phone" width="210">

| Section | What it does |
|---|---|
| Display | Live copy of the screen, refreshed about every 2 seconds, and the range buttons |
| Aircraft | Military-only, ground aircraft, altitude limits, most aircraft shown, runways, distance, altitude and speed units, adaptive labels, police and medical symbols and custom lists, what to show for each aircraft, and the altitude colour key |
| Map | Download or remove a map, and a switch for each layer |
| Location | Where the radar is centred, and your saved locations |
| Colours | Theme picker, Daylight by day, and the custom colour editor |
| Screen | Brightness, weather overlay, automatic page switching, radar sweep, clock and timezone, rotation and an invert-colours fix |
| Network | Device name and web server port, backup Wi-Fi network, plus links to Wi-Fi setup and device info |
| Device health | How the device is doing |
| Firmware update | The installed version, checking GitHub for a newer one, and installing it or an uploaded `.pru` file |

Changes apply immediately and are remembered after a power cut.

### Locations

There are three ways to move the radar:

- **Type coordinates** into Latitude and Longitude and click **Move radar here**. You can paste a pair copied from a map, such as `44.2541, -121.1500`, straight into the Latitude box.
- **Drag the live picture** with the mouse or a finger. While you drag, the frame and compass stay put and the view slides inside them; a cross marks the new centre and a label shows how far and which way it moves. Let go and the radar re-centres there.
- **Click a saved location.**

To save a spot, type a name and click **Save to list**. You can keep up to eight. Click **×** to remove one. A location marked "· map" has its own stored map.

### The map

![Heathrow and west London at 25, 15 and 10 km with all seven local map layers enabled](docs/images/display-map.png)

These views show the same [Heathrow map](tools/host_preview/fixtures/heathrow.c3mp) with all seven layers enabled and no aircraft. The reservoirs west of Heathrow and the Thames are visible at all three ranges. The extract contains no coastline or country or state borders. Map data © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), licensed under the [ODbL](https://opendatacommons.org/licenses/odbl/1-0/).

1. Move the radar to where you want the map.
2. Under **Map**, click **Download map for this location**. Your browser fetches about 40 km in every direction from OpenStreetMap, one layer at a time, shrinks it, and sends it to the radar. The browser needs internet access. It can take a few minutes, depending on how busy the OpenStreetMap servers are; when it finishes, the page reports how long the download and the transfer to the radar took.
3. Switch layers on and off as you like:

| Switch | Shows |
|---|---|
| Coastline and lakes | Sea coast, and lakes with a shoreline of 3 km or more |
| Rivers and canals | Rivers and canals |
| Borders | Country and state / province borders (dashed) |
| Motorways | Motorways |
| Main roads | Trunk roads that are not motorways (off by default) |
| Town names | Cities and towns; villages too at the 5 and 10 km ranges |
| Airfields | Runways and codes of smaller airfields too, not just large airports. Only shown while **Show airport runways** is on. |

Things to know:

- Maps are files in the `/s3-radar-360` folder of GeekMagic's LittleFS storage. They survive power cuts and firmware updates. Nothing outside that folder is changed, so GeekMagic's own maps stay intact.
- The radar keeps up to eight maps and automatically uses the one nearest its centre, within 30 km. The map in use is loaded into PSRAM.
- The storage is shared with GeekMagic's files: about 5.8 MB in total, with about 4 MB free on a fresh radar. The Map section shows how much your maps use and how much is free.
- The browser compresses each map before sending it (lossless deflate). This saves about 40%: the Heathrow example shrinks from 398 KB to 234 KB. Browsers without `CompressionStream` send it uncompressed.
- A new map is simplified to fit the space that is left, and the PSRAM the radar can spare (at most 2 MB once unpacked). If a busy area comes out too coarse, remove a map you no longer need and download again.
- Downloading a map for a spot replaces only the map for that same area. The old map is removed only once the new one has arrived and checked out, so a failed download loses nothing.

At **50, 100 and 200 km**, the built-in map uses simplified Natural Earth 1:50m coastlines, lakes and national borders. The renderer shades land and water in the current theme, draws boundaries over precipitation and limits labels to six spaced cities. Aircraft and their tags take priority. **Coastline and lakes** controls shading and water outlines. **Borders** and **Town names** work independently. Returning to 5–25 km restores your downloaded map.

![Dover Strait at 50, 100 and 200 km in each of the five themes](docs/images/wide.png)

Map data © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors.

### Aircraft options

| Switch | Effect |
|---|---|
| Military aircraft only | Hides everything not flagged military and shows a `MIL ONLY` badge, so an empty radar isn't mistaken for a fault |
| Aircraft on the ground | Shows taxiing and parked aircraft, in orange |
| Lowest altitude, Highest altitude | Hide aircraft below or above a height. Aircraft of unknown altitude still show. |
| Most aircraft shown | Keep at most 5–64 aircraft. When there are more, emergencies come first, then military aircraft (nearest first), then the rest spread evenly around the circle so the edges of a wide range aren't left empty. |
| Show airport runways | Every runway and airport code: large airports from the built-in database, and smaller airfields from a downloaded map when its **Airfields** layer is on. Up to the 50 km range. |
| Distances in miles | Range labels in miles instead of kilometres; also °F and inches on the weather page |
| Altitude | Feet, flight level (`FL350`) or metres, on tags and the card |
| Speed | Knots, km/h or mph, on the card and for the weather page's wind and gusts |
| Adaptive labels | Show full labels in light traffic. At five visible aircraft or when full labels collide, keep callsigns and rotate one detailed label every five seconds. Full labels return after three or fewer aircraft fit for two seconds. |
| Callsign, Aircraft type, Altitude | Fields available for the aircraft tags |
| Speed line | The line ahead of each aircraft |
| Trail | The dots behind each aircraft |

Below the switches is a key to the altitude colours, from 0 to 42,000 ft and above. Every built-in theme uses this scale; it is hidden only for a custom theme with **Colour aircraft by altitude** switched off.

Military status comes from the feed's aircraft database.

#### Emergency services

v0.15.20 includes international identification and separate switches for police (P) and medical (+) symbols. Both default to on. Switching one off leaves the aircraft visible. The symbols identify an aircraft or operator associated with a service. They do not establish whether a flight is responding to an emergency.

- **Custom aircraft identification** takes priority. Enter six-digit ICAO hex addresses or exact registrations separated by commas or spaces. Existing lists carry over. A match in both lists suppresses the symbol.
- **Callsigns** follow the [UK CAA rules](https://www.caa.co.uk/publication/download/20508) for `UKP` and `HLE`. The radar also checks 39 selected [FAA operator designators](https://www.faa.gov/air_traffic/publications/atpubs/cnt_html/chap3_section_2.html), including Germany's `CHX`, Switzerland's `RGA` and Australia's `FPL`. These require digits after the code and allow one final letter.
- **Fleet lookup** covers 98 aircraft from selected Canadian police and medical organisations in the 25 December 2026 [Transport Canada register](https://wwwapps.tc.gc.ca/Saf-Sec-Sur/2/CCARCS-RIACC/download/ccarcsdb.zip). The radar checks the ICAO address or, if unavailable, the registration. If both are available they must agree.

Coverage varies by country. All lookups run offline and the tables ship with firmware updates. To refresh the fleet, download the register and run `python3 scripts/build_emergency_aircraft.py /path/to/ccarcsdb.zip`. Review the owner list and generated changes before building. Only aircraft identifiers and role codes go into the firmware.

### Weather, sweep and clock

![Latest rain overlaid on the aircraft radar at 15 km, and the weather playback page](docs/images/display-weather.png)

Under **Screen**:

- **Show latest weather** draws the latest rain frame beneath the map and aircraft. On by default.
- **Radar sweep** adds a green sweep beneath the aircraft. On by default.
- **Clock** is on by default and shows `--:--` until the time is known.
- **Timezone** is UTC by default, or UK with automatic GMT/BST.

Double-tap the button to open the weather page. It downloads up to seven rain frames from the last hour, shows the newest while the rest arrive, then plays them oldest first and holds the newest a little longer. The `Rain HH:MM` label uses the clock's timezone, and says `Latest` on the newest frame or how many minutes older the shown frame is (`-40 min`). Double-tap again to return to the aircraft. To switch by themselves, set **Radar page, then weather** and **Weather page, then radar** under Screen: each is how long to stay on that page (or **Stay**), so the radar can cycle both ways or just return from the weather after a while. Switching waits 2 minutes after any button use, and while an aircraft card is open. Both views share the range, so holding the button changes it on either.

On the weather page, cards show the current conditions (temperature, feels-like, rain in the last 15 minutes, humidity), the wind with an arrow pointing where it blows, gusts, cloud cover, sea-level pressure in hPa and visibility, plus a 3-day forecast with highs, lows and chance of rain. A short press hides or shows the cards. The forecast is fetched every 15 minutes while the weather is in use. Temperatures are in °F when **miles** is chosen, otherwise °C; wind and gusts use the **Speed** setting.

At 5–25 km the radar keeps the original tile detail. At 50–200 km it uses a reduced zoom for every frame, including the latest. A complete seven-frame pass needs at most 28 tile requests, excluding the timeline and retries. The radar keeps the last valid frame during a refresh, reuses cached frames and discards downloads for a previous range or location.

Rain is drawn in RainViewer's colours. Snow is shown lavender (light) to violet (heavy), and the strongest cores (55 dBZ and up, usually hail) magenta.

Rain radar by [RainViewer](https://www.rainviewer.com/). Conditions and forecast by [Open-Meteo](https://open-meteo.com/).

### Colour themes

![The five built-in themes](docs/images/themes.png)

Pick a theme under **Colours**: Night navy (default), Classic green, Amber, Night red or Daylight. All of them colour aircraft by altitude and use the same colours for military aircraft and for the map layers (teal airports, blue water, amber roads, purple borders, grey town names); Daylight uses darker shades of those so they read on its light background. Choose **Custom** to edit your own; it starts as a copy of whichever theme was showing, and each colour applies as soon as you pick it.

Switch on **Daylight theme by day** to draw Daylight from sunrise to sunset at the radar's location and your chosen theme at night. It checks the sun once a minute, once the clock is set.

| Colour | Used for |
|---|---|
| Background, Scope | Outside and inside the outer ring |
| Grid | Rings, crosshair, ticks and the range label |
| Compass text | N / E / S / W and the centre mark |
| Aircraft | All aircraft, when **Colour aircraft by altitude** is off |
| Callsign, Aircraft type, Altitude text | The three tag lines |
| Airports, Water, Roads, Borders, Town names | Map layers |
| Military | Military aircraft, emergency markers and the badges |

### Updating the firmware

![Amber update badge and the physical confirmation countdown, with illustrative version numbers](docs/images/update.png)

From v0.15.18 onward, once Wi-Fi connects, the radar checks the latest stable GitHub release. It repeats daily and retries failures after one minute, doubling the delay up to one hour. An amber **UPD** badge and a web banner indicate a newer RD03 package. Background checks only read release metadata.

1. Open **Firmware update**. Choose **Install update** for the advertised release or select the [downloaded RD03 package](#firmware-downloads) and choose **Upload update file**. **Check for updates** refreshes the listing manually.
2. On older firmware such as v0.15.17, the screen asks for a tap. From v0.15.18 onward, review both versions and the highlights on the physical screen. Older packages may show **No release notes**. Tap the button within 30 seconds and leave the page open. Let the timer expire to cancel.
3. Keep power connected through restart. The radar checks the selected GitHub asset or local file digest, board, version, size, app format and SHA-256 before selecting the new slot. The digest detects corruption but does not authenticate the author of a local file.

The new app confirms its start once the display and LAN page or setup portal are up. If it restarts before then, the bootloader returns to the previous app. Browser updates preserve Wi-Fi, locations, display settings and maps.

While the [original GeekMagic firmware](#going-back-to-geekmagic) is still installed, an update replaces it. The page asks you to confirm that before arming the update, and `scripts/ota_upload.py` needs `--replace-original`. Updates are off during a [trial](#the-trial).

### Device health

| Row | What it tells you |
|---|---|
| Last restart | Why the chip last restarted: power on, restart, crash, watchdog or brownout (supply voltage dropped). After a watchdog restart, `/api/state` also gives `health.last_run`: the step each task was on when the previous run ended and how long before, and how long core 0's idle task had been kept out (see `include/services/crash_trace.h`). |
| Board | Chip type and cores |
| Running for | Time since the last restart |
| Free memory | Now, the lowest it has been, and the largest free block |
| Screen redraw | Time to draw and send one frame |
| Wi-Fi signal | Strength in dBm, with a plain-language rating |
| Aircraft data | Which feed is in use and how long the last request took |
| Requests | How many succeeded and failed |
| Firmware | Version and how full its slot is |

### Network settings

**Device name.** Each radar names itself `plane-radar-xxxx`, using four characters from its chip, so two radars never share an address or a setup hotspot. To rename one, enter a name under **Network**: "Kitchen Radar" becomes `http://kitchen-radar.local`.

**Web server port.** Enter a port from 1 to 65535 and click **Change port**. The web server restarts and your browser follows it, for example to `http://plane-radar-a1b2.local:8080`. The setup hotspot always uses port 80, and the **Open radar settings** screen shows the current address and port. Several radars can all stay on port 80, because each has its own IP address.

**Data feeds.** The radar normally reads [adsb.fi](https://opendata.adsb.fi/). After two failed requests in a row it moves to [adsb.lol](https://www.adsb.lol/), then [airplanes.live](https://airplanes.live/), and tries adsb.fi again every 15 minutes. The status line at the top of the page says "backup feed" while one is in use. Each radar asks once every 5 seconds; the feeds allow about one request per second from a home connection, so a handful of radars is fine.

**Security.** The web page has no password. Anyone on your Wi-Fi can change settings. Firmware installation requires a tap on the radar.

## Troubleshooting

| Problem | Try this |
|---|---|
| Colours look like a photo negative | Web page → Screen → **Invert colours** |
| Picture is sideways or upside down | Web page → Screen → **Rotation** |
| The `.local` address doesn't open | Use the IP address from the **Open radar settings** screen or your router's device list; add `:port` if you changed the port |
| No aircraft | Check the location, try the 25 km range, and make sure military-only is off |
| `CACHED` or `NO DATA` badge | The radar has received no usable aircraft snapshot recently. Check your internet connection; **Device health** shows the feed and the last request. |
| `Weather unavailable` | The rain frames could not be downloaded. Check the internet connection; the radar tries again by itself. |
| Location is refused | The message quotes what the radar received. Enter plain decimal numbers, such as `44.2541` and `-121.1500`. |
| Map download fails | The browser must be online. If only some layers fail, the page lists them; try again later. |
| Stuck on the **Could not connect** screen | The radar keeps retrying your saved network in the background, so it recovers by itself once the router is back. If your Wi-Fi details changed, hold the button for 20 seconds and run setup again. |
| Setup hotspot appears after a power cut | Your router was probably still starting. When a network is already saved, the hotspot closes after 3 minutes (unless you are using it) and the radar goes back to retrying your network. |
| Firmware update is refused | Choose the `.pru` package built for `rd03`, and tap the button when prompted. During a trial, click **Keep this firmware** first. |
| GeekMagic's updater refuses the install image | Use `s3-radar-360-rd03-install.bin`, not the `.pru` file. Stock versions other than V0.4.63 are untested. |
| Back on GeekMagic's firmware after installing | The trial ended: the radar restarted, 30 minutes passed or the button was held. Install again and click **Keep this firmware**. |
| `Updates and map storage are off` | The flash does not have GeekMagic's layout, for example after a v0.15.x serial install. See [docs/recovery.md](docs/recovery.md). |
| Radar keeps restarting, or shows `SAFE MODE` | After three abnormal restarts in a row it starts in safe mode: stored maps are not loaded (after five, aircraft data is off too) so the web page stays reachable. The page says why it restarted. Remove the maps or install other firmware, then click **Restart normally**. |
| Screen stays black, with no start-up text at power-up | The display is not responding. During a trial, unplug and replug: the radar returns to GeekMagic. Otherwise see [docs/recovery.md](docs/recovery.md). |
| Forgot the web port | Hold the button for 20 seconds to clear settings and Wi-Fi. Stored maps remain. |

For more detail, read the serial log: see [docs/recovery.md](docs/recovery.md#serial-log).

### Status of the RD03 build

**Native installation (v0.16.0 development build), 30 December 2026.** An RD03 was restored from its factory flash dump to stock radar21en V0.4.63, and the restored flash was verified. GeekMagic's `/api/ota` accepted the install image. The stock bootloader (ESP-IDF 5.5) started S3-Radar-360 from `ota_0` as a pending image. These worked on the RD03:
- A reset without keeping the firmware brought back V0.4.63, with its settings and Wi-Fi intact.
- So did the web page's return button, the 8-second hold, and, after keeping, **Return to original firmware** with a button tap.
- **Keep this firmware** survived restarts.
- A compressed map uploaded to GeekMagic's LittleFS volume survived a return to GeekMagic and a reinstall.
- A new installation joined GeekMagic's Wi-Fi network and took its location.

`.pru` updates over the original firmware and the 30-minute timeout are still to be tested.

Earlier results, from the v0.15 serial layout:

An RD03 running **v0.15.17** successfully installed **v0.15.18** over Wi-Fi. The first confirmation expired without an upload. A physical tap authorised the second attempt. After restart the radar reported v0.15.18, resumed aircraft updates and drew the display using retained DMA. The owner also checked the display on the device.

Earlier hardware tests covered alignment at 0° web rotation, the function button, Wi-Fi, map upload and weather. The upgrade used the v0.15.17 confirmation screen. Testing the new daily notifications and confirmation screen requires a subsequent update.

Cold-start and backlight checks, serial recovery, forced rollback, timed weather downloads and extended operation remain on the [hardware checklist](docs/performance.md#hardware-checks-still-required).

## Build from source

For a custom build, install [PlatformIO](https://platformio.org/install/cli) and run the following from the repository root. For a standard installation, use the [published files](#firmware-downloads).

```bash
pio run -e rd03
```

This writes `.pio/build/rd03/s3-radar-360-rd03-install.bin`. It is the app with its descriptor set to GeekMagic's project name `radar21en` and the version `s3-radar-360 <version>`, with the checksum and SHA-256 recomputed (`scripts/app_image.py`). GeekMagic's updater accepts it and the firmware recognises it. A stock slot holds 5 MiB. Keep the physical mounting correction in `include/config.h` so the web rotation starts at 0°.

Set the stable version (up to 15 characters) and four ASCII highlights (up to 24 characters each) in [release.json](release.json) **before building**. The build embeds these in the app. Package that same image for later updates with Python 3.11 or newer:

```bash
VERSION=$(python3 -c 'import json; print(json.load(open("release.json"))["version"])')
python3 scripts/package_update.py rd03 "$VERSION" .pio/build/rd03/s3-radar-360-rd03-install.bin .pio/build/rd03/s3-radar-360-rd03.pru
```

To install from the command line:

- On a radar running GeekMagic's firmware: `python3 scripts/stock_install.py <radar address> .pio/build/rd03/s3-radar-360-rd03-install.bin`. With curl, add `-H "Expect:"`: GeekMagic's server fails uploads sent with `Expect: 100-continue`.
- On a radar running S3-Radar-360: `python3 scripts/ota_upload.py <radar address> .pio/build/rd03/s3-radar-360-rd03.pru`, then tap the radar button within 30 seconds. The script waits for the restart and prints the running version.

`pio run -t upload` is a developer serial upload: see [docs/recovery.md](docs/recovery.md#developer-serial-upload).

The RD03 retains the last frame in PSRAM and sends changed regions to the display. **Device health** reports the active mode and redraw time. To compare against plain strip drawing, remove `-DRD03_FAST_DISPLAY` from the `rd03` build flags in `platformio.ini`.

GitHub Actions requires the release tag to match `v` plus the metadata version. It creates a draft with the highlights, `s3-radar-360-rd03-install.bin`, `s3-radar-360-rd03.pru` and SHA-256 checksums. Radars see it only once the draft is published.

### Where things are

| Path | Contents |
|---|---|
| `include/config.h` | Pins, default location, timings, the release repository |
| `platformio.ini` | Build targets |
| `partitions/rd03.csv` | GeekMagic's stock flash layout, which the firmware runs on and never changes |
| `src/services/install.cpp` | Layout check, trial installation and the return to GeekMagic |
| `src/ui/radar_display.cpp` | Radar drawing |
| `src/ui/strip_canvas.cpp`, `include/ui/retained_display.h` | Low-level drawing into the strip buffer, and the faster display mode |
| `src/ui/theme.cpp` | Colour themes and the altitude colour scale |
| `src/ui/map_layer.cpp`, `src/services/map_store.cpp` | Map drawing and LittleFS storage; the built-in wide-range map (`scripts/build_world_map.py`) |
| `src/ui/status_screens.cpp` | Setup, QR and status screens |
| `src/services/weather.cpp` | Rain frame download and playback |
| `src/services/forecast.cpp`, `route.cpp` | Open-Meteo conditions and forecast, and adsbdb flight routes |
| `src/services/firmware_update.cpp` | Update check, package checks and installation |
| `src/services/web_ui.cpp`, `web_page.h` | Web page and its API |
| `src/services/adsb_client.cpp`, `adsb_store.cpp` | Data feeds, download and parsing |
| `src/services/radar_location.cpp` | Location and saved locations |
| `src/services/wifi_setup.cpp` | Wi-Fi setup and web server start-up |
| `scripts/` | Generators for fonts, aircraft icons, the aircraft type table and the airport database; install image and update packaging |
| `tools/host_preview/`, `tools/host_tests/` | PC preview build and host tests |

### How it draws

- A full 360×360 frame is 259 KB. Each frame is drawn in horizontal strips that share one 32 KB buffer, so it never needs a full frame of internal memory.
- On the RD03, the faster display mode keeps the previous frame and the static background in PSRAM, and sends only the tiles that changed. The map's lines are recorded once and replayed until the map, range or colours change.
- Encrypted connections keep their buffers in PSRAM, which leaves internal memory free for the display's DMA buffers.
- Per-pixel work (rings, lines, icons, blending) uses integers only. Aircraft icons are pre-rotated at build time.
- The browser prepares local maps for flash. Wide views cache a 16,200-byte land mask derived from the built-in shoreline rings.
- The web page streams the retained frame. The fallback path redraws one strip at a time.

### Regenerating assets

```bash
python3 scripts/build_fonts.py path/to/Font-Bold.otf
```

```bash
python3 scripts/build_aircraft_icons.py --preview icons.png
```

```bash
python3 scripts/build_large_airports.py
```

The embedded fonts are [Inter](https://rsms.me/inter/) Bold (SIL Open Font License).

### README images

Build the RD03 firmware once to populate `.pio/libdeps`. The preview uses Bash and C/C++17 compilers. On macOS install SDL2 and pkg-config (`brew install sdl2 pkg-config`). In a Python 3.11+ virtual environment run the following commands.

```bash
python3 -m pip install Pillow playwright==1.52.0
python3 -m playwright install chromium
python3 scripts/update_readme_images.py
```

Use `--force` to render everything, `--only weather` to limit generation to the weather examples, or `--check` for a read-only freshness check. CI compares input and output hashes in `docs/images/manifest.json` so it can detect stale or missing files without relying on identical system fonts across platforms. The generator builds the renderer once and serves the embedded page to Chromium using local fixtures. No radar or provider connection is needed.

### PC preview

`tools/host_preview` compiles the firmware's drawing code for a computer and renders the screen to a BMP from a saved feed response, so you can change the graphics without flashing a board. Run one firmware build first so PlatformIO downloads the libraries.

```bash
tools/host_preview/build.sh
```

```bash
curl -o snapshot.json "https://opendata.adsb.fi/api/v3/lat/40.64/lon/-73.78/dist/21"
```

```bash
mkdir -p out && tools/host_preview/host_preview data out 40.64 -73.78 3 0 snapshot.json
```

The arguments are: font folder, output folder, latitude, longitude, range index (0–6), military-only (0 or 1), then one or more snapshots. Optional environment variables (they keep the `C3_` prefix from C3-Radar):

| Variable | Effect |
|---|---|
| `C3_THEME` | Preset theme number, 0–4 |
| `C3_MAP` | A map file saved from the web page's map builder |
| `C3_MAP_LAYERS` | Map layer switches as a number (127 = all) |
| `C3_AC_SHOW` | Aircraft display switches as a number (31 = all) |
| `C3_ADD_MS` | Extra milliseconds on the clock, for example to catch a flash phase |
| `C3_SWEEP`, `C3_WEATHER` | Set to draw the radar sweep, or the rain overlay and weather page (`weather.bmp`) |
| `C3_HIDE_CLOCK` | Set to hide the clock |
| `C3_WEATHER_TILES` | Folder of RainViewer tiles saved as raw 256×256 RGBA files named `<zoom>_<x>_<y>.rgba`; without it the rain is a synthetic shower. The preview prints `need tile z/x/y` for any that are missing. `python3 tools/host_preview/make_weather_tiles.py` writes a synthetic set around Heathrow (51.47, -0.45) covering every range, with showers, isolated cells, a heavy band with hail across a tile edge, and snow, into `tools/host_preview/weather_tiles/`. |
| `C3_WEATHER_TIME` | Unix time of that rain frame, for the `Rain HH:MM` label |
| `C3_FORECAST` | A saved Open-Meteo `/v1/forecast` answer, for the weather cards |
| `C3_UNITS`, `C3_FILTER` | Units as `<altitude>,<speed>` (as `alt_unit`, `speed_unit`); filters as `<min ft>,<max ft>,<most aircraft>,<ground 0/1>` |
| `C3_CARD`, `C3_ROUTE` | Press the button this many times before drawing; and a route for every card, such as `GB LHR London\|US JFK New York` |

### Web API

Use the device on a trusted LAN. The settings page uses HTTP. Keep the token returned by the arm request for status polling and the subsequent installation. Send the install or upload request after `confirmed` becomes true and before the window expires.

| Request | Purpose |
|---|---|
| `GET /api/state` | Settings, aircraft counts, alerts, places, maps (with storage use and the PSRAM limit), health, `install` (layout, trial and original-firmware state) and `update_version` (empty when unavailable) |
| `GET /api/state?profile=1` | Adds timing and stack samples under `health.profile` ([field definitions](docs/performance.md)) |
| `POST /api/settings` | Form fields, any subset of those below |
| `GET /screen.bmp` | The current screen as a 360×360 BMP |
| `POST /api/map?size=…` | Upload a map file (multipart form); the format is described in `include/ui/map_layer.h` |
| `POST /api/map/delete` | Remove the map in use (or map number `i`, or every map with `all=1`) |
| `POST /api/restart` | Restart and leave safe mode (refused during a trial) |
| `POST /api/install/keep` | Keep a trial installation |
| `POST /api/install/revert` | End a trial and start the original GeekMagic firmware |
| `POST /api/install/stock?token=…` | Start the original GeekMagic firmware after a confirmed `arm?method=stock` |
| `POST /api/update/check` | Check the configured repository for a stable release |
| `POST /api/update/arm?method=online\|file\|stock` | Returns a single-use token with a 30-second tap window. For `file`, include `version`, `digest` (64 lowercase hex characters from PRU1 bytes 56–87) and URL-encoded `notes` (embedded RD03NOTES record or empty). While the original firmware is installed, `online` and `file` also need `replace_original=1`. |
| `GET /api/update/status?token=…` | Release, progress and confirmation state |
| `POST /api/update/install?token=…` | Install a confirmed GitHub release |
| `POST /api/update?token=…` | Stream a confirmed update package (multipart form) |

Fields accepted by `/api/settings`:

| Field | Meaning |
|---|---|
| `pos` | `latitude,longitude` (separate `lat` and `lon` also work) |
| `place_add`, `place_go`, `place_del` | Save the current centre under a name; jump to saved location N; remove saved location N |
| `range` | Range preset, 0–6 (5 to 200 km) |
| `mil`, `miles`, `runways`, `ground` | 0 or 1 |
| `min_alt`, `max_alt` | Altitude limits in feet, 0 = none (up to 60000) |
| `max_ac` | Most aircraft shown, 1–64 |
| `alt_unit`, `speed_unit` | 0 feet, 1 flight level, 2 metres; 0 knots, 1 km/h, 2 mph |
| `adaptive` | Adaptive labels, 0 or 1 |
| `police_symbols`, `medical_symbols` | Show police and medical symbols independently (0 or 1, both default to 1) |
| `police_ids`, `medical_ids` | Lists of exact ICAO addresses or registrations |
| `ac_show` | Bit mask: 1 callsign, 2 type, 4 altitude, 8 speed line, 16 trail |
| `map_layers` | Bit mask: 1 coast and lakes, 2 rivers, 4 borders, 8 motorways, 16 main roads, 32 towns, 64 airfields |
| `theme` | Preset 0–4, or 255 for custom |
| `auto_day` | Daylight theme between sunrise and sunset, 0 or 1 (state also gives `day_active`) |
| `custom`, `custom_alt` | Fourteen `RRGGBB` values separated by commas; colour by altitude 0 or 1 |
| `brightness`, `rotation`, `invert` | 5–255; 0–3 quarter turns; 0 or 1 |
| `weather`, `sweep`, `clock` | 0 or 1 |
| `auto_flight_s`, `auto_weather_s` | Seconds on the radar / weather page before switching to the other; 0 stays (10–3600) |
| `timezone` | `utc` or `uk` |
| `name`, `port` | Device name; web server port |
| `backup_ssid`, `backup_pass` | Backup Wi-Fi network; an empty `backup_ssid` removes it. State gives `backup_ssid` only, never the password |

## Credits and licence

- Forked from [C3-Radar](https://github.com/ShadowStacker/C3-Radar) by ShadowStacker, a port of [ESP32-Plane-Radar](https://github.com/MatixYo/ESP32-Plane-Radar) by MatixYo.
- Aircraft data: [adsb.fi](https://opendata.adsb.fi/), [adsb.lol](https://www.adsb.lol/) and [airplanes.live](https://airplanes.live/).
- Weather data: [RainViewer](https://www.rainviewer.com/) (rain radar) and [Open-Meteo](https://open-meteo.com/) (conditions and forecast, CC BY 4.0).
- Flight routes: [adsbdb](https://www.adsbdb.com/). Aircraft type designators: ICAO Doc 8643, via [tar1090-db](https://github.com/wiedehopf/tar1090-db). Country flags: [flag-icons](https://github.com/lipis/flag-icons) (MIT).
- Airport data: [OurAirports](https://ourairports.com/). Map data: © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, via the Overpass API. Wide-range map: [Natural Earth](https://www.naturalearthdata.com/) (public domain).
- Libraries: [LovyanGFX](https://github.com/lovyan03/LovyanGFX), [WiFiManager](https://github.com/tzapu/WiFiManager), [ArduinoJson](https://github.com/bblanchon/ArduinoJson).

Released under the [MIT licence](LICENSE).
