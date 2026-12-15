# DSQ Amendment — Live Hit Density Knob (PENDING BUILD)

Status: **requested by owner 2026-12-15, designed here, NOT
built.** Pending build queue. Build only on owner go-ahead,
through the full completion cycle for DSQ.

## Request
A global knob to increase or decrease the number of drum
hits in the pattern (owner: "Prefer the knob for DSQ, it's
exactly what I'm looking for" — live knob semantics chosen
over a destructive transform).

## Existing controls (for contrast, measured in code)
- `Density` (0–100%): generation/mutation-time probability
  only (pattern fill in Random mode, mutate redraws). Does
  not change the already-stored pattern when turned.
- `Chance` (0–100%): live per-hit random playback gate
  (`fire = gate && probability && chance` with fresh rolls
  each step). Reduces hits heard randomly per bar; pattern
  unchanged and thinning is not repeatable bar-to-bar.

## Amendment design (frozen for the future build)

- **New appended parameter `Hit Density`** (appended at the
  ParamId enum end so existing patches never remap), range
  **0–200%**, default **100%**, spoken as percent. Panel:
  appended widget in the existing Density/Chance control
  group, existing positions unmoved.
- **Behaviour (live, non-destructive, deterministic):**
  - At 100%: stored pattern plays exactly as today.
  - Below 100%: each stored hit carries a stable seeded
    threshold hash(track, step, patternSeed) in [0,1); the
    hit fires only while `threshold < density/100`. The same
    subset drops every bar at a given knob value; raising
    the knob restores hits exactly. Pattern data is never
    rewritten by this knob.
  - Above 100%: ghost hits are added on empty steps while
    `hash2(track, step, patternSeed) < (density−100)/100`,
    at half velocity (owner confirmed 2026-12-15: ×0.5,
    spoken/documented), so the knob truly increases hit count as
    well as decreasing it. Ghost hits obey track mute/solo
    and the existing Chance roll.
  - `patternSeed` updates only when the pattern is
    regenerated/mutated/committed by existing actions, so
    thinning subsets stay stable across bars and knob rides.
- **Interaction:** composes with existing Density (generation),
  Chance (live random roll), per-step probability, fills,
  development/evolve, transforms, and A/B patterns (hash
  includes A/B side so thinned subsets can differ per side —
  builder freeze). Track mute/solo still gate everything.
- **Persistence:** new JSON key (`hitDensity`) optional on
  load (absent = 100%); param value itself persists in patch
  params as usual. No other stored fields change.
- **Accessibility:** one named knob "Hit Density" speaking
  percent; no new menus/switches. Tab order: appended in the
  generation/playback control group per builder freeze at
  build time (panel audit must show contiguous grouping).

## Verification preview (future build checklist)
- [ ] 100%: playback identical to current build (replica trace).
- [ ] Below 100%: same hits dropped every bar at fixed knob;
      raising knob restores exactly those hits; pattern JSON
      unchanged by knob rides.
- [ ] Above 100%: ghost hits only on empty steps, reduced
      velocity, stable per patternSeed; mute/solo/Chance apply.
- [ ] Regenerate/mutate: subsets re-seed; old patches load at
      100% with identical playback.
- [ ] Panel audit + Rack Scanner clean; full completion
      sweeps before packaging.
