# Changelog

All notable changes to **SwitchU Plus** (the `paparys/switchu-plus` fork of
[SwitchU](https://github.com/PoloNX/SwitchU)). Newest first.

> **Orientation warning:** SwitchU Plus builds for **landscape mode**. Portrait
> (Flip-Grip) and every other orientation are **experimental** and may look
> broken — rails, chrome, overlays and tiles can be misaligned, overlapping or
> clipped. Treat every non-landscape orientation as experimental.

## 1.4.2-plus.2 — 2026-12-04

Release asset: `SwitchU-sd.zip` (SD-root layout: `atmosphere/`, `switch/`,
`optional/`, `nsp/`).

### Added

- **Bottom game card.** The focused game’s cover, play time, version and a Play
  button now sit in a card under the cover row, with a “...” shortcut to the
  per-game options. It replaces the title capsule and the per-tile play-time
  badge while enabled, and can be turned off in **Settings → Style → Home
  card**. The card design is inspired by
  [CardsNX](https://github.com/ad3333m/CardsNX) by
  [ad3333m](https://github.com/ad3333m).
- **Ten HOME layouts.** Deck, Cover, Metro, Grid, Flow (poster coverflow) and
  List join Carousel, Shelf, Showcase and Poster Wall. **Minus** or **Change
  View** cycles them; All Apps remains in the sidebar.
- **Refresh Rate target** in Display settings: Auto, 60, 70, 72, 75, 90, 100 or
  120 Hz. The frame pacer follows the display vsync when set to Auto and the
  measured period otherwise.

### Changed

- **The card adopts the shortcut bar’s moving gradient**, using the same stops,
  opacity-tint mix and animation phase as the continuous shortcut plate.
- **Navigation repeat timing is frame-rate independent**, so held-direction
  repeat feels the same at 60 Hz and on a 120 Hz output.
- **Minus** now cycles the HOME layouts instead of opening All Apps.

### Fixed

- **Carousel covers no longer overlap the bottom card** in any single-row
  preset: the row’s shared centreline/shelf is lifted, the focus pop is
  suppressed while the card is on, and tile shadows keep clearance.
- **The card stays put when focus moves to the shortcut strip, profile, clock
  or battery**, instead of disappearing with the game row’s focus.
- **The card no longer hitches the carousel.** During motion it only follows the
  cover pointer; title, play time, version and accessibility strings rebuild
  once the row settles, and ellipsized text is cached.

### Credits

- Bottom game card design inspired by **CardsNX** by **ad3333m**
  ([github.com/ad3333m/CardsNX](https://github.com/ad3333m/CardsNX)).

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

- **Landscape-first positioning.** The build targets landscape mode. Portrait
  (Flip-Grip) still boots and keeps its own layout, but it is experimental and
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
