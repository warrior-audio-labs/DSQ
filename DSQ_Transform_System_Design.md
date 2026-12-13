# DSQ Transform System — Design Spec Amendment

Owner co-designed 2026-12-12, inspired by the *concept* of Ableton
Live 12's Clip View Transform/Generate panels, researched from
Ableton's published manual descriptions. This is an original
implementation in Warrior Audio Labs' own code, names and structure
for a live Rack sequencer: no Ableton code, text, artwork, presets or
branding are used anywhere. Transformation names are generic musical
terms. (General information only, not legal advice; the module is
non-commercial suite software.)

## Concept

DSQ already generates stored drum patterns over up to 64 steps
(four bars of sixteenths) with Length, Density, Probability,
Development, Pattern Shift, Lock and Mutate. This amendment adds the
Transform side of the Generate/Transform pairing:

- **Generate** (existing behaviour, unchanged): parameters create and
  evolve the stored pattern.
- **Transform** (new): a selected algorithm is applied on demand to
  the whole current stored pattern and **commits into it**
  (owner decision, option C). Generation and mutation then continue
  from the transformed pattern. A full regeneration, Pattern Shift
  boundary, or Length change overwrites transforms with freshly
  generated material.

Transform scope is the whole current pattern (all steps within the
Length setting). Applying while playing takes effect immediately:
steps ahead in the current cycle play new values, steps already
played keep theirs until the pattern comes round again.

**Auto-Apply switch** (owner amendment 2026-12-12, added specifically
so the same loop does not repeat unchanged): when On, the selected
transform commits automatically at every pattern-cycle boundary
(with undo snapshot refreshed each time, so one-level undo returns
to the pattern before the last auto-application), using the current
Amount and secondaries — Shuffle-based transforms such as Recombine
therefore produce a genuinely different pattern every cycle while
keeping the pattern's character. Auto-Apply is blocked by Lock like
manual Apply, defaults to Off (existing patches unchanged), and a
Pattern Shift regeneration at the same boundary happens first, with
the auto-applied transform then committing into the fresh pattern.

## Controls (new — IDs appended at enum ends, old patches unaffected)

Panel grows by one band (owner-approved; Session Mod tall-panel
precedent). The Transform band sits between the generation/chance
rows and the mute rows. New controls, in panel/tab order:

1. **Transform selector** — snap knob, spoken names:
   Recombine, Chop, Connect, Span, Time Warp, Quantize, Ornament.
   Default: Recombine.
2. **Amount** — 0–100% knob, default 100%. Blends the original
   pattern with the transformed result on Apply (proportion of steps
   affected / effect strength, per transform definition below).
3. **Auto-Apply switch** — panel switch, default Off. When On, the
   selected transform commits at every pattern-cycle boundary
   (Lock still blocks it; see Concept).
4. **Apply transformation** — panel button.
5. **Focused secondary controls ×3** — names and option labels update
   to the selected transform (suite focused-editor pattern). Each
   transform remembers its own secondary settings; settings persist
   in patch JSON. Undo snapshots hold the pattern only, never the
   transform settings.
