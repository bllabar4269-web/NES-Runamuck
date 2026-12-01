# Runamuck

Runamuck is a Nintendo Entertainment System (NES) emulator written in C++20.

**Status:** Active development. The MOS 6502 CPU, CPU/PPU buses, five-channel
APU audio synthesis (including DMC), scanline and dot-based PPU renderers,
controller input, and a native Windows visual runner with live PPU debug tools
are implemented. The goal is to play the majority of NES games.

## Build and Run (Windows)

Runamuck currently launches from its CMake build output; it does not yet have a
desktop installer or packaged shortcut.

Requirements: Windows, CMake 3.20 or newer, and Visual Studio 2022 with the
Desktop development with C++ workload. The first configure downloads the
pinned SDL 3.2.10 source.

From the repository root in PowerShell, configure, build, and test:

```powershell
cmake -S . -B build\vs2022 -G "Visual Studio 17 2022" -A x64
cmake --build build\vs2022 --config Debug
ctest --test-dir build\vs2022 -C Debug --output-on-failure
```

Build the Release runner:

```powershell
cmake --build build\vs2022 --config Release
```

The Release executable is `build\vs2022\Release\runamuck_visual.exe`.

### Run a Game

Use a legally obtained `.nes` ROM; ROM files are not included with Runamuck.
Pass its path to the runner, or launch the runner without arguments and select
**File > Open ROM...** (Ctrl+O):

```powershell
& ".\build\vs2022\Release\runamuck_visual.exe" "C:\path\to\your\roms\game.nes"
```

To enable MMC1/PPU trace logging:

```powershell
& ".\build\vs2022\Debug\runamuck_visual.exe" "C:\path\to\your\roms\game.nes" --trace-mmc1
```

## Compatibility and Verified Titles

The long-term goal is to play the majority of NES games, going well beyond basic NROM titles. Because cartridge boards rely on different hardware mappers, the cartridge system uses an extensible mapper interface. Mapper support and game compatibility are validated incrementally; compatibility can vary by ROM revision and region.

Implemented mapper IDs:

| Mapper | Board |
| --- | --- |
| 0 | NROM |
| 1 | MMC1 |
| 2 | UxROM |
| 3 | CNROM |
| 4 | MMC3 |
| 9 | MMC2 |

NES 2.0 header parsing is partial, not complete: standard linear PRG/CHR ROM sizes and RAM-size metadata are parsed, but exponent-form ROM sizes are rejected, and this PPU requires at least 8 KB of CHR RAM for NES 2.0 cartridges without CHR ROM.

The following seven titles have been reported to run cleanly in visual testing. This reflects the specific ROMs tested, not a guarantee for every regional or revision variant.

| Game | Reported result |
| --- | --- |
| Mario Bros. | Runs cleanly |
| Caveman Games | Runs cleanly |
| Bases Loaded II: Second Season | Runs cleanly |
| Mike Tyson's Punch-Out!! | Runs cleanly |
| Tecmo Super Bowl | Runs cleanly, including cutscenes |
| Solomon's Key | Runs cleanly |
| Blades of Steel | Runs cleanly |

Super Dodge Ball was previously documented as playable, with sprite and character visibility issues resolved.


## Architecture and Current Features


### CPU and Memory

• MOS 6502 CPU (Cpu6502): Full instruction stepping, cycle counting (including page-crossing penalties), status flags, NMI/IRQ handling, and optional trace logging for PPUSTATUS reads, OAMDMA transfers, and shadow-OAM writes.
• NES CPU Bus (NesBus): 2 KB internal RAM mirrored across 0x0000–0x1FFF, memory-mapped PPU (0x2000–0x3FFF), APU (0x4000–0x4013, 0x4015, 0x4017), OAM DMA (0x4014), serial controller ports (0x4016–0x4017), and open-bus behavior on unmapped reads.

### Audio (APU)

• 5-Channel APU Synthesis (Apu):
	• Two Pulse channels (envelopes, sweeps, length counters, duty cycles).
	• Triangle channel (linear and length counters).
	• Noise channel (LFSR shift register with mode flag and envelope).
	• DMC (Delta Modulation Channel) ($4010–$4013) with CPU bus DMA sample reading, CPU cycle stalling, loop/IRQ flags, and 7-bit DPCM output for voice and percussion samples.
• Timing & Output: 4-step and 5-step frame sequencer with frame and DMC IRQ support, 44.1 kHz float resampling, DC-blocking high-pass + low-pass filtering, and live SDL3 audio playback.

### Cartridges and Mappers

• Cartridge Loader: Parses iNES 1.0 headers and a subset of NES 2.0 headers, records mapper and submapper IDs, manages PRG/CHR ROM and RAM sizes, and allocates CHR RAM when needed. NES 2.0 exponent-form ROM sizes and CHR-RAM configurations below 8 KB are not supported yet.
• Mapper Interface: Handles CPU/PPU address mapping, nametable mirroring, and optional clock/IRQ hooks.
• Implemented Mappers: NROM (Mapper 0), MMC1 (Mapper 1, with optional register/banking trace logging), UxROM (Mapper 2), CNROM (Mapper 3), MMC3 (Mapper 4), and MMC2 (Mapper 9).

