# DSQ

This is DSQ, a plugin for VCV rack. A generative drum sequencer with a simple name. I wanted a generative drum sequencer that would give me interesting drum patterns over a four-bar range. It took me a while to get the design of this one nailed down, but this DSQ is the final result of that design. It is vibe coded with AI, open code specifically. I am not a software developer and I do not claim to be. If you are a user, feel free to enjoy the plugin and if you are a developer and feel that you can improve the project meaningfully, then feel free to submit your contributions for review.

A RackAccess-friendly generative drum sequencer for VCV Rack. DSQ generates
stored drum patterns of up to 64 steps (four bars of sixteenths) with length,
density, chance, fills, development, pattern shift, lock, mutate, and a
transform system: seven pattern transformations (Recombine, Chop, Connect,
Span, Time Warp, Quantize, Ornament) that commit into the stored pattern on
demand, by trigger pulse, or automatically every cycle — with one-level undo.

## Using DSQ with VoiceOver and RackAccess

Tab order follows the panel groups. Generation controls: **Clock Source**
(Internal/External), **BPM** (30–300), **Run**, **Reset**, **Length**
(1–64 steps), **Density** (percent), **Swing** (percent), **Generate
Pattern**, **Mutate Pattern**, **Clear Pattern**, **Pattern Lock**,
**Pattern Shift** with **Pattern Shift Bars** (1–64 bars), **Rhythm Mode**
(Euclidean / Random / Turing), **Fills**, **Chance** (percent),
**Development** (Off, Evolve Every Bar, Evolve Every 4 Bars, Build, Fill Every
4th Bar), and **A/B Chance** (percent).

**Transform band** (between the generation rows and the mute rows):

- **Transform** selector — Recombine, Chop, Connect, Span, Time Warp,
  Quantize, Ornament, spoken by name.
- **Transform Amount** — 0–100%, spoken percent; blends the original pattern
  with the transformed result.
- **Transform Auto-Apply** — when On, the selected transform commits
  automatically at every pattern-cycle boundary (blocked by Pattern Lock).
- **Apply transformation** button — applies now, committing into the stored
  pattern with a one-level undo snapshot first.
- **Transform option 1–3** — focused secondary controls whose names and
  spoken options follow the selected transform (for example Recombine’s
  Dimension/Mode/Rotation, Chop’s Parts/Gap/Variation, Connect’s Density/
  Spread/Tie chance). Each transform remembers its own settings.

Transforms, briefly: **Recombine** permutes rhythm, velocity, gate length, or
hits between tracks (Shuffle, Mirror, or Rotate). **Chop** bursts each hit
into 2–4 repeats with optional silenced repeats. **Connect** fills gaps
between hits with quiet ghost hits. **Span** sets gate articulation (Legato,
Tenuto, Staccato). **Time Warp** commits per-step timing curves within the
bar. **Quantize** pulls timing deviations toward a grid (quarter to sixteenth
triplet). **Ornament** (DSQ only) adds flam/grace hits before main hits.
Applying while playing takes effect immediately for steps still to come.

**Tracks:** per-track Mute and Solo switches for the drum tracks, with
**Track N Trigger** outputs per track plus an **End of Cycle** output.
Inputs: **Clock**, **Reset**, **Run**, **Density CV**, and
**Transform trigger** (gate or pulse applies the selected transform
hands-free, for example patched from DSQ’s own End of Cycle output).

Old patches load with transform defaults (Recombine, 100%, Auto-Apply Off)
and behave exactly as before if a transform is never applied.

## Controls reference

| Control | Range | Default | Spoken value |
|---|---|---|---|
| BPM | 30–300 | 120 | BPM number |
| Length | 1–64 steps | 16 | steps |
| Density / Swing / Chance / A/B Chance | 0–100% | 55 / 0 / 100 / 0% | percent |
| Rhythm Mode | Euclidean / Random / Turing | Euclidean | label |
| Development | Off … Fill Every 4th Bar | Off | label |
| Transform | 7 transforms | Recombine | transform name |
| Transform Amount | 0–100% | 100% | percent |
| Pattern Shift Bars | 1–64 bars | 4 bars | bars |

## Ports

| Port | Type | Notes |
|---|---|---|
| Clock / Reset / Run inputs | CV in | transport |
| Density CV input | CV in | generation density modulation |
| Transform Trigger input | CV in | applies the selected transform |
| Track 1–N Trigger outputs | CV out | one per drum track |
| End of Cycle output | CV out | pulse at each pattern cycle boundary |

## Building from source

Requirements: [VCV Rack](https://vcvrack.com/) 2.x and the
[Rack SDK](https://vcvrack.com/downloads/) for your platform, plus GNU Make and a
C++11 compiler. This plugin has no extra dependencies.

```
export RACK_DIR=/path/to/Rack-SDK
make            # build plugin.dylib / plugin.dll / plugin.so
make dist       # create dist/DSQ-<version>-<os>-<cpu>.vcvplugin
make install    # build and install into your Rack user plugins folder
```

On Windows, build inside MSYS2 (mingw64 shell) with the Windows Rack SDK.
GitHub Actions builds all four packages (macOS x64 and ARM64, Windows x64,
Linux x64) on every push; pushing a tag such as `v2.0.0` publishes them as a
GitHub Release (the tag must match the version in `plugin.json`).

Design documentation lives in `DSQ_Transform_System_Design.md`.

## Installation

Manual install: unzip the `.vcvplugin` package into Rack’s user plugins folder
(`Documents/Rack2/plugins-mac-arm64/` on macOS ARM64, `plugins-win-x64/` on
Windows, `plugins-lin-x64/` on Linux), then restart Rack. Or use `make install`
when building from source.

## Licence

DSQ is free software under the **GNU General Public License v3.0 or later**
(see the `LICENSE` file). Original implementation; no third-party code or
content is included.