6. **Transform trigger input** (new jack in the inputs row) — gate or
   pulse applies the currently selected transform with current
   Amount and secondaries, hands-free from patch (for example from
   the module's own End-of-Pattern output or a Session Mod gate).

Safety rules (owner decisions):

- **Lock blocks Apply** (button and trigger ignored while locked).
- Every Apply first saves the existing **one-level undo snapshot**
  of the pre-transform pattern; the snapshot mechanism is otherwise
  unchanged.
- Old patches load with defaults (Recombine, 100%) and behave
  exactly as before if never applied.

## Transformations — shared definitions

### Recombine
Permutes one property among steps within each drum track.
Secondaries: **Dimension** (Rhythm = gate positions, Velocity,
Gate Length, **Track** = hits moved between drum voices), **Mode**
(Shuffle, Mirror = reverse order, Rotate — one at a time),
**Rotation Steps** knob (active for Rotate). Amount = proportion
of values participating.

### Chop
Each sounding step bursts into repeats within its own step:
**Parts** (2, 3 or 4 repeats), **Gap** pattern (which repeats are
silenced, e.g. none / every 2nd / every 3rd), **Variation**
(random timing deviation per repeat). Repeats retrigger the drum
gate (or MSQ note) and commit per step.

### Connect
Fills resting steps between sounding steps with ghost hits at low
velocity. Secondaries: **Density** (percentage of gap steps filled),
**Spread** (maximum velocity deviation for fills, builder-tuned),
**Tie chance** (probability a fill is held into the next step).

### Span
Sets every step's gate length toward one articulation.
Secondary: **Articulation** (Legato = held through to next step,
Tenuto = full-step gate retriggered, Staccato = short fixed gates).
Amount blends current lengths toward the articulation target.

### Time Warp
Commits per-step timing offsets following a curve within the bar,
resetting each cycle. Secondary: **Curve** (Accelerando,
Ritardando, S-Curve, U-Curve), scaled by Amount. Negative offsets
clamp at the step edge under an external clock.

### Quantize
Tightens accumulated timing deviations (swing, nudge, warp offsets,
chop variation) toward a grid. Secondary: **Grid** (Quarter,
Eighth, Sixteenth, Sixteenth Triplet). Amount = percentage pulled
to the nearest grid point; 100% fully removes deviations on-grid.

### Ornament (DSQ only)
Adds flam/grace hits before sounding steps. Secondaries: **Type**
(Flam = one grace hit, Grace = a burst), **Position** (how far
before the step, % of step), **Ornament Velocity** (% of main hit).
Amount sets coverage/strength. Plays as quieter hits immediately
before the main step hit.

## MSQ-specific transforms (summary; full spec in the MSQ project)

Glissando (per-step pitch glide time) and Arpeggio (Ultra Tropic
shapes, steps-per-note subdivision, scale-degree range, committed
into the stored melody pattern) exist in MSQ only. Recombine
dimensions in MSQ are Pitch, Rhythm, Velocity, Gate Length.

## Panel and audit requirements (owner reminder, non-negotiable)

The previous panel audit of these modules found creation order
disagreeing with panel position, overlapping controls, dead space,
and panel artwork that did not match the module. This change must
avoid that class of incident by construction:

- Creation order equals panel order band by band (RackAccess sorts
  by panel position, Rack natively by creation — both must agree).
- Scripted bounds/duplicate-position check over every widget before
  packaging; no overlaps, nothing off-panel.
- SVG regenerated from final coordinates and verified label by label
  against the actual controls (names in artwork match spoken names).
- Every shifted existing row (mutes, inputs, outputs) updated in
  widget code, SVG and creation order in the same pass — no stale
  positions (the Session Mod shifted-row bug is the cautionary tale).
- The grown panel keeps standard width; height grows by one band
  with screws repositioned at the new corners.

## Persistence

- New transform settings (selector, Amount, per-transform secondaries)
  saved in patch JSON under additive keys; older patches load with
  documented defaults.
- Transformed pattern is the stored pattern itself — no separate
  format. Undo snapshot behaviour unchanged.
- New ParamIds/InputIds **appended at enum ends only**.

## Acceptance (by ear, RackAccess)

1. Apply each transform at 100% and at low Amount; hear the
   whole-pattern effect and the blend difference.
2. Undo once after an Apply restores the pre-transform pattern.
3. Lock On: Apply button and trigger do nothing. Unlock: they work.
4. Trigger input fired from End-of-Pattern applies each cycle.
5. Regenerate/Pattern Shift overwrites transforms with fresh material.
6. Mid-cycle Apply: remaining steps change, played steps do not.
7. Recombine Track dimension audibly moves hits between drums;
   Chop bursts retrigger hits; Ornament flams sit before main hits.
8. Auto-Apply On with Recombine/Shuffle: every cycle differs
   audibly while rhythm/character persists; Lock blocks it.
9. Full tab walk of the grown panel in band order with specific
   spoken names, focused secondaries renaming per selected transform.
