# Starlight visualisation

- Write original C++17 code for Kodi 21.3 and GLES 2.0 or newer.
- Read only official Kodi headers and docs for the add-on API.
- Do not read other visualisation add-ons, Arctic Fuse, Starlight AF3, TMDb Helper, or jurialmunkey modules.
- Use only Living Room `192.168.0.31` for device tests. Never access Basement `192.168.0.32`.

## Source

- `src/Spectrum.cpp`: bounded PCM windows, channel power, logarithmic bands, RMS envelope, bass and transient onsets, held-note detectors.
- `src/Solar.cpp`: deterministic fixed event pool, display envelopes, angular smoothing, plasma ribbons, sparks, colour settings.
- `src/Solar.h`: shared event, mesh, feature and settings contracts.
- `resources/shaders/`: production GLES 2.0 corona, filament, plasma and shared heat-ramp sources.
- `src/Shaders.h.in`: CMake embeds the production GLSL. Shader edits trigger CMake regeneration.
- `resources/settings.xml`: Kodi 21 settings. `intensity` defaults to Calm (`0`); Lively (`1`) increases event reach and spark density.
- `resources/language/resource.language.en_gb/strings.po`: settings labels and help.
- `src/Starlight.cpp`: Kodi instance, settings callbacks, three GLES batches, state restoration.
- `addon.xml`: package metadata; CMake installs this file unchanged.
- `cmake/coreelec-arm.cmake`: CoreELEC toolchain file; set `CE_TOOLCHAIN` for another build tree.
- `tools/stage_armv7.sh`: builds the ARM module and stages the installable add-on into an `armv7` checkout.
- `resources/icon.png`: approved icon from the clean-room Starlight skin.
- `.githooks/publish_check.py`: verbatim shared validator from `kodi.addons/tools/publish_check.py`.
- `.githooks/pre-push`: shared Starlight hook. Enable with `git config core.hooksPath .githooks`.
- Follow `kodi.addons/VERSIONING.md` for future releases. Change the version and news together.
- License: GPL-2.0-or-later (`LICENSE.txt`), as required by the GPL Kodi dev-kit.

## Geometry and cost

- Skin control: `(600,22,720,720)` in the 1920×1080 layout.
- Centre: `(960,382)`. Cover diameter: 320 px. Corona inner radius: 180 px.
- Draw a full corona annulus, one ribbon batch, and one sprite batch. Use at most three draws per frame.
- Match F3 corona reach: 16–107 px before turbulence. Clip event glow before radius 340 px.
- Preserve the round 2 broad plasma body, tapered arch, filament texture and compact transparent borders.
- Bass onsets trigger eruptions or flares with dense sparks. Strong hits choose eruptions with 90% probability.
- Mid/high transients trigger surges and small spark sprays.
- Held mid/high tones trigger one sustained arc after 0.4 seconds of low spectral flux.
- Held pads and bass drones trigger low prominences after 0.65 seconds.
- Arcs follow note energy and hold until note release. Released arcs drain with coronal rain.
- Randomness changes event detail and eruption/flare selection. No event starts without a musical cause.
- Leave the centre transparent. Never clear the framebuffer.
- The skin owns the cover, halo, paused ring, and `Player.Visualiser.Disabled` setting.
- Kodi supplies interleaved float PCM and the control viewport.
- Analyse 1024 frames per window. One complex FFT carries a channel pair; combine channel power after the split to avoid stereo phase cancellation.
- Precompute FFT twiddles, window coefficients, frequency bands, noise and turbulence textures, annulus vertices, and index buffers.
- Allocate GLES programs, buffers and textures during instance creation. Keep allocations outside audio and frame callbacks.
- Bound the event pool at 24 slots, ribbons at 288 blocks (9,792 vertices), and sprites at 1,152 quads (4,608 vertices).
- Reserve about 0.35 MiB for CPU mesh state and 1.3 MiB for GPU buffers and textures. Upload only used vertices into a three-slot buffer ring.
- CPU display envelopes interpolate every frame. Request a redraw on every display frame while started.
- Keep shader coordinates and motion phases bounded for GLES mediump.
- Keep extra Kodi CPU below 15 percentage points over the same music screen with the visualiser disabled.
- Desktop timings do not establish CoreELEC CPU cost. Measure CPU and frame pacing during the separate box round.

