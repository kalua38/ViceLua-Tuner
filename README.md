<p align="center">
  <img src="assets/cover.jpg" alt="ViceLua Tuner — PS5 Retail XOM 30 to 60 FPS Frame Generation for GTA VI" width="100%">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Version-1.2.2-d946ef?style=for-the-badge" alt="Version 1.2.2">
  <img src="https://img.shields.io/badge/PS5_Firmware-14.xx_(Tested_14.42)-7c3aed?style=for-the-badge" alt="PS5 FW 14.xx">
  <img src="https://img.shields.io/badge/Mode-Retail_XOM_(No_Decrypt)-06b6d4?style=for-the-badge" alt="Retail XOM">
  <img src="https://img.shields.io/badge/Game-GTA_VI_01.003.001-f43f5e?style=for-the-badge" alt="GTA VI 01.003.001">
  <img src="https://img.shields.io/badge/License-GPL--3.0-22c55e?style=for-the-badge" alt="GPL-3.0">
</p>

# ViceLua Tuner (v1.2.2)

**ViceLua Tuner** is an open-source PlayStation 5 payload that brings **smooth, virtually locked 60 FPS GPU Frame Generation**, **low input lag (~87–95 ms)**, **live Field of View (80%–140%)**, and **linear-HDR image tuning** (removing the top/bottom dark vignette bands, plus brightness, saturation, and warmth) to **Grand Theft Auto VI** — running on **100% Retail encrypted (XOM) copies** on Firmware 14.xx with **zero game files modified on disk** and **no ShadowMount+ or decrypted game dump required**.

---

## Project Note & Community Sharing

I built and iterated on this tool for my own **PlayStation 5 Slim (`CFI-2015`, Firmware `14.42`)** running a **retail `PPSA01547` (`01.003.001`)** copy of GTA VI. My goal was simple: get a genuinely smooth, responsive **60 FPS** experience **without lowering graphics settings**, keeping native **1440p → 4K HDR** image quality and crisp HUD/minimap rendering.

It works reliably, feels great in real gameplay, and I'm sharing the complete source code and release build publicly so anyone with a retail PS5 copy can enjoy it too.

> **Shared As-Is / Forks Welcome:** I am **not** actively maintaining a PR review queue or taking feature requests on this repository. If you want to fork it, optimize it further (by hand or with AI coding agents like Claude Opus / Gemini), add new features, or port the architecture to other PS5 games, **you are 100% welcome to do so under GPL-3.0!**

---

## Tested Hardware & Real Measured Performance

All numbers below were measured directly on a **PS5 Slim (`CFI-2015`, FW `14.42`)**, retail **GTA VI `PPSA01547` `01.003.001`**, using the built-in hardware flip-to-pad microsecond telemetry (`fg_lag.h` / `fg_trace.h`):

| Configuration (PS5 Slim, Retail XOM) | Displayed FPS | Real FPS | Measured Input Lag (Pad → Video Out) | GPU-Limited Time | Notes |
| --- | :---: | :---: | :---: | :---: | --- |
| **Stock GTA VI (No ViceLua Tuner)** | 30.0 | 30.0 | ~125–135 ms | — | Stock 30 FPS cap & render queue |
| **ViceLua Tuner v1.2 — 1440p (Stock Graphics)** | **59.9** | ~29.5–29.9 | **~87–95 ms** at a steady 30 (~100–112 ms while the GPU is the limit) | ~15–40% in dense city | Full stock 1440p → 4K HDR visuals, zero downgrades |
| **ViceLua Tuner v1.2 — 1260p** | **59.9** | ~29.9 | **~88 ms** avg (99 ms max) | **0%** | Massive GPU headroom, ultra-consistent feel |
| **ViceLua Tuner v1.2 — 1080p** | **59.9** | ~29.9 | **~87 ms** avg (97 ms max) | **0%** | 0 repeated frames, 0 late frames |

*Note: `fg_lag.h` measures pad read to the **real** frame reaching video out. Because the interpolated frame appears **16.7 ms earlier** and already contains 50% of your camera/world motion, perceived motion responsiveness may feel quicker than the raw real-frame metric (an estimate; that part was not measured). The 1260p and 1080p rows are short samples of 1.5–2 minutes in one heavy area.*

