# TERRAIN RUN

**Fly the real world. Stay below the radar.**

![Terrain Run: a stealth aircraft banks through an Alpine valley](screenshots/02-lauterbrunnen-gate-run.jpg)

Terrain Run is an arcade flight game played over the actual Earth. Every canyon wall, ridge line, and city block you thread is real data streamed into the game while you fly. Nothing is a hand-built level: the world arrives tile by tile from [Cesium](https://cesium.com), through [Cesium for Unreal](https://github.com/CesiumGS/cesium-unreal), into Unreal Engine 5.

It is also a showcase. Terrain Run exists to show what Cesium for Unreal can do when a game leans on it for everything: streaming terrain, 3D buildings, photogrammetry and scanned scenes, all georeferenced and all live.

---

## The premise

An enemy radar network watches the sky. Fly high and it sees you. Fly low, in the folds of the land, and the mountains hide you.

You are the pilot of a low-observable aircraft with one job: get to the relay site without being painted. The terrain is your cover and your hazard. Hug the valley floor, slip under the ridge, and let the real landscape do the masking.

Reach the relay and the flight clock stops. Then the mission changes. You have to acquire the target and scan it: memorise a four-button sequence, then enter it before the window closes. A clean scan is worth a fortune.

*(The radar, the routes and the operations are fictional and illustrative. The ground under them is not.)*

![Choose a mission from a live globe](screenshots/01-choose-a-mission.jpg)

---

## Pick your aircraft

Each mission is flown with the aircraft built for it.

| Aircraft | What it is | How it flies |
|---|---|---|
| **LANTERN** | Survey hexacopter, 6 kg | Hovers, strafes, turns on the spot. Built for canyons and city streets. |
| **PETREL** | Low-altitude fixed wing | Light and agile. Rewards smooth lines along a ridge. |
| **HALCYON** | High-speed stealth jet | Over 200 m/s through narrow mountain valleys. No room to be sloppy. |

---

## The missions

### Glass Canyon: New York City (LANTERN)
Down Sixth Avenue at 35 storeys, between the Rockefeller Center towers, with the glass walls close on both sides. Thread eight gates down the avenue, then fly through the **scan portal**, a green hexagon hanging in the air, to start the scan of 30 Rockefeller Plaza. Real Manhattan, streamed live.

![Flying through the scan portal over Midtown](screenshots/04-nyc-scan-portal.jpg)

![Scanning 30 Rockefeller Plaza](screenshots/05-nyc-target-scan.jpg)

### Lauterbrunnen (HALCYON)
A jet through the Swiss Alps, down a steep glacial valley. Fast, tight and unforgiving.

### Waimea Canyon, Kauai (PETREL)
Low over the red cliffs and green ridges of the "Grand Canyon of the Pacific", ending at a relay substation captured as a Gaussian splat scan.

![Low pass over Waimea Canyon](screenshots/03-waimea-low-pass.jpg)

![Scanning the relay substation](screenshots/06-waimea-target-scan.jpg)

### Zion National Park (LANTERN)
A hexacopter among the sandstone walls of Zion Canyon.

---

## How a run plays

1. **Choose** a mission on a spinning globe.
2. **Brief**: see the route and the hazards.
3. **Fly**: take as many gates as you dare. Chain rings for a streak multiplier up to 3x, and bullseyes score more. Beat the par time for a speed bonus.
4. **Stay hidden**: the terrain masks you from the radar. Rise above it and you get locked.
5. **Relay reached**: the flight clock stops.
6. **Scan**: memorise the four-button code and enter it. +5,000 for a clean one.
7. **Debrief and recap**: your flight, your score, your rank on the wall.

Do not fly into the ground. The ground is real, and it does not forgive.

**Controls:** keyboard or gamepad. Steer and pitch with `A` `D` and `W` `S` (or the right stick). Faster and slower with `Shift` or `E` and `Ctrl` or `Q` (or the triggers). Look around with `I` `J` `K` `L` (or the left stick).

---

## A showcase for Cesium and Cesium for Unreal

Terrain Run is built to put Cesium for Unreal through its paces, and everything you see in a flight is the plugin at work.

- **Streaming 3D Tiles.** The whole place streams in as you fly, at a level of detail chosen for where you are looking. There is no hand-built level: each mission is a place on Earth, loaded from tiles.
- **Cesium World Terrain and satellite imagery.** Global elevation with real imagery draped over it, from the Alps to Hawaii to Manhattan.
- **Cesium OSM Buildings.** Every tower along Sixth Avenue is a real building, extruded to its real height.
- **Gaussian splats.** Scanned scenes such as the Waimea relay substation are streamed from Cesium ion and rendered in the world next to the terrain.
- **True-to-earth georeferencing.** Positions are real latitudes, longitudes and heights. A gate is a coordinate, not a model placed by hand.
- **Cesium ion.** The terrain, buildings and scans are hosted and delivered through ion.

The in-game "what you just saw" screen lists these after every flight.

---

## Run it yourself

You need Windows 10/11 x64, Unreal Engine 5.8, Visual Studio with the "Game development with C++" workload, and a free [Cesium ion](https://ion.cesium.com) account for the data.

1. Clone the repository with Git LFS enabled (the Cesium plugin ships prebuilt native libraries).
2. Put your Cesium ion access token where the game can read it, either in the `CESIUM_ION_TOKEN` environment variable or in `%USERPROFILE%\.config\groundtruth\cesium_ion_token`. Never commit it.
3. Run `windows\Setup-TerrainRun.ps1` and fix anything it marks `FIX`.
4. Run `windows\Update-And-Build.ps1 -Package` to build, cook and package a playable game.
5. Launch `Unreal\GroundTruth\Scripts\booth_launch_win.ps1`, or open `Unreal\GroundTruth\GroundTruth.uproject` in the editor.

The music is not part of this repository.

The Cesium for Unreal plugin in `Unreal/GroundTruth/Plugins/CesiumForUnreal` is a lightly patched copy of the open-source plugin, used under its Apache 2.0 licence.

---

## Data and attributions

Terrain Run's world is made of other people's data. Thanks to:

Cesium ion. Data available from the U.S. Geological Survey, (c) CGIAR-CSI, produced using Copernicus data and information funded by the European Union (EU-DEM layers), Land Information New Zealand, data.gov.uk, and Geoscience Australia. (c) OpenStreetMap contributors (ODbL 1.0, https://www.openstreetmap.org/copyright). Mini-map imagery (c) Microsoft Bing Maps.

The terrain, buildings and imagery are real. The missions, the radar, the routes and the aircraft behaviour are fictional.

*Internal project and code name: GroundTruth (`Unreal/GroundTruth`).*