## Theme contract

- Read `theme_accent` and `theme_accent2` as six hexadecimal `RRGGBB` digits through the dev-kit settings API at start.
- Default both colours to Event Horizon gold (`F5C27A`). Reject malformed values and preserve the last valid colour.
- Apply `SetSetting` callbacks through the same parser. Copy the settings under a mutex after each change.
- Use a white-hot core, primary accent body, secondary accent tips, and secondary accent ember fade.
- `script.starlight` writes both theme settings when the skin theme changes.
- Binding contract: `/home/user/task-scratch/starlight-design/contracts/theme-starlight.md`.
- Apply intensity changes to active geometry on the next frame.

## Host checks

Run from this repository:

```sh
python3 tests/run.py
```

The runner creates a temporary host CMake build. CTest checks audio failures, music detectors, event mapping, pool bounds, note lifetimes, deterministic seeds and colour settings.
Run the binary API check on the target architecture before Kodi opens a new module:

```sh
ssh root@192.168.0.31 python3 - \
  /storage/.kodi/addons/visualization.starlight/visualization.starlight.so < tests/binary_api.py
```

The API check calls exported functions without creating a Kodi instance.
Keep `ADDON_INSTANCE_VERSION_VISUALIZATION_USED` in the CMake compile definitions.
The dev-kit otherwise reports `0.0.0` for the active visualisation API.

For an enduring CTest report:

```sh
cmake -S . -B /tmp/starlight-visualization/host -DSTARLIGHT_BUILD_ADDON=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/starlight-visualization/host -j2
ctest --test-dir /tmp/starlight-visualization/host --output-on-failure
```

## CoreELEC ARM build and release

Use the existing CoreELEC toolchain. Do not rebuild Kodi or the firmware.
Keep all build output outside `/home/user/p3i`.
The toolchain uses a 32-bit hard-float ABI despite the `armv8a` prefix and the box's aarch64 kernel.
The source compiles for ARMv8-A AArch32 with NEON, tuned for Cortex-A73/A53. The module does not load on ARMv7-only CPUs.
Validate the resulting package on the target CoreELEC image. Generic ARMv7 distributions remain unverified.

`main` holds the source. The `armv7` branch holds the installable add-on (`addon.xml`, `LICENSE.txt`, `visualization.starlight.so`, `resources/`) that `kodi.addons` publishes.
The builder cannot compile C++, so every release stages a fresh binary on `armv7`:

```sh
git worktree add ../visualization.starlight-armv7 armv7
export PROJECT=Amlogic-ce DEVICE=Amlogic-ng ARCH=arm
tools/stage_armv7.sh ../visualization.starlight-armv7
cd ../visualization.starlight-armv7
python3 -m unittest discover -s tests
git commit -am "Release <version> from <source sha>"
```

Push `main` first, then `armv7`. Bump the version and news on `main`; the stage script copies `addon.xml` to `armv7`.

## Device verification

- Use only Living Room `192.168.0.31`.
- Record `musicplayer.visualisation`, `debug.showloginfo`, and `Player.Visualiser.Disabled` before changes.
- Copy the staged add-on folder into `/storage/.kodi/addons/`. Restart Kodi once for discovery.
- Enable `visualization.starlight` through `Addons.SetAddonEnabled`. Select the add-on through `Settings.SetSettingValue`.
- Play an existing Spotify or local queue. Never change Spotify account data.
- Open `visualisation`. Capture `/dev/fb0` through `/tmp/bisect/fbcap.sh`.
- Check several active frames, pause, resume, disabled visualiser, track changes, stop, and Home.
- Compare the 180 px inner radius, broad arcs, full corona and sparks with the R4 preview.
- Change both theme settings during playback. Check the core, body, tips and ember colours.
- Switch Calm and Lively during a held note. Check immediate reach and spark-density changes.
- Pause playback. Confirm the skin supplies the paused ring.
- Compare 30-second Kodi CPU samples with the visualiser enabled and disabled. Save the top output and computed CPU values.
- Restore the original visualisation unless the original value was empty or a skin-replaced default.
- Restore the skin toggle. Stop playback. Disable debug logs. Return to Starlight Home.
- Save evidence under `/tmp/starlight-visualization/` and report observed results separately from unverified assumptions.