### My Daily-Driver Settings
- **Frame Rate:** `30 to 60` *(launch GTA VI with this already selected so memory is reserved at boot)*
- **Input Lag:** `Low` *(`lag_steady` + `lag_soft` are on by default since v1.2.1; in the v1.2 build they were off unless set by hand)*
- **Internal Resolution:** `Original (1440p)` for maximum sharpness — or `1260p` if you want locked ~88 ms input lag even in the heaviest downtown intersections
- **Field of View:** `115%`–`120%`
- **Dark Bands:** `Remove`
- **Brightness / Saturation / Warmth:** `105%` / `110%` / `50`
- **Shadows / Draw Distance:** `Original` *(measured standing still in a GPU-limited spot: no shadow level, draw distance 70–90% or FOV 110–120% changed the frame time by more than ±0.7 ms, so they are not a way to lower input lag; internal resolution is)*

---

## How It Works Under the Hood

Unlike tools that require a decrypted game dump (ShadowMount+) and call `kernel_mprotect(PROT_EXEC)` on freshly allocated memory, **ViceLua Tuner** is engineered specifically for **Retail XOM (Execute-Only Memory)** on FW 14.xx, where the game's `.text` segment is `prot=0x4` (unreadable and unwritable via `mdbg`) and the hypervisor blocks new executable mappings:

1. **Zero-`.text`-Write XOM Injection (`< 13.8 KB` Freestanding Runtime):**
   - The entire in-game runtime (`src/fg/fg_runtime.c`) is compiled with `-Oz -fPIE -ffreestanding -mno-sse` and **zero `.rodata`** so the full 60 Hz + tint build fits in **`13,806 / 13,808 bytes`** inside existing executable padding caves, hooked strictly via writable RELRO/vtable pointers with **zero `PT_ATTACH`** and **zero `.text` writes**.
2. **Hand-Written PS5 Oberon (`gfx1013`) RDNA2 Compute Shaders (`src/fg/*.s`):**
   - **`fg_inter.s` (27.6 KB, 32 VGPRs) & `fg_inter_pre.s` (26.9 KB, 56 VGPRs):** Bidirectional interpolation using GTA VI's real 3D motion vectors and depth buffer (copied safely per-frame by `fg_copy` right after the upscaler so nothing overwrites them), with specialized guards for spinning wheels, overhead power lines, foliage, vehicle shadows, and foreground disocclusion edges.
   - **`fg_fill.s` (12.2 KB, 32 VGPRs):** Elastic hitch-fill extrapolation when a real frame misses its VBlank deadline, keeping motion smooth instead of repeating a frozen frame.
   - **`fg_tint.s` (412 B, 12 VGPRs):** Lightweight 1440p linear-HDR compute pass running *before* tone-mapping and HUD composition to remove GTA VI's top/bottom dark vignette bands and apply live brightness, saturation, and warmth adjustments identically to real and generated frames.
   - **Live UI-Layer Masking (`fg_ui`):** Masks the game's own HUD layer so the minimap, reticle, subtitles, and menus stay crisp with zero smearing.
3. **Dedicated Async GPU Compute Queue (`0x2f`) + v1.2 ASLR Fix:**
   - Routes all Frame Generation compute passes onto an idle PS5 GPU async compute queue (`0x2f` — ~0.00 ms wait, ~1.5 ms GPU execution) so interpolation never stalls behind the next game frame.
   - On FW 14.xx, ViceLua Tuner enforces a strict 16 MB safety guard around the hypervisor trap window at `0x800000000`. When ASLR places `libSceAgcDriver` inside that guard window (about 3 game starts in 20 on the test console), its queue table cannot be read and v1.1 needed the game to be reopened. Since **v1.2** the queue `0x2f` is then asked anyway, from the memory map alone and with the same ten probe words, without touching the forbidden window. *This path passes the host tests but had not yet been triggered on a real console when this was written; if the TV still says the fast queue did not engage, close and reopen the game.*
4. **Input Lag Optimization (`fg_jit` + `lag_steady` + `lag_soft`):**
   - **Just-In-Time DualSense Sampling (`fg_jit`):** Measures exact pad-to-VBlank slack on every frame and sleeps *before* `scePadReadState` instead of letting frames sit in a render queue — cutting **~35–45 ms** of input lag below stock 30 FPS.
   - **v1.2 `lag_steady`:** Keeps the pad read from being held 13–16 ms too early for two seconds after every stretched frame (`lift_us`) and prevents unnecessary stretches while the game holds 30 FPS. Measured in alternating one-minute turns: **87 ms median with it, 95 ms without**, with fewer stretches and no extra late frames.
   - **`fg_keep.h` + v1.2 `lag_soft`:** In GPU-limited zones `fg_keep` shortens the line of frames waiting for the GPU (measured about **20 ms** earlier input there, already in v1.1). `lag_soft` regulates that line smoothly instead of dropping and retaking it: measured over five pairs of heavy play, **113.6 ms vs 116.4 ms**, 25.3 vs 24.4 real FPS, and 3 late frames instead of 14.
   - Both rules are **on by default since v1.2.1**. They can be set with `lag_steady=0|1` and `lag_soft=0|1` through `POST /api/config`. `lag_stay` exists but stays off: it trades real frames for lag.
