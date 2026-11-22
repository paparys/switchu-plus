# Changelog

All notable changes to **SwitchU Plus** (the `paparys/switchu-plus` fork of
[SwitchU](https://github.com/PoloNX/SwitchU)). Newest first.

> **Orientation warning:** SwitchU Plus is tuned for the **Flip-Grip portrait**
> layout (console rotated 90°). Portrait is the only orientation that is tested
> and supported. **Landscape and every other orientation may look broken** —
> rails, chrome, overlays and tiles can be misaligned, overlapping or clipped.
> Do not report landscape cosmetics as bugs without expecting them to stay.

## 1.4.2-plus.1 — 2026-11-22

The fork is renamed to **SwitchU Plus** and rebased on upstream SwitchU v1.4.2.
Release asset: `SwitchU-sd.zip` (SD-root layout: `atmosphere/`, `switch/`,
`optional/`, `nsp/`).

### Added

- **Gradient icon borders.** Tile borders, focus rings and the selection cursor
  now draw the animated two-colour highlight as a real gradient ribbon instead
  of a flat accent, so the gradient highlight setting is visible on every
  surface, not just the cursor.
- **In-app fork notice.** Settings → About now shows the build name
  (`SwitchU Plus`), the fork repository and the orientation warning.
- **This changelog.**

### Changed

- **Portrait-first positioning.** The build is presented as a portrait
  (Flip-Grip) fork. Landscape still boots, but it is explicitly unsupported and
  may look broken.
- **Version** is now `1.4.2-plus.1` everywhere the menu reports it (Settings →
  About, theme-shop and manager user agents).

### Fixed

- **Portrait HOME and Settings after the v1.4.2 merge.** The Settings rail uses
  fixed 44 px slots with 10 px gaps and scrolls horizontally instead of
  shrinking to unreadable chips, with chevrons cueing overflow; every one of the
  19 tabs has a distinct glyph; the shortcut strip is centred in its band; and
  the settings canvas re-lays out HOME, overlays and rail geometry when the
  orientation changes.
- **HOME music plays again** after the merge, and no SDL_mixer call runs on a
  worker thread.
- **Navigation and launch sounds vary in pitch** again (pre-rendered pitch
  variants instead of runtime resampling), with the low-pass smoothing the
  variation out.
- **A launches games immediately** from HOME and from an open folder; the
  per-applet portal controls are back to stock behaviour.
- **Wallpaper blur persists.** Applying a theme re-applies the blur setting
  again, and the blur/saturation/tint/sharpness/vibrance/noise arguments are no
  longer passed in the wrong order.
- **Blur sliders stay in lockstep.** The wallpaper and hero blur sliders drive
  one shared `heroBackdropBlur` value, so they can no longer disagree.
- **Gradient rings have smooth corners.** Ring tessellation is corner-aware
  (each corner gets a point budget from its own curvature, edges are subdivided
  by length) instead of uniform arc-length sampling, which left small corners
  with only a few chords and made a settled ring look faceted.

### Performance

- **Fast scrolling is much cheaper.** While the carousel is fast, every visible
  tile — including the focused one — drops to artwork over one flat quad with
  square texture quads and a flat border; the page-slide pass now does the same
  for the incoming page instead of only the outgoing one. Full detail returns on
  the first slow frame, so captions, glass and gradient borders are unchanged at
  rest.
- **Gradient rings cost half the vertices**, and the focused tile's gradient
  border is skipped entirely while the row is moving.

## 1.4.0-fork.1

First fork release, based on upstream SwitchU v1.4.0: All Apps screen, game
search, playtime tracking, four HOME layouts, local wallpapers, the Style
settings tab, Frame-Tap-aware memory handling and a Windows build recipe.
