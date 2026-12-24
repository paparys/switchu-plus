<div align="center">
    <h1>SwitchU Plus</h1>
    <p>A Wii U-style custom HOME menu replacement for Nintendo Switch — landscape build</p>
</div>

<p align="center">
  <a rel="LICENSE" href="https://github.com/paparys/switchu-plus/blob/master/LICENSE">
    <img src="https://img.shields.io/static/v1?label=license&message=GPLV3&labelColor=111111&color=0057da&style=for-the-badge" alt="License">
  </a>
  <a rel="VERSION" href="https://github.com/paparys/switchu-plus/releases">
    <img src="https://img.shields.io/static/v1?label=version&message=1.4.2--plus.6&labelColor=111111&color=06f&style=for-the-badge" alt="Version">
  </a>
  <a rel="BUILD" href="https://github.com/paparys/switchu-plus/actions">
      <img src="https://img.shields.io/github/actions/workflow/status/paparys/switchu-plus/switch.yml?branch=master&labelColor=111111&color=06f&style=for-the-badge" alt="Build">
  </a>
</p>

---

SwitchU replaces the Nintendo Switch HOME menu with a Wii U-inspired interface.
It keeps your installed games and folders, adds a theme shop and a deep set of
HOME customization tools, and can be enabled or disabled at boot with the
included manager.