5. **Live Field of View Without `.text` Patches (`vt_camera` / `vt_view.h`):**
   - Copies the camera object's vtable into writable memory and redirects only the FOV getter entry — allowing live `80%–140%` FOV adjustment without modifying a single byte of game code.
6. **Zero-Dependency Neon Web UI & PS5 Media Tile:**
   - Embedded HTTP server on port `6160` (`ui/index.html`) with live FPS & frame-pacing graph, responsive mobile layout, and automatic PS5 Media tab tile (`VTUN00001`).

---

## Installation & Usage (PS5)

### Requirements
- A jailbroken **PS5 / PS5 Slim / PS5 Pro** with an ELF loader listening (tested on **FW `14.42`**;).
- **GTA VI** retail or dump copy — tested on **`PPSA01547` (`01.003.001`)**. *(No ShadowMount+ or decrypted eboot needed.)*
- Phone or PC on the same local Wi-Fi/LAN to access the Web UI (optional — defaults work out of the box).

### Step-by-Step Setup
1. **Download `ViceLuaTuner.elf`** from the [Releases](../../releases) page (or build it yourself below).
2. **Make sure GTA VI is closed.**
3. **Send `ViceLuaTuner.elf` to your PS5**:
   - **Via PS5 Payload Manager:** copy `ViceLuaTuner.elf` into your local payloads folder and launch it before opening GTA VI.
4. **Wait for the TV notification:** `ViceLua Tuner ready` — it displays your Web UI address (`http://<YOUR-PS5-IP>:6160`).
5. **Open the Web UI** on your phone/PC (`http://<YOUR-PS5-IP>:6160`) or via the **ViceLua Tuner** tile in your PS5 Media tab.
   - Make sure **Frame Rate** is set to **`30 to 60`** *before* launching the game so memory is reserved at boot.
6. **Launch GTA VI and play!** All enhancements (enhanced shaders, UI masks, fast GPU queue `0x2f`, low input lag, dark bands removal, and FOV) activate automatically once you load into the world.
7. **When finished:** close GTA VI cleanly before powering off or putting the PS5 into rest mode.

> **After a full reboot:** resend `ViceLuaTuner.elf` before launching GTA VI. All of your saved settings persist automatically in `/data/vicetuner/config.txt`.

### Controller Shortcuts
- **`L1 + R1 + Down` (hold 2 s):** Pause Frame Generation *(tap to re-enable)*.
- **`L1 + R1 + Right`:** Place a timestamp marker when recording diagnostics.
- *(Shortcuts can be toggled off in the System tab when entering in-game phone cheat codes.)*

### Safety & Auto-Recovery
- **Single unexpected close:** notifies you on next launch without altering your settings.
- **Two crashes in a row:** automatically falls back to **Basic Mode** (standard 30 → 60 FPS). One click on **Re-enable Enhanced Image** in the Web UI restores full enhancements.
- **Per-option crash guard:** if the game closes right after enabling FOV, Dark Bands, or custom internal resolution, only that option resets automatically. The input-lag pair that ships switched on (`lag_steady` + `lag_soft`) is not on trial. A rule set to another value by hand (`lag_stay=1`, or the measuring mode `2`) is: if the game closes by itself within its first ten minutes of play, the three rules are switched off and the TV says so.

---

## Building from Source

### Option 1 — Docker (Recommended, Reproducible Build)
Requires only Docker Desktop / Docker Engine:

```bash
./build.sh
```

This builds the Ubuntu 24.04 + LLVM 18 + `ps5-payload-sdk` (v0.50 + FW 14.xx CRT) container from [Dockerfile](Dockerfile) and outputs `src/ViceLuaTuner.elf`.

### Option 2 — Native macOS / Linux Toolchain
Requires **LLVM 18** (`clang-18`, `llvm-objcopy`, `llvm-objdump` with `amdgcn` target) and **[ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk)** (with FW 14.xx CRT):

```bash
export LLVM_CONFIG=/path/to/llvm-18/bin/llvm-config
export PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk
make -C src
```

Or let `build-local.sh` find LLVM 18 and run `make` for you:

```bash
PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk ./build-local.sh
```