### PPU and Rendering

• Core PPU (Ppu & PpuBus): PPU memory, registers, nametable mirroring, background/sprite rendering, sprite-zero hit, and VBlank NMI generation.
• Dot Renderer (Default in Visual Runner): Per-pixel path clocking background nametable, attribute, and pattern fetches through shifters with per-dot horizontal/vertical scroll updates. Fetches sprite CHR data in ascending OAM order to preserve MMC2 latch behavior. (Note: Sprite evaluation/fetches remain scanline-based, and CPU writes apply at instruction boundaries).
• Scanline Renderer: Available as a toggleable compatibility fallback (Graphics -> Dot-Accurate Renderer in the visual runner).

### Windows Visual Runner and Debug Tools

• Frontend (runamuck_visual): Native Win32 window with menu bar, integer scaling (1x–4x), borderless fullscreen, pause/reset, 2x turbo speed, mute/volume presets (25%–100%), and SDL3 audio + gamepad support.
• Live PPU Debug Viewer: Built-in overlay (Tab or F1) featuring a live OAM Sprite Reader (all 64 entries) and a paged VRAM / CHR Bank Reader ($0100-byte windows with live 4 KB CHR bank mapping and PPUCTRL readout).
• Diagnostics: Window title displays live loop FPS and per-frame CPU/PPU work time.

### Automated Test Suite

• CTest Targets: cpu_tests, nes_bus_tests, cartridge_tests, nrom_mapper_tests, ppu_tests (covering dot-timed background fetching, MMC2 OAM ordering, and RAM mirroring), and scanline_tests (checks every visible pixel in both renderers).

## Controls and Shortcuts


### CLI Flags

```powershell
.\build\vs2022\Release\runamuck_visual.exe [path/to/rom.nes] [--dot-renderer] [--trace-mmc1]
.\build\vs2022\Release\runamuck_visual.exe --scanline-test [--dot-renderer]
```

• --dot-renderer: Explicitly enables the dot-accurate PPU renderer (enabled by default in the visual runner).
• --trace-mmc1: Writes CPU, PPU, and MMC1 banking traces to <rom_name>-mmc1-ppu-trace.log in the working directory.
• --scanline-test: Shows a generated scanline pattern in the visual runner instead of loading a ROM; toggle Graphics -> Dot-Accurate Renderer to compare renderers. Do not combine this flag with a ROM path.

### NES Controller Mapping

Xbox and PlayStation-compatible controllers are detected automatically via SDL3, with keyboard fallback for Port 1:

NES Input	Keyboard	Gamepad (SDL3)
D-Pad	Arrow Keys	D-Pad
A	Z	South Button (A / Cross)
B	X	East Button (B / Circle)
Select	Right Shift	Back / View / Create
Start	Enter	Start / Menu / Options


### Emulator and Debug Hotkeys


Action	Shortcut
Open ROM	Ctrl+O
Reset Emulation	Ctrl+R
Pause / Resume	P
Mute / Unmute Audio	M
Toggle Fullscreen	Alt+Enter
Toggle PPU Debug Viewer	Tab or F1
Switch OAM / VRAM View	1 (OAM), 2 (VRAM), or F2
Page VRAM Address (±$0100)	Page Up / Page Down


## Roadmap

1. Lock In Regression Tests: Add focused CTest coverage for the DMC channel, mapper banking and IRQs, OAM DMA, APU frame/DMC IRQs, and rendering fixes across the visually tested titles.
2. Advance Dot-Renderer Timing: Implement per-dot sprite evaluation/fetches and tighter CPU-to-PPU sub-instruction phase alignment (keeping all accesses routed through PpuBus).
3. Expand Mapper & Header Support: Add more mapper implementations and broaden NES 2.0 coverage, including currently unsupported ROM-size encodings.
4. Broaden ROM Validation: Validate against standard NES accuracy test suites (such as nestest and blargg CPU/PPU/APU suites) and additional NES titles.

## Performance Guardrails

Past iterations showed that naive cross-frame tile caching can degrade performance when CHR churn and cache-miss overhead outweigh reuse (per-scanline palette reuse performed significantly better). Any optimization work must follow these rules:
• Profile First: Benchmark deterministic input replays on representative gameplay before and after changes.
• Isolate Costs: Measure CPU and PPU rendering separately without double-counting PPU advancement occurring during CPU bus ticks.
• Bound Caches: Keep caches size-bounded, invalidate cleanly on source writes, and measure miss-path overhead alongside hit rates.
• Verify Accuracy: Pair all performance benchmarks with CPU/PPU state and rendered-frame regression tests.