> **Fork notice:** This is an independently maintained fork of
> [SwitchU by PoloNX](https://github.com/PoloNX/SwitchU), published as
> **SwitchU Plus** in [`paparys/switchu-plus`](https://github.com/paparys/switchu-plus)
> and based on upstream v1.4.2. Fork work lives on the `master` branch and is
> released as `1.4.2-plus.6`. The original project, design and code remain
> credited to PoloNX and the upstream contributors. Fork-specific changes are
> maintained by [@paparys](https://github.com/paparys) under the same GPLv3
> license. This is not an official upstream release.

> **⚠ Orientation warning:** this build is for **landscape mode** — the console
> held normally, docked or undocked. Portrait (Flip-Grip) and every other
> orientation are **experimental** and may look broken: rails, chrome, overlays
> and tiles can be misaligned, overlapping or clipped.

> **Custom firmware required.** SwitchU runs as an Atmosphère HOME-menu
> override. Read the install steps before copying anything to your SD card, and
> back up your SD card first.

## Contents

- [Install](#install)
- [First boot](#first-boot)
- [Using SwitchU](#using-switchu)
- [Fork changes](#fork-changes)
- [Changelog](CHANGELOG.md)
- [Features](#features)
- [Settings reference](#settings-reference)
- [SwitchU Manager](#switchu-manager)
- [Optional MTP](#optional-mtp)
- [Data and backups](#data-and-backups)
- [Build from source](#build-from-source)
- [Troubleshooting](#troubleshooting)
- [Uninstall](#uninstall)
- [Credits](#credits)
- [License](#license)

## Screenshots

![](./screenshots/01-diddy-kong-racing.jpg)

<details>
  <summary><b>More screenshots</b></summary>

![](./screenshots/02-donkey-kong-country.jpg)
![](./screenshots/03-sleep-settings.jpg)
![](./screenshots/04-kirby-carousel.jpg)
![](./screenshots/05-kirby-logo.jpg)

</details>

## Install

### Requirements

- A Nintendo Switch that can boot [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere).
- A microSD card with enough free space for the menu assets.
- A way to read and write the SD card from your computer.
- Internet access only for Theme Shop browsing and Manager update checks.

### Fresh install

1. **Back up your SD card.** At minimum, keep a copy of the folders you are
   about to merge into.
2. Download `SwitchU-sd.zip` from the
   [latest release](https://github.com/paparys/switchu-plus/releases/latest).
3. Extract the archive. A normal release contains:
   ```text
   atmosphere/
   switch/
   optional/        (only when the release includes optional components)
   ```
4. Copy the **contents** of `atmosphere/` and `switch/` to the **root** of your
   SD card. Merge them with the folders already there; do not create an extra
   `SwitchU/` wrapper folder.
5. If you want the optional USB MTP feature, also copy
   `optional/switchu-mtp/atmosphere/` to the SD root. Otherwise leave
   `optional/` alone. See [Optional MTP](#optional-mtp).
6. Eject the SD card safely, put it back in the console, and boot Atmosphère.
7. SwitchU should now appear instead of the stock HOME menu.

The important installed paths are:

| SD path | What it is |
|---|---|
| `atmosphere/contents/0100000000001000/exefs.nsp` | The SwitchU boot sysmodule that overrides the HOME menu. |
| `switch/SwitchU/` | Menu payload, fonts, sounds, themes, icons and translations. |
| `switch/SwitchU-Manager/SwitchU-Manager.nro` | Manager app, launched from hbmenu. |
| `optional/switchu-mtp/` | Optional MTP sysmodule; not installed by default. |

> **Do not copy the `sd_out` folder itself.** `sd_out` is an install tree; its
> **contents** belong at the SD card root.

### If SwitchU does not appear

1. Make sure Atmosphère boots normally without SwitchU.
2. Open the homebrew menu (hbmenu) and launch **SwitchU Manager** from
   `switch/SwitchU-Manager/SwitchU-Manager.nro`.
3. Choose **Enable SwitchU**, confirm, and select **Restart now**.
4. If Manager reports a missing or conflicting override, re-copy the
   `atmosphere/contents/0100000000001000/` folder from the release and try
   again.

## First boot

On the first launch, SwitchU shows a short tutorial explaining navigation.
After that, the HOME menu opens with your installed games, folders and sidebar
shortcuts.

The initial configuration is created automatically under
`sdmc:/config/SwitchU/`. Keep that folder when updating if you want to preserve
your settings. Built-in themes and menu assets live under
`sdmc:/switch/SwitchU/`; user themes, icon packs and music are stored on the SD
card.

## Using SwitchU

- **D-pad / left stick** moves focus.
- **A** selects or opens.
- **B** goes back or closes an overlay.
- **+** on a game opens its per-game options.
- **Touch** works throughout the UI, including scrolling and sliders.
- **Hand pointer** (on by default) follows controller tilt or the right stick.
  Each connected controller gets its own hand, up to four; hover a tile or
  shortcut and press **A** to open it. Turn it off under **Settings >
  Appearance > Hand pointer**.
- **Minus** cycles the HOME layouts. On an empty HOME page, hold **Minus** to
  remove that page.
- **All Apps:** **A** launches, **X** opens game options, **Y** opens the sort
  and favourites menu, **L/R** change pages, and **B** closes the screen.
- **Search** is a field in the Carousel shortcut strip. Type part of a game
  name, then pick a result to jump to its HOME tile.
- **Minus** or **Change View** cycles **Carousel**, **Shelf (5x2)**,
  **Showcase (3x2)**, **Poster Wall (6x2)**, **Deck (3x2 wide)**, **Cover
  (2x2)**, **Metro (4x3)**, **Grid (5x3)**, **Flow (poster coverflow)**, **Fan
  (center stage)**, **List (rows)**, **Switch**, **Wii U** and **Wii
  (channels)**. Inside a folder it toggles the folder's grid and single-row
  views.
- **Quick Settings** opens from the battery widget and provides brightness,
  volume, network, music and power controls.
- **Theme Shop** in the sidebar opens the installed and community theme store.
- **Settings** in the sidebar opens the full settings app.
- **Sleep** and the power menu are available from the sidebar and Quick
  Settings.

## Fork changes

This fork is now **SwitchU Plus** and is based on upstream SwitchU v1.4.2.
Full release notes for every build live in [CHANGELOG.md](CHANGELOG.md).

**Latest release (`1.4.2-plus.6`, 2026-12-24)**

- **Wii U HOME layout.** **Settings > Home Screen > Home layout** gains
  **Wii U**: a wall of glossy white square tiles with inset art, cyan page dots
  with a sliding active pill, frosted page arrows with touch and edge paging, a
  white game-name bubble, a white profile card with an orange HOME badge, a
  bottom row of bare shortcuts and a matching pale wall. The focused tile turns
  aqua and shows a white **Start** strip. **Wii U icons per row** (3–6) and
  **Wii U rows** (2–4) set the wall separately from the normal grid size, and a
  white glossy top-right battery capsule shows charge cells, percentage and a
  charging bolt while staying clear of the page dots.
- **Wii (channels) layout.** **Home layout** also gains **Wii**: a 4×3 wall of
  wide 16:9 channels with peeking side columns, glossy channel frames, a curved
  Wii bottom bar with the Wii button, SD card, clock and date, mail and page
  arrows, a top shortcut row and a light Wii wall.
- **Hand pointer.** **Settings > Appearance > Hand pointer** adds a Wii-style
  hand on HOME for up to four controllers. Aim with controller tilt or the
  right stick, hover to select a tile or shortcut, and press **A** to open it.
  Players 2–4 get coloured, numbered hands.
- **Korean language support.** Complete Korean text for the menu and SwitchU
  Manager, a Korean 2-beolsik on-screen keyboard with live Hangul composition
  and a ₩ key, and shared system font fallbacks that render Korean and other
  CJK text in the menu, tutorial and Manager.
- **Wii U and Wii polish.** Both layouts use their own backgrounds and chrome
  and hide the generic cursor ring, title capsule, play-time badge and action
  hints. The menu clock is always hidden in the Wii U layout. Selected tiles
  grow and settle smoothly, page slides hide prompts and glints, and folders
  show Wii U white tiles with a 3×3 preview.
- **Layout, artwork and stability fixes.** Automatic sort now moves every game
  and folder, empty pages and folders are trimmed, animated wallpapers survive
  layout changes, wide SteamGridDB searches fetch more resolutions, hero
  crossfades no longer flash, cartridge focus rings fit the card, and touches
  on Wii U arrows or extra-controller pointers no longer open the wrong tile.

**Previous update (`1.4.2-plus.5`, 2026-12-22)**

- **Switch HOME layout.** A single row of square tiles with empty placeholders,
  Switch-style top and bottom chrome, round shortcut buttons without labels, a
  white focus ring and the game name over the focused tile. Wallpapers,
  gradients and hero backdrops still work. Tile movement, sizing, spacing,
  presets, All Apps, the Game Card setting and shortcut-bar options grey out in
  this layout, and Settings switches to Switch-style System Settings chrome.
- **Cartridge icons.** **Settings > Home Screen > Cartridge icons** draws games
  as official-style Switch game cards with fitted art, the Nintendo Switch
  label and no title text. It is greyed out while SteamGridDB poster artwork is
  on, scales up to four times larger, and works in Flow, Fan and Switch layouts.
- **Cartridge launch animations.** **Cartridge Flip** turns the game card over
  to its back, and **Cartridge Insert** pops a Switch console in from the bottom,
  slides the card into the top-right slot, reveals the icon on insert, and plays
  a Switch-style click. Both are greyed out unless cartridge icons are on.
- **Wii U-style sounds and song toast.** Navigation, confirm, tab, toggle,
  volume and launch sounds are replaced with Wii U-style clips with variation,
  and a white Wii U-style song toast slides in at the top left when a new song
  plays, with a turning disc cover and a three-second hold.
- **YouTube Music and Discord switches.** Both clients can be turned off from
  Settings; this hides their shortcuts and stops their services and network
  work. A warning appears while both are on. YouTube Music also has a cleaner
  player layout, fixed online Discover and downloads, correct song order and
  lower memory use.
- **Storage, artwork and icons.** **Settings > Storage** can delete games
  without names (corrupted forwarders). **Game Options > Artwork** can pick a
  custom icon image from the SD card. The SteamGridDB scan now covers all
  artwork kinds, and poster search mixes every portrait resolution that fits
  the 2:3 tile.
- **Settings, start prompt and performance.** Settings is regrouped under
  Console, Connections, Appearance and Personal with clearer tab names. The
  focused tile gets a white frosted start prompt that follows the icon while
  scrolling, and the time-played pill is text-only at the top right. RAM use is
  lower, scrolling is smoother, dark-theme text is white, and the daemon now
  force-closes a stuck game when HOME cannot take over, so the console does not
  freeze on game exit.

**Previous update (`1.4.2-plus.4`, 2026-12-14)**

- **The YouTube Music screen is rebuilt.** A header band with the source and the
  player state, a search strip, a two column body (song list and player card),
  46 px rows with an accent bar, an "SD" chip and a scrollbar, one shared modal
  frame for the four pickers, and a notice line above the footer. The error and
  empty states share one block, and long lists carry hairlines and a faint
  zebra stripe.
- **The song cover turns on a record disc.** The player card finds the cover in
  the downloads index (or the `<id>.jpg` next to the song) and draws it as a
  64-segment disc. The speed ramps to 2.2 rad/s while sound plays and slows to a
  stop on pause, the groove ticks near the rim turn with it, and a fixed sheen,
  a rim and a punched centre hole keep the record look. The card also has a
  progress ring with a position knob, a round knob on the time bar and a
  breathing status dot.
- **Touch and pad reach every point.** A tap moves the cursor to the row under
  the finger, and a tap on the row that already has the cursor confirms it, so
  one tap never jumps a step. The pad chain runs from the song list to "Add to
  playlist", "Playlists", the footer loop pill and the header download chip,
  Left and Right walk the two card buttons, and every stop shows a focus ring.
- **Playlists hold downloaded songs and play them.** The "Add to playlist"
  button, the tall picker and the R3 playlist tools all save into
  `sdmc:/config/Switube/menu_playlists.json`. A song keeps its YouTube ID, taken
  from the downloads index, and an older entry is looked up by title and artist
  when the playlist plays, so a playlist finds the files on the card. The
  "Playlists" panel starts a playlist, flips its loop flag and shows every saved
  song, and an add now reloads the file first so it can never replace the songs
  the playlist already held.
- **The game goes quiet while YouTube Music plays.** The service reads the game
  title ID the way Horizon OC does, writes volume 0 every 100 ms, and never
  mutes both SwitchU title IDs. Settings > YouTube Music gains a "Mute game
  audio" switch.
- **Playlist tooling in Settings > YouTube Music.** Create, rename, reset and
  clear saved playlists, see how many songs each one holds, choose whether the
  R3 playlist tools appear in the player, and resume the last song at start.

**Older update (`1.4.2-plus.3`, 2026-12-07)**

- **Fan HOME layout.** A center-stage row with the focused game large and
  upright, two angled neighbours either side stepping down into a shallow arc,
  and the rest dissolving outwards. Fan follows the single-row poster setting
  and uses the same 2:3 SteamGridDB posters by default; **Force poster cards
  in Fan layout** also forces posters when single-row poster artwork is off.
  Turn both poster options off for square cards. Games, folders and widgets
  all take the same turned silhouette. **Minus** or **Change View** cycles to
  it with the other HOME layouts.
- **Launch Animations settings.** A new **Launch Animations** tab chooses the
  cold-launch hand-off: **Zoom**, **Fade**, **Slide** or **Pulse**, with
  **Animation speed** (50–150%), **Motion amount** (0–100%) and **Fade to
  black** (80–800 ms) controls. Resuming a suspended game keeps its short
  black fade; the selected transition plays on a cold launch.
- **Animated background gradients, expanded.** **Settings → Backgrounds**
  offers nine styles — **Sweep**, **Hoops**, **Dots**, **Curves**, **Lines**,
  **Splotches**, **Spiral**, **PS3** and **Mesh** — with **1–5 gradient
  colors**, a separate **Main background color** and strength, and per-style
  tuning for speed, strength, scale, detail, closeness and variation. PS3 is
  a silk-sheet homage to the PS3 XMB; Mesh is a soft multi-point field. The
  animation keeps moving while the carousel scrolls, and off keeps the theme's
  static gradient.
- **Adjustable floating specks.** The background motes gain **Speck
  density**, **Speck drift speed**, a **Speck size** slider (25–200%), a
  **Speck direction** selector (**Up**, **Down**, **Left**, **Right** or
  **Random**), and **Random speck size** and **Random speck glow** toggles.
  Random gives every mote its own sideways-or-diagonal heading and re-rolls
  between passes; it never sends one straight up or down. The size slider
  scales the existing random sizes rather than flattening their variation.
- **32-colour palettes.** The shared accent, gradient, opacity and highlight
  pickers now offer **32 colours** (up from 9), and folder colours offer **32**
  (up from 8). The original entries keep their indexes, so saved settings,
  themes and folders keep their colours; new folders still start with the
  original eight until an extended colour is chosen.
- **YouTube Music and Discord clients.** The sidebar gains **YouTube Music**
  and **Discord** shortcuts. YouTube Music opens on Switube's online **Discover**
  feed, searches YouTube Music for songs, and plays any track; **ZL** saves the
  selected song to the SD card, and **Y** switches to the saved **Downloads**
  library. The SD package ships the matching sysmodule and
  app, and playback continues in the background. Discord opens the
  SwitchCord-derived panel with QR sign-in, DMs, servers, channels, message
  history and replies; it keeps the account on the console for the next boot.

**Updating from plus.2:** the Manager shipped with plus.2 still checks the
upstream SwitchU feed, so install plus.3 manually once. Manager builds from
plus.3 onward check this fork and include the Switube app, overlay and sysmodule
in updates.

**Previous update (`1.4.2-plus.2`)**

- **Bottom game card.** An optional card under the cover row shows the focused
  game's cover, play time, version and a Play button, with a "..." shortcut to
  the per-game options. Enable it in **Settings → Style → Home card**. Its
  design is inspired by [CardsNX](https://github.com/ad3333m/CardsNX) by
  [ad3333m](https://github.com/ad3333m).
- **Ten HOME layouts.** Carousel now sits beside Shelf, Showcase and Poster
  Wall, plus Deck, Cover, Metro, Grid, Flow (poster coverflow) and List.
  **Minus** or **Change View** cycles them; All Apps stays in the sidebar.
- **Card polish.** The card follows the shortcut bar's moving gradient, stays
  visible while focus visits the shortcuts or HUD, clears the cover row in
  every layout, and no longer rebuilds its text on every crossed tile while
  the carousel moves.
- **Refresh-rate pacing.** Display settings gain a Refresh Rate target (Auto,
  60, 70, 72, 75, 90, 100 or 120 Hz), and navigation repeat timing is
  frame-rate independent so high-refresh output keeps the same feel.

**Previous update (`1.4.2-plus.1`)**

- **Portrait (Flip-Grip) is coherent again** after the v1.4.2 merge: fixed
  rail slots that scroll horizontally instead of shrinking, distinct glyphs on
  every Settings tab, a centred shortcut strip, and a settings canvas that
  re-lays out Home and overlays when the orientation changes. Portrait is still
  experimental in this landscape build.
- **Audio is back**: HOME music plays again, navigation and launch sounds vary
  in pitch, and no SDL_mixer work runs on worker threads.
- **Highlight**: gradient highlights now draw on tile borders as well as focus
  rings and the selection cursor, with corner-aware tessellation so a settled
  ring has round corners instead of facets.
- **Scrolling**: while the carousel or a page slide is fast, every tile drops to
  artwork over one flat quad with square texture quads and flat borders, then
  restores full detail the moment the row settles. Gradient rings lose half
  their vertices everywhere.
- **A launches games immediately** from HOME, including from an open folder.
- The **wallpaper** and **hero blur** sliders drive one shared blur setting, so
  they can no longer disagree.
- Wallpaper blur is applied again whenever the theme is reapplied.

Compared with the v1.4.0 base it started from:

**Added**

- **All Apps** screen with a configurable grid, A-Z / Recently played /
  Favourites sorting, favourite toggling, playtime and page controls.
- **Game search** in the Carousel shortcut strip, with a result list that
  jumps focus to the matching HOME tile.
- **Playtime tracking** (`sdmc:/config/SwitchU/playtime.json`) and **Recent**
  game ordering.
- **Eleven HOME layouts**: Carousel, Shelf (5x2), Showcase (3x2), Poster Wall
  (6x2), Deck, Cover, Metro, Grid, Flow (poster coverflow), Fan (center stage)
  and List.
- **Local wallpapers**, including a preview-before-apply picker, an
  animated-wallpaper toggle and a 5–30 fps cap.
- **Style** settings tab, including chrome, focus, title capsule, top bar,
  bottom game card toggle, wallpaper and motion controls plus three Look
  presets.
- **All Apps grid controls** in **Icons & Wallpaper**: 3–8 columns and 2–5
  rows.
- **Frame Tap-aware memory handling** when a connected viewer needs capture
  headroom.
- **Windows build recipe** (`build_windows.sh`).
- Shared chrome, focus, text-fitting and keycap helpers plus a frame profiler
  (internal rendering changes).

**Changed**

- **Minus** or **Change View** now cycles the eleven HOME layouts instead of
  switching only between grid and single-row.
- The sidebar exposes seven applet shortcuts, including **All Apps**.
- **Game order** offers **My order**, **A-Z** and **Recent**. **Recent games
  first** pins recently opened games to the first icons without moving the
  rest of a hand-made layout.
- Layout presets and All Apps grid controls sit at the bottom of **Icons &
  Wallpaper** instead of separate rail entries.

**Removed or retired**

- On-screen page-arrow controls and their left/right arrow assets; D-pad,
  ZL/ZR, All Apps L/R and touch swipes still page through the library.
- The standalone **Opacity** tab; panel appearance is now controlled from
  **Style**, and the old opacity colour/solid controls are no longer exposed.
- The standalone **All Apps** and **Layout presets** rail entries. Their
  controls remain at the bottom of **Icons & Wallpaper**.
- Unused Theme Shop loading GIF/WebP art, the default leaf icon, the page-arrow
  icons and the liquid-glass shader. Panels now use themed translucent or flat
  plates.

Everything else from upstream v1.4.0 remains, including Theme Shop, folders,
SteamGridDB artwork, Manager, MTP, themes, music and accessibility.

## Features

### A complete HOME-menu replacement

- Runs as an Atmosphère `qlaunch` override, so it becomes the HOME menu rather
  than a separate app.
- Wii U-inspired focus movement, tile depth and page transitions, with a
  configurable cold-launch animation (Zoom, Fade, Slide or Pulse).
- Optional **bottom game card** with the focused game's cover, play time,
  version and Play/options actions, inspired by CardsNX.
- Eleven HOME layouts: **Carousel** (single row), **Shelf (5x2)**, **Showcase
  (3x2)**, **Poster Wall (6x2)**, **Deck** (wide cards), **Cover** (large
  covers), **Metro** (wide live tiles), **Grid** (classic 5x3), **Flow**
  (poster coverflow), **Fan** (center stage, 2:3 posters by default or square
  when poster artwork is off; games, folders and widgets all turn together)
  and **List** (full-width rows), with an animated switch.
- Page and row navigation designed for both controllers and touch.
- Multiple user profiles, each with their own saved settings, plus an optional
  default profile.
- First-run tutorial and per-user lock-screen support.
- Original Nintendo HOME menu can be restored at any time from Manager.

### Game library

- Shows installed games, game cards and folders on HOME.
- **All Apps** lists the installed applications in a paged grid, opened from
  the sidebar:
  - Sort by **A-Z**, **Recently played** or **Favourites** with **Y**.
  - Add or remove the focused app from Favourites from the same menu.
  - Launch with **A**, open game options with **X**, and page with **L/R**.
  - HOME tiles show accumulated playtime; the All Apps metadata strip shows
    playtime and whether the app has been played.
  - Grid size is configurable from **Icons & Wallpaper**: 3–8 columns and 2–5
    rows.
- **Search games** from the field in the Carousel shortcut strip. Results are
  matched against installed game names; choosing one jumps focus to that game
  on HOME.
- **Game order** can be **My order**, **A-Z** or **Recent**. Recent uses the
  last time each game was opened. It applies to grid and single-row layouts.
  With **My order**, **Recent games first** pins recent games to the front of
  every HOME layout and leaves the other games in your manual order.
- **Playtime** is tracked per title, shown on HOME tiles and in All Apps, and
  stored in `sdmc:/config/SwitchU/playtime.json`.
- Per-game tiles can be rearranged by moving them on the HOME menu.
- Tile sizes: `1x1`, `2x1`, `4x2`, `2x2` and `2x3`, including tall poster tiles.
- Per-game options panel, opened with **+**:
  - Version, publisher and title ID information.
  - Move the software to another HOME position.
  - Rename the displayed game name without changing the title.
  - Hide a game from HOME and restore it later.
  - Change the tile size.
  - Add or remove the game from the sidebar shortcuts.
  - Choose whether a new shortcut goes on the left or right side.
  - Close a running/suspended game.
  - Delete installed software while keeping its save data.
  - Choose SteamGridDB artwork.
- Game-card software is shown correctly and cannot be uninstalled from the
  console through the delete action.

### Folders

- Wii U-style folders with an opening animation and an icon preview of their
  contents.
- Create, rename and organize folders, and move games in or out.
- Folder options include color, tile size, cover behavior, default view and
  whether the folder shows its cover.
- Folders work in both the grid and single-row views.
- Folder layout changes are kept separate from the main HOME view.

### Sidebar and shortcuts

- Dedicated applet shortcuts for **Album**, **Mii Editor**, **All Apps**,
  **Settings**, **YouTube Music**, **Controllers**, **Theme Shop**, **Discord**
  and **Sleep**.
- In the Carousel layout, the shortcut strip also includes the game search
  field.
- Up to six pinned game shortcuts in the HOME sidebar. A game opened from a
  shortcut suspends like a tile game; press **X** on the tile or the shortcut
  to close it.
- Each pinned game can be assigned to the left or right side of the shortcut
  area.
- Shortcut size, position, single-strip background, moving gradient and
  vertical offset are adjustable.
- **Shortcut layout** offers CardsNX's card presentation: **Row** (bare
  glyphs), **Cards** (each shortcut on a frosted card with its name) and
  **Halo** (cards with a focus halo and a lifted artwork).
- The shortcut glyphs use a matching rounded-tile set rebuilt from the
  CardsNX icon direction.
- Shortcuts and game tiles use the same visual language but have independent
  sizing controls.

### YouTube Music and Discord

- **YouTube Music** opens from the sidebar and controls the background Switube
  player. It starts on the online **Discover** feed, supports **X** search for
  songs across YouTube Music, opens recommendation shelves and plays any track.
  **Y** switches to the saved **Downloads** library. Play/pause,
  previous/next, queue and playlist pages work in both modes, and playback
  continues when the menu or a game is in front.
- The in-menu search and discovery use the same anonymous YouTube Music
  catalog as the CardsNX client; no account or API key is needed. Press **ZL**
  on a song to download it: the audio, artwork and metadata go to
  `sdmc:/config/Switube/downloads`, and **Y → Downloads** lists every saved song
  and plays it from the SD card with no network. The bundled **Switube** app
  and the Tesla overlay read the same folder.
- **Discord** opens from the sidebar and adapts CardsNX's HomeNX panel: QR
  sign-in, DMs, servers, channels, message history and replies. The account is
  kept on the console for the next boot.
- The SD package includes `switch/Switube/Switube.nro`, its overlay and the
  `atmosphere/contents/4200000000535755` sysmodule (including online browse
  commands) with its boot flag. Reboot
  after installing so the sysmodule registers; YouTube Music shows a hint if
  it is missing. SwitchU uses the documented Switube IPC interface, so no
  YouTube API key or account is needed.
- Discord credentials live in `sdmc:/config/SwitchU/discord.json`; remove that
  file or use **Log out** in the panel to clear them.

### SteamGridDB artwork

- Optional SteamGridDB integration for game artwork.
- Per-game **Hero**, **Logo**, **Poster**, **Poster wide** and **Replacement
  icon** artwork.
- Supports searching for missing artwork across the library.
- Separate display options for grid, single-row and folder views.
- Poster artwork can be enabled specifically for the Carousel layout, with a
  matching logo overlay.
- Landscape artwork aspect preferences for 16:9 and 4:3 sources.
- API key is configured in **Settings → SteamGridDB**.

### Theme Shop

Open **Theme Shop** from the sidebar to browse and manage visual themes.

- **Themes** tab:
  - Installed themes and a community catalog.
  - Download, install, apply and remove themes.
  - Themes can include backgrounds, chrome, sounds, icons and lock-screen
    assets.
- **Icons** tab:
  - Browse and install icon packs.
  - Icon Shop for community icon packs.
  - Icon tint studio with Atmos, Flatten, Grayscale and custom tint options.
- **Sounds** tab:
  - Menu music toggle.
  - Music and SFX volume.
  - Theme-music override, playlist inclusion and play-on-apply behavior.
- **Interface** tab:
  - Sort large tiles when the current HOME layout supports them.
  - Adaptive icon contrast.
  - Theme icon override.
  - Action-hint style.
  - Automatic Theme scheduling.
  - Cursor movement and page transition (Translate or Teleport).
- **Lock Screen** tab:
  - Theme-provided lock-screen art and clock.
  - Clock font selection.
  - Lock transition style and zoom/wipe directions.

Theme Shop browsing and downloads require a network connection. Installed
themes and icon packs are kept on the SD card.

### Personalization

- **Home layouts:** Carousel, Shelf, Showcase, Poster Wall, Deck, Cover,
  Metro, Grid, Flow, Fan, List, Switch, Wii U and Wii (channels). **Minus** or
  **Change View** cycles them; folders keep their own grid/single-row layout.
- **Icons & Wallpaper:** game order, HOME layout, icon corners, corner
  roundness, icon size, spacing, vignette, highlight and horizontal nudges.
  The bottom of the tab contains three save/load layout preset slots, a reset
  action, and All Apps grid columns and rows.
- **Backgrounds:** preview and pick a local wallpaper, toggle animated
  playback, cap it from 5 to 30 fps; choose an always-moving animated gradient
  with nine styles (including PS3 and Mesh), one to five colours, a main
  background colour and per-style tuning; adjust floating specks' density,
  speed, size, direction and random size/glow; and tune per-game background
  resolution, blur, fade-in, slow drift, drift speed and drifting shapes.
- **Launch Animations:** pick Zoom, Fade, Slide, Pulse, Cartridge Flip or
  Cartridge Insert for a cold launch and tune its speed, motion amount and
  fade-to-black time.
- **Style:** panel tint mix, border and rim, panel grain and shadow; focus ring
  thickness, glow, lift and overshoot; title-capsule text scale, corner style
  and strength; top-bar gap and clock/date/battery/profile visibility;
  wallpaper soften, saturation, sharpness, vibrance, noise and tint; page
  slide timing; and three Look presets.
- **Carousel settings:** scroll speed, icon shrink, carousel fade-out, vertical
  position and motion preset.
- **Display:** brightness, TV output and the docked layout, with its own icon
  and shortcut sizes and carousel position; both docked and handheld render at
  720p.
- **Screen treatment:** menu roundness, screen dim, corner vignette, tile
  shadow depth and strength, action hints, clock position, game-name
  visibility and title position.
- **Shortcuts:** shortcut size, position, single-strip background, moving
  gradient colours, top-edge connection and vertical nudge.
- **Lock Screen:** require a per-user D-pad code, choose the user, set the code
  step and configure unlock behavior.

### Quick Settings and music

- Brightness slider.
- BGM and SFX volume sliders.
- Airplane-mode and Wi-Fi toggles.
- Music player with now-playing information, album art and progress.
- Previous, play/pause, next, shuffle and repeat controls.
- Playlist view with track selection, reordering and album folders.
- Seek and full-screen cover view.
- Power actions: **Lock**, **Sleep**, **Reboot** and **Shut down**.
- Battery and charging status.

User music is read from `sdmc:/switch/SwitchU/music/`.

### System settings and maintenance

- System information: firmware, custom firmware, emuNAND, console nickname,
  serial number and battery lot.
- Date and time, including a 12-hour clock option.
- USB 3.0, UI language, region, auto-update and error-reporting settings.
- Display: brightness, auto-brightness, burn-in reduction, TV resolution, HDMI
  RGB range, TV screen size and album storage.
- Audio: speaker auto-mute, headphone warning and TV audio output.
- Internet: Wi-Fi status and toggle, IP/MAC/DNS details and auto app download.
- Controllers: input test, grip/order pairing, button remapping, vibration, USB
  wired communication and NFC/amiibo.
- Bluetooth: paired devices, discovery and Bluetooth/AFH settings.
- Sleep: power actions, handheld and docked auto-sleep, media sleep and wake on
  power-state change.
- Storage: system and SD-card usage, installed-game summary and software
  uninstall.
- Hidden Games: see and restore games hidden from HOME.
- About: version, author, license and source link.

### Accessibility and language support

- Voice guidance with adjustable speech rate.
- Spoken action hints.
- Optional spoken location on every focus change.
- Spoken position and context.
- Eight UI languages: English, German, Spanish, French, Italian, Dutch,
  Portuguese (Brazil) and Russian.
- Controller and touch input throughout the interface.

## Settings reference

| Tab | What it covers |
|---|---|
| **System** | Firmware/CFW information, date and time, 12-hour clock, USB 3.0, battery lot, UI language, region, auto-update and error reporting. |
| **Display** | Brightness, auto-brightness, burn-in reduction, TV resolution, HDMI RGB range, TV screen size, album storage, UI wireframe and the docked layout with its own icon/shortcut sizes and carousel position; both output modes render at 720p. |
| **Audio** | Speaker auto-mute, headphone volume warning and TV audio output. |
| **Internet** | Wi-Fi status and toggle, IP/MAC/DNS information and automatic app downloads. |
| **Controllers** | Input test, controller pairing, button remapping, vibration, USB wired communication and NFC/amiibo. |
| **Bluetooth** | Paired devices, device discovery, Bluetooth and AFH. |
| **Sleep** | Power actions, handheld/docked auto-sleep, media sleep and wake behavior. |
| **Storage** | System and SD-card usage, installed-game details and uninstall. |
| **SteamGridDB** | Enable artwork, grid/single-row/folder display, poster/logo options, API key and missing-artwork scan. |
| **About** | SwitchU version, author, license, source code and acknowledgements. |
| **Backgrounds** | Preview-before-apply wallpaper picker (PNG, JPEG, WebP, GIF, Motion-JPEG MP4/MOV/M4V), animated-wallpaper toggle and 5–30 fps cap; animated gradient with nine styles, one to five colours, main-colour strength and per-style tuning; floating specks with density, speed, size, direction and random size/glow; per-game background resolution, blur, fade-in, drift, drift speed and shapes. |
| **Launch Animations** | Cold-launch transition (Zoom/Fade/Slide/Pulse/Cartridge Flip/Cartridge Insert), animation speed, motion amount and fade-to-black time. |
| **Icons & Wallpaper** | Game order (My order/A-Z/Recent), Recent games first, HOME layout (Carousel/Shelf/Showcase/Poster Wall/Deck/Cover/Metro/Grid/Flow/Fan/List/Switch/Wii U/Wii), icon corners, roundness, size, spacing, vignette, highlight and nudges; three layout preset slots with reset; All Apps columns (3–8) and rows (2–5). |
| **Carousel settings** | Scroll speed, icon shrink, fade-out, vertical position and motion preset. |
| **Screen treatment** | Menu roundness, screen dim, vignette, tile shadow, action hints, clock position, game-name visibility and title position. |
| **Style** | Panel tint, border/rim, grain and shadow; focus ring, glow, lift and overshoot; title capsule; top bar; **Home card** toggle; wallpaper soften/saturation/sharpness/vibrance/noise/tint; page slide; three Look presets. |
| **Shortcuts** | Shortcut size, position, single-strip background, moving gradient colours, top-edge connection and vertical nudge. |
| **Hidden Games** | Restore games hidden from HOME. |
| **Lock Screen** | Per-user D-pad lock code and unlock behavior. |
| **Accessibility** | Voice guidance, language, speech rate, spoken hints, context and position. |

## SwitchU Manager

`SwitchU-Manager.nro` is installed at
`switch/SwitchU-Manager/SwitchU-Manager.nro` and is launched from hbmenu.

Manager can:

- Show whether SwitchU is enabled or disabled for the next boot.
- **Enable SwitchU** or **Disable SwitchU**. The change takes effect after a
  restart.
- **Check for updates**, download the latest GitHub release and install it.
- **Restart now** after a change.
- Report a missing or conflicting override instead of changing files blindly.

Updates preserve your settings, themes and other user data. If an update
installs successfully, restart when prompted.

From 1.4.2-plus.3 onward, Manager checks the `paparys/switchu-plus` feed and
installs the bundled Switube service with an update. The Manager included in
1.4.2-plus.2 still checks upstream SwitchU; users on that build must install
plus.3 manually once.

## Optional MTP

The release can include a separate MTP sysmodule under
`optional/switchu-mtp/`. It lets a PC mount the SD card over USB while SwitchU
HOME is open.

To install it, copy:

```text
optional/switchu-mtp/atmosphere/contents/01000000000008FE/
```

to the same path on the SD card, then reboot. SwitchU writes
`sdmc:/config/SwitchU/mtp_enable` while the menu is running and removes it when
the menu exits, so USB is released for games.

To remove it, delete `atmosphere/contents/01000000000008FE/` and reboot. MTP is
optional and is not required for SwitchU itself. The optional component uses
Atmosphère haze and is licensed separately under GPLv2.

## Data and backups

SwitchU keeps its files in two places:

| Path | Contents |
|---|---|
| `sdmc:/switch/SwitchU/` | Menu payload, fonts, sounds, translations, built-in themes, icon packs and user music. |
| `sdmc:/config/SwitchU/` | Settings, per-user profiles, logs, update staging and runtime state. |
| `sdmc:/config/SwitchU/wallpapers/` | Local wallpapers available to the Backgrounds picker. |

Useful files inside `config/SwitchU/` include:

- `settings.json` — global settings.
- `users/<uid>.json` — per-user settings.
- `playtime.json` — accumulated per-title playtime used by tiles, All Apps
  and Recent ordering.
- `manager.log` — Manager/update log.
- `update/` — temporary update download and staging area.
- `wallpapers/` — local wallpaper files.

To back up your setup, copy `sdmc:/config/SwitchU/` and the theme, icon and music
folders under `sdmc:/switch/SwitchU/`. Do not copy the `update/` staging folder
while an update is in progress.

## Build from source

### Requirements

- [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the Switch
  toolchain.
- [Xmake](https://xmake.io/).
- Git, with submodules available.

### Clone

```bash
git clone --recursive https://github.com/paparys/switchu-plus
cd SwitchU
```

If you cloned without `--recursive`:

```bash
git submodule update --init --recursive
```

### Build the production menu

```bash
xmake f -p cross --toolchain=devkita64 --homebrew=n --backend=deko3d
xmake
```

This builds the menu NSP, daemon, optional MTP sysmodule, and the Manager NRO.
Build outputs are placed under `build/cross/`.

To create an SD-card install tree:

```bash
xmake install -o sd_out
```

The resulting `sd_out/atmosphere` and `sd_out/switch` folders can be copied to
the SD card root in the same way as a release.

### Build on Windows (Git Bash)

The fork includes `build_windows.sh` for Git Bash with the devkitPro MSYS2
installation:

```bash
./build_windows.sh
HOMEBREW=y ./build_windows.sh
./build_windows.sh clean
```

The script expects xmake's **dev** channel (3.1.2+dev), devkitPro under
`msys64/opt/devkitpro`, and `uam` on `PATH`. Set `XMAKE` or `DEVKITPRO` if
they are installed elsewhere.

### Build a standalone homebrew NRO

For UI testing without installing the HOME override:

```bash
xmake f -p cross --toolchain=devkita64 --homebrew=y --backend=deko3d
xmake
```

The homebrew build is a test target. It does not replace the HOME menu.

### Clean

```bash
xmake clean
```

## Troubleshooting

### The stock HOME menu still appears

- Open **SwitchU Manager** from hbmenu and confirm SwitchU is enabled.
- Check that `atmosphere/contents/0100000000001000/exefs.nsp` exists and is not
  named `exefs.nsp.disabled`.
- Re-copy the `atmosphere` and `switch` folders from the release, then reboot.
- Confirm Atmosphère itself is loading before troubleshooting SwitchU.

### SwitchU Manager is missing from hbmenu

Check that `switch/SwitchU-Manager/SwitchU-Manager.nro` was copied to the SD
card. If you copied `sd_out` as a folder, move its contents to the SD root
instead.

### Theme Shop or updates fail

- Theme Shop browsing and Manager update checks need a working internet
  connection.
- Check `sdmc:/config/SwitchU/manager.log` for Manager update errors.
- If the catalog is temporarily unreachable, installed themes and settings
  still work.

### SteamGridDB artwork does not load

- Add a valid API key in **Settings → SteamGridDB**.
- Make sure the artwork toggles for the current view are enabled.
- Run the missing-artwork scan from the SteamGridDB settings tab.

### Wallpaper does not appear

- Put files in `sdmc:/config/SwitchU/wallpapers/`; the picker creates the
  folder when it is missing.
- Supported formats are PNG, JPEG, WebP, GIF and Motion-JPEG MP4, MOV or M4V.
- PNG and JPEG stills always display. For animated files, enable **Animate
  wallpapers** in **Backgrounds** and raise **Animation frame rate** if needed.
- Reopen the picker and apply the wallpaper again after moving or replacing a
  file.

### MTP does not appear on my PC

- MTP is optional and is not installed by copying only `atmosphere` and
  `switch`.
- Copy `optional/switchu-mtp/atmosphere/` to the SD root and reboot.
- The MTP server is active only while SwitchU HOME is open; games release USB
  when they start.

### I need to get back to the stock HOME menu quickly

Launch **SwitchU Manager**, choose **Disable SwitchU**, confirm, and restart.
You can re-enable it later without reinstalling.

## Uninstall

1. Launch **SwitchU Manager** and choose **Disable SwitchU**.
2. Restart the console and confirm the stock HOME menu appears.
3. Delete the following from the SD card:
   - `atmosphere/contents/0100000000001000/` (SwitchU override)
   - `switch/SwitchU/` (menu assets and user content)
   - `switch/SwitchU-Manager/` (Manager)
   - `atmosphere/contents/01000000000008FE/` if you installed optional MTP
   - `config/SwitchU/` if you also want to remove settings and logs
4. Reboot.

Deleting `config/SwitchU/` is optional. Keep it if you plan to reinstall and
want your settings back.

If Manager is unavailable, the manual fallback is to rename
`atmosphere/contents/0100000000001000/exefs.nsp` to `exefs.nsp.disabled` and
reboot. Manager is safer because it verifies the change and can roll it back.

## Credits

YouTube Music integration builds on [Switube](https://github.com/dl3g0/Switube)
by dl3g0 and the CardsNX media client. The Discord client is adapted from
[SwitchCord](https://github.com/vbe0201/switchcord) and CardsNX's HomeNX panel
by ad3333m. Both are GPL-3.0-or-later; their notices are included in
`THIRD_PARTY_NOTICES.md` and the SD package.

SwitchU was created by [PoloNX](https://github.com/PoloNX). This fork preserves
that credit and the upstream project's licensing.

- [PoloNX](https://github.com/PoloNX) — original SwitchU project, design and
  implementation.
- [Xortroll](https://github.com/Xortroll) — help and inspiration from
  [uLaunch](https://github.com/Xortroll/uLaunch).
- [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere) — custom firmware
  and the optional haze MTP implementation.
- [bshurikan](https://github.com/bshurikan),
  [TomasUribe](https://github.com/TomasUribe), and
  [Jul879n](https://github.com/Jul879n) — significant upstream contributions to
  SwitchU 1.4.0, including Frame Tap support, the Lock Screen prototype, and
  related fixes.
- Everyone who contributed themes, translations, artwork and bug reports to
  the upstream project.
- [paparys](https://github.com/paparys) — maintenance of this fork and
  fork-specific UI, cleanup and build changes.
- [ad3333m](https://github.com/ad3333m) — [CardsNX](https://github.com/ad3333m/CardsNX),
  the box-art card HOME design that inspired the bottom game card, the HomeNX
  Discord panel, the media client used as a reference for YouTube Music, the
  Cards / Halo shortcut layouts, and the shortcut icon artwork. CardsNX
  credits **Cyan** for the lock screen, Discord token sign-in, the music
  player and RAM fixes; the Discord sign-in and music-player reference derive
  from that work.
- [dl3g0](https://github.com/dl3g0) and Switube contributors —
  [Switube](https://github.com/dl3g0/Switube), the YouTube Music engine and
  background player. Switube's notices also credit **Switify** by DomazinUS for
  the overlay UI design and **BitChord** for the search and browse reference.
- [vbe0201](https://github.com/vbe0201) and SwitchCord contributors —
  [SwitchCord](https://github.com/vbe0201/switchcord), the Discord client
  protocol code adapted for the in-menu panel.
- **yyjson** by Yao Yuan and contributors (MIT) and the **QR Code generator** by
  Project Nayuki (MIT), with Mbed TLS, curl and zlib linked from devkitPro.
  Full notices ship in `THIRD_PARTY_NOTICES.md` and the SD package.
- The PS3 gradient style is an original homage to the PS3 XMB; no Sony code is
  included.

## License

SwitchU is licensed under the GNU General Public License v3.0. See
[LICENSE](https://github.com/paparys/switchu-plus/blob/master/LICENSE) for
the full text.

The optional MTP component vendors Atmosphère haze and is distributed under
GPLv2; see its own license and headers for details.
