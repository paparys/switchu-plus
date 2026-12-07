# Changelog

All notable changes to **SwitchU Plus** (the `paparys/switchu-plus` fork of
[SwitchU](https://github.com/PoloNX/SwitchU)). Newest first.

> **Orientation warning:** SwitchU Plus builds for **landscape mode**. Portrait
> (Flip-Grip) and every other orientation are **experimental** and may look
> broken — rails, chrome, overlays and tiles can be misaligned, overlapping or
> clipped. Treat every non-landscape orientation as experimental.

## 1.4.2-plus.3 — 2026-12-07

### Added

- **Fan HOME layout.** A center-stage row: the focused game sits large and
  upright in the middle, two neighbours either side step down into a shallow
  arc and tilt outwards, and the next pair dissolves at the edges. **Minus** or
  **Change View** cycles to it with the other HOME layouts.
- **Fan supports both card shapes.** Fan follows the normal single-row poster
  preference, so existing **Show Poster artwork in single-row view** settings
  now apply to the whole fan as 2:3 cards, with square icons filling in for
  titles that have no poster yet. A separate **Force poster cards in Fan
  layout** toggle also forces posters when single-row poster artwork is off;
  turn both poster options off for the square reference composition.
- **Folders and widgets join the arc.** Side-position folders and widgets now
  take the same rigid fan turn as games: their chrome, folder names, peeks,
  widget readouts and loading spinners rotate with the card instead of sitting
  upright inside it. Game tiles that are still loading also keep the turn.
- **Launch Animations settings.** A new **Launch Animations** tab chooses the
  cold-launch hand-off: **Zoom** pushes the tile toward you, **Fade** dissolves
  it in place, **Slide** brings it to the centre, and **Pulse** breathes with
  soft rings before the screen goes black. **Animation speed** (50–150%),
  **Motion amount** (0–100%) and **Fade to black** (80–800 ms) tune the feel.
  Resuming a suspended game keeps its short black fade; the selected
  transition plays on a cold launch.
- **Nine animated background styles.** **Settings → Backgrounds** gains a
  style picker for **Sweep**, **Hoops**, **Dots**, **Curves**, **Lines**,
  **Splotches**, **Spiral**, **PS3** and **Mesh**. PS3 is a silk-sheet homage
  to the PS3 XMB, and Mesh is a soft multi-point field; both start with a
  matching palette while the colours are still stock and never replace custom
  colours. The animation keeps moving while the carousel scrolls instead of
  freezing with the shape highlights.
- **Gradient colour and pattern controls.** Choose **1–5 gradient colors**, a
  separate **Main background color** with **Main color strength**, and tune
  each style independently with **Pattern speed**, **Pattern strength**,
  **Pattern scale**, **Pattern detail**, **Pattern closeness** and **Pattern
  variation**. The selected style keeps its own tuning, so switching styles
  preserves the look built for each one. Off keeps the theme's static
  gradient.
- **Adjustable floating specks.** The background light motes gain **Speck
  density**, **Speck drift speed**, a **Speck size** slider (25–200%), a
  **Speck direction** selector (**Up**, **Down**, **Left**, **Right** or
  **Random**), plus **Random speck size** and **Random speck glow** toggles.
  Random gives every mote its own sideways-or-diagonal heading, re-rolls
  between passes, and never sends one straight up or down. The global size
  scales the existing random sizes instead of flattening their variation, and
  the specks work with both animated and static backgrounds.
- **YouTube Music and Discord.** Sidebar shortcuts open a YouTube Music browser
  backed by the bundled Switube sysmodule. It opens on the online Discover feed,
  searches YouTube Music for songs, opens recommendation shelves and plays any
  track; **Y** switches to the saved Downloads library. The sysmodule exposes
  online browse commands while keeping the Switube app for offline downloads,
  and playback continues in the background. The same update adds CardsNX's
  SwitchCord-derived Discord panel (QR sign-in, DMs, servers, channels, message
  history and replies), with the account kept on the console for the next boot.

### Changed

- **Colour pickers expanded.** The shared accent palette now offers **32
  colours** (up from 9) across the accent, gradient, opacity and highlight
  pickers, and **folder colours** now offer **32** (up from 8). The original
  entries keep their indexes, so existing saved settings, themes and folders
  keep their colours. New colours are appended, and new folders still start
  with the original eight until an extended colour is chosen.
- **Manager update feed moved to this fork.** Manager now checks
  `paparys/switchu-plus`, and a Manager update installs the bundled Switube
  app, overlay, sysmodule and boot flag along with SwitchU. The Manager shipped
  with plus.2 still checks upstream `PoloNX/SwitchU`, so upgrading from plus.2
  to plus.3 must be done manually once; Manager builds from plus.3 onward use
  the fork feed.

### Credits

- **Upstream SwitchU:** created by [PoloNX](https://github.com/PoloNX); this
  fork preserves the upstream project, design and GPL licensing. Thanks also to
  [Xortroll](https://github.com/Xortroll) for uLaunch inspiration, and to
  [bshurikan](https://github.com/bshurikan),
  [TomasUribe](https://github.com/TomasUribe) and
  [Jul879n](https://github.com/Jul879n) for upstream contributions.
- **YouTube Music:** builds on [Switube](https://github.com/dl3g0/Switube) by
  **dl3g0** and the CardsNX media client. Switube's own notices also credit
  **Switify** by **DomazinUS** for the overlay UI design and **BitChord** for
  the search, filter and browse reference, plus Borealis, libultrahand and its
  other bundled components.
- **Discord:** adapted from [SwitchCord](https://github.com/vbe0201/switchcord)
  by **vbe0201** and contributors, incorporating the HomeNX Discord panel from
  [CardsNX](https://github.com/ad3333m/CardsNX) by **ad3333m**.
- **CardsNX and Cyan:** **ad3333m** created the box-art card HOME design that
  inspired the bottom game card, the HomeNX Discord panel and the media-player
  reference used here. CardsNX credits **Cyan** for the lock screen, Discord
  token sign-in, the music player and RAM fixes; the Discord sign-in and
  YouTube Music player reference derive from that work.
- **Supporting libraries:** **yyjson** by Yao Yuan and contributors (MIT),
  **QR Code generator** by Project Nayuki (MIT), **Mbed TLS**, **curl** and
  **zlib**. Full notices ship in `THIRD_PARTY_NOTICES.md` and in the SD package.
- **Atmosphère:** the custom firmware and its haze MTP implementation. The
  optional USB MTP sysmodule vendors haze under GPLv2 and ships separately in
  `optional/switchu-mtp/`; SwitchU itself does not bundle the rest of
  Atmosphère.
- **This fork:** maintained by **paparys**, with thanks to everyone who
  contributed themes, translations, artwork and bug reports.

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
