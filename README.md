# Open Exile

Open Exile is a modern way to play older 2D CRPGs, specifically Blades of Exile
and, eventually, the rest of the Exile series as scenarios. It is a fan project
born out of love for the games of this era and for the Exile series by
[Jeff Vogel](https://www.spiderwebsoftware.com/misc/jvogel.html) /
[Spiderweb Software](http://www.spiderwebsoftware.com/). It is not affiliated
with Spiderweb Software or OpenBoE in any official capacity.

It is built out of Blades of Exile and is intended first and foremost for the
Exile series (Exile I, II, III, and Blades of Exile). It is also a way to run
other older CRPGs from that era.

Open Exile is an unofficial fork of [Open Blades of Exile (OBoE)](https://codeberg.org/OpenBoE/oboe).
OBoE continues the GPLv2 release of Blades of Exile by
[Spiderweb Software](http://www.spiderwebsoftware.com/).
Open Exile is not affiliated with Spiderweb Software or the OpenBoE project.

Blades of Exile scenarios and saves are supported now. Support for the other
Exile titles is a roadmap goal. Those titles are not yet supported.

If you are looking for an official, up-to-date version of these games, see the
[Avernum](https://www.spiderwebsoftware.com/avernum/avernumold/index.html)
series, which is the de facto way to play new Exile games. Open Exile exists to
preserve the 2D games of this era that no longer run well on modern systems.

## Vision

Open Exile is a preservation project, not a remake. The Exile games keep
their writing, combat, mechanics, and tile art. A change to old scenario
behavior is a bug; legacy scenarios keep their original rules.

What changes is presentation and platform support: SDL3, C++23, the
single-window Dear ImGui HUD, widescreen and HiDPI from 1280x720 up,
dark-town lighting sized to the wider view distance, a clearer dialogue
interface, and data-driven rulesets.

Upstream OBoE keeps the classic Blades of Exile experience and format as
shipped. Open Exile starts from that compatibility and extends the engine
into a general 2D tile CRPG runtime. The planned path is Exile I to III
first, then conversion scripts that run other classic tile games (Nethergate,
Ultima I to VII, Enchantasy) as scenarios, without distributing their
copyrighted assets.

The most useful contributions right now are testing the Exile I to III
conversion pipeline, checking resolutions above 720p, and engine bug reports.
See [CONTRIBUTING.md](CONTRIBUTING.md).

## Features

- SDL3 engine written in C++23 and built with CMake.
- Dear ImGui single-window HUD and dialogs for the party, inventory, map, log,
  action tray, spell picker, and talk/shop interfaces.
- HiDPI support and a minimum window size of 1280x720 (720p).
- Dynamic party capacity and paging for parties with more than six PCs.
- Data-driven rulesets.
- Endless mode (alpha).
- Replay recording and playback, plus unit, replay, and visual test harnesses.
- Engine bug fixes from OBoE and fixes made in this fork.
- Dark-town alpha lighting, with fog only on the map tab.

The game, character editor, and scenario editor are all built.

## Build

### Prerequisites

- CMake 3.24 or newer.
- Ninja or another CMake generator.
- A 64-bit C++23 compiler, such as Apple Clang, Clang, or GCC.
- SDL3, SDL3_image, and SDL3_ttf.
- zlib, plus the X11 development files on Linux.

The other dependencies, including Dear ImGui, fmt, Catch2, pugixml, and
nlohmann/json, are vendored under `deps/`. A normal clone is sufficient; do not
use `--recursive`.

### macOS

Install the dependencies with Homebrew:

```sh
brew install cmake ninja sdl3 sdl3_image sdl3_ttf zlib
```

### Ubuntu and Linux

Install the available build packages:

```sh
sudo apt update
sudo apt install cmake ninja-build zlib1g-dev libx11-dev
```

Install the SDL3, SDL3_image, and SDL3_ttf development packages from your
distribution, or build them from source. Their package names and availability
vary by distribution and release.

### Windows

Use Clang or MinGW, not MSVC. Install SDL3, SDL3_image, SDL3_ttf, and zlib, then
add `-DCMAKE_PREFIX_PATH=<dependency-prefix>` to the configure command.

### Clone and build

Clone and build from the repository root:

```sh
git clone https://github.com/marcsnid/open-exile.git
cd open-exile
cmake --preset default
cmake --build --preset default
ctest --preset default
```

The game, editors, and test executables are written under `build/cmake/bin`.

Run the converted-scenario load check, replay suite, and SDL3 smoke test from
the repository root. Run the converted-scenario check after any converter change:

```sh
./test/converted_load.sh
./test/replays.sh 0
./build/cmake/bin/boe_sdl3_smoke --auto
```

### Linux notes

- Linux uses `zenity` for native file dialogs.
- The Linux menu bar currently supports keyboard shortcuts only.

## License and credits

Open Exile is distributed under GPLv2. See [LICENSE.txt](LICENSE.txt).

Blades of Exile was created by Spiderweb Software. The upstream
[OpenBoE project](https://codeberg.org/OpenBoE/oboe) continues its GPLv2 release.

Third-party components vendored under `deps/` retain their own licenses.

## AI assistance

Parts of this fork were written or edited with assistance from AI tools. The
maintainer reviews and tests changes before release, but AI-assisted changes can
contain mistakes. Report issues on the
[GitHub issue tracker](https://github.com/marcsnid/open-exile/issues).