To build and deploy directly to your PS5:
```bash
make -C src send PS5_HOST=<YOUR-PS5-IP>
```

### Running the Tests
The host tests need no console. Build once first (the tests use the generated shader and UI headers), then:

```bash
./test.sh          # every test of src/tests (a few minutes)
./test.sh quick    # without the largest one
```

Results are printed one line per test; logs go to `build/tests/`.

---

## Repository Structure

```text
├── assets/          # Neon logo (icon.svg, icon.png, icon0.png) & GitHub cover banner
├── src/
│   ├── core/        # XOM injection, DMAP page-table walker, build profiles, heap/120Hz helpers
│   ├── fg/          # <13.8 KB PIC FrameGen runtime (fg_runtime.c), scheduler (fg_sched.h),
│   │                # and hand-written PS5 Oberon gfx1013 RDNA2 shaders (*.s)
│   ├── lfc/         # Low Framerate Compensation runtime for VRR displays
│   ├── vt/          # Daemon bridge, Web UI server, config, camera/FOV, fg_keep, media tile
│   └── tests/       # Host unit & fault-injection test suite
├── tools/           # Offline Python analyzers for traces, captures, and session logs
├── ui/              # Zero-dependency GTA VI Twilight Neon Web UI (index.html)
├── Dockerfile       # Reproducible PS5 SDK + LLVM 18 build environment
├── build.sh         # One-command Docker build script
├── build-local.sh   # Build with a locally installed LLVM 18 + ps5-payload-sdk
├── test.sh          # Builds and runs every host test
└── LICENSE          # GNU General Public License v3.0
```

---

## License

**GNU General Public License v3.0 ([LICENSE](LICENSE)).**
All source code, shaders, and UI are included in this repository. You are free to use, study, modify, and redistribute forks under the terms of GPL-3.0.

---

## Credits & Acknowledgments

**ViceLua Tuner** builds on the incredible open-source work of the PS5 homebrew community — especially **[HSgod](https://github.com/HSgod/ViceTuner)**, creator of **ViceTuner**, without whom this project would not exist.

* **[HSgod](https://github.com/HSgod/ViceTuner)** — ViceTuner foundation and architecture.
* **[john-tornblom & ps5-payload-dev](https://github.com/ps5-payload-dev/sdk)** — `ps5-payload-sdk`, `elfldr`, and FW 14.xx CRT support.
* **[armanate](https://github.com/armanate/rdr2-60fps-runtime-patcher)** — runtime payload architecture, process/context verification, and DMAP page-table write logic.
* **[OverkillLabs3](https://github.com/OverkillLabs3)** — PS5 Pro heap expansion, even render-resolution rounding (`compute_resolution`), resolution tests, and `fwGraphicsSettings` / `fwAdvancedGraphicsSettings` mapping.
* **[joshdurum](https://github.com/joshdurum)** — 60 Hz FrameGen VSync pacing, self-correcting VBlank phase-nudge, and photometric anti-ghosting guards.
* **[AndrewsK30](https://github.com/AndrewsK30)** — FrameGen buffer preservation across `sceVideoOutRegisterBuffers2` re-registrations and temporal motion validation.
* **[S01anum](https://github.com/S01anum)** — VRR LFC (`lfc=1`) implementation and scheduler tests.
* **[Andrea17982](https://github.com/Andrea17982)** — Anti-Downgrade config persistence, Docker `build.sh`, and `.rodata`-based Sky & Side Darkening Fix.
* **[CaiMiao](https://github.com/CaiMiao)** — daemon `PID_PATH` in `/system_tmp`.
* **Arctco, Sword, and VibePorter** (`ps5-mvfg`, [ps5-fgng](https://github.com/Swordpdf/ps5-fgng), `ViceFX`, GPL-3.0-or-later) — UI-layer discovery and masking architecture.
* **James St-Pierre** (`ps5-fgng`, `PPSA01547` `01.003.001` profile, GPL-3.0-or-later) — upscaler object, camera director, and device-reset addresses.
* **[TheaCriminal](https://github.com/TheaCriminal)** — additional `fwTimer` / region offsets.
* **[Eizovoid](https://github.com/Eizovoid/gta-vi-ps5-patches)** — root-cause lead for `CE-108255-1` close-game error.
* **[illusionyy](https://github.com/illusionyy/ps-patch-system)** — original HDMI 120 Hz output negotiation method.
* **bsk193 & Lilpez** (with Sword & HSgod) — internal render resolution scaling method and presets.
* **ZiZc3 & VI-Patch contributors** — basis of `src/core/skip_intro.h`.
