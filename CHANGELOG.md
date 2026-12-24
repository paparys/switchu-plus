# Changelog

All notable changes to **SwitchU Plus** (the `paparys/switchu-plus` fork of
[SwitchU](https://github.com/PoloNX/SwitchU)). Newest first.

> **Orientation warning:** SwitchU Plus builds for **landscape mode**. Portrait
> (Flip-Grip) and every other orientation are **experimental** and may look
> broken — rails, chrome, overlays and tiles can be misaligned, overlapping or
> clipped. Treat every non-landscape orientation as experimental.

## 1.4.2-plus.6 — 2026-12-24

This release adds the Wii U HOME layout and Wii channel layout, Wii-style hand
pointers, Korean language support and a Wii U visual polish pass, plus layout,
artwork and stability fixes.

### Added

- **Wii U HOME layout.** **Settings > Home Screen > Home layout** gains
  **Wii U**: a wall of glossy pearly-white square tiles with inset art, cyan
  page dots with a sliding active pill, frosted page arrows with touch and edge
  paging, a white game-name bubble, a white profile card with an orange HOME
  badge, and a bottom row of bare shortcuts. Folders use a white glass tile with
  a 3×3 preview, empty slots keep the rounded tile shape, loading tiles show a
  pale blue spinner, and missing icons show a GamePad placeholder with the
  title's first letter. The focused tile gets an aqua body and a white **Start**
  strip, and the Wii U wall keeps its own saved page size.
- **Wii U stage and backdrop.** Wii U uses a pale grey-white wall with a soft
  green tint, drifting light pools and diagonal rays, with a matching sidebar
  mode. A user wallpaper or animated gradient still replaces the wall.
- **Wii U grid controls.** **Wii U icons per row** (3–6) and **Wii U rows**
  (2–4) set the Wii U tile wall separately from the normal grid size, and keep
  widget and folder spans during reflow.
- **Wii U-style battery.** A glossy white top-right battery capsule matches the
  Wii U avatar card and chrome. It shows a slate-outlined shell, four aqua
  charge cells, a percentage label, a red low-battery fill, an amber charging
  bolt, and `--%` until the first battery update. Its position keeps a clear
  gap from the centred page dots, and it follows **Show Battery**.
- **Wii (channels) layout.** **Home layout** also gains **Wii**: a 4×3 wall of
  wide 16:9 channels with peeking neighbouring page columns, glossy white
  channel frames, a blue Wii banner fallback and a faint embossed mark on empty
  channels. A curved Wii bottom bar carries the Wii button, SD icon, segmented
  clock with date and AM/PM, mail button and page arrows, with shortcuts along
  the top edge and a Wii-style backdrop.
- **Wii-style hand pointer.** **Settings > Appearance** gains **Hand pointer**
  (also saved as `Show Pointer`), on by default. Each connected controller, up
  to four, gets its own pointer with hand textures, coloured numbered gloves
  for players 2–4, gyro or right-stick aiming, edge scrolling and page flipping,
  hover-to-select focus, and **A** to open the hovered tile or shortcut.
- **Korean language support.** Complete Korean translations cover the menu,
  settings, YouTube Music, lock screen and sign-in, quick settings, controller
  test, Theme Shop, hints and errors, plus SwitchU Manager. Text entry adds a
  Korean 2-beolsik keyboard with live Hangul composition, Shift double
  consonants and ㅒ/ㅖ, and a ₩ key. Shared system font fallbacks render Korean
  and other CJK text in the menu, tutorial, Manager and measured labels.
- **Artwork search and picker.** SteamGridDB wide-grid searches now fetch all
  wide resolutions instead of two fixed sizes, shaped Poster searches use wide
  grid art, and the artwork picker footer shows **Y Shape**.

### Changed

- **Wii U and Wii presentation.** Both layouts hide the generic cursor ring,
  title capsule, play-time badge and action hints. The Wii U layout hides the
  menu clock in every path and every frame, including open folders and settings
  re-applies. Wii U selected tiles and Wii channels grow more and settle
  smoothly with plain flat motion, and page slides hide start prompts and focus
  glints until the page settles.
- **Wii U and Wii navigation.** Wii U shortcuts sit in a bottom row, Down from
  the grid reaches the first shortcut and Up returns, and left/right edges flip
  pages. Sort mode can now be cycled in single-row layouts too. Cartridge launch
  styles fall back to **Zoom** with a matching settings update when cartridge
  icons are off or blocked by poster artwork, and the Launch Animation help
  text explains all styles.
- **Layout and folder cleanup.** Automatic ordering now sorts every game and
  folder while keeping widgets anchored. Trailing empty pages are trimmed,
  pages pack without breaking multi-cell spans, open folders drop missing titles
  and shrink to their contents, folder sorting follows the active sort, and new
  folders start empty. Animated or GIF wallpapers are re-applied after a layout
  switch.
- **Artwork and card polish.** New tile art eases in instead of popping, Wii U
  pages show only the current page, and a selected bottom-row tile can extend
  below the grid band. Fast-scroll hero previews are smaller and start sooner,
  and hero art uses the layout's own opacity so it stays visible on pale walls.

### Fixed

- **Focus, touch and pointers.** Wii U arrow touches are consumed and flip the
  page on release instead of selecting a tile, and edge paging works in Wii U
  and Wii layouts. Pointer clicks on players 2–4 no longer launch the focused
  tile when their pointer is elsewhere, and right-stick pseudo-buttons no longer
  move focus while a pointer uses the stick.
- **Layout switches and reflow.** Changing to Wii U no longer overwrites the
  normal grid column and row settings, widget artwork reloads for new tile
  faces, and moving folders with Wii U rows uses the live row count instead of
  placing them on the wrong page.
- **Wii U and Wii detail fixes.** The **Start** strip no longer pops for one
  frame and its cached label refreshes when the UI language changes. Wii
  channel page slides move by exactly one page plus the gap so peeking columns
  align, and the Wii U battery stays clear of the page dots.
- **Artwork and hero fades.** Grid hero fades no longer flash white at the end,
  preview-to-full-size upgrades crossfade instead of popping, the previous
  title's logo no longer shows during a fade, and cleared or cancelled hero art
  fades out smoothly. Shaped Poster searches now find and apply wide artwork
  instead of returning empty results or tall posters.
- **Focus rings and fonts.** Cartridge icons now fit a tight focus ring to the
  card face. Shared fallback fonts load at the exact pixel size each label
  needs, mixed-script labels measure with the faces that draw them, font
  reloads release size-specific faces, and scaled memory fonts open at raster
  size.

### Performance and memory

- **Lower backdrop cost.** Wii U and Wii walls drop fine dots and bands during
  scroll while keeping the main light shapes, and fast-scroll hero previews use
  a smaller 640×360 canvas.

## 1.4.2-plus.5 — 2026-12-22

This release adds a Nintendo Switch-style HOME layout, Switch game-card icons
and cartridge launch animations, a Wii U sound pass, the song toast, many
performance and memory cuts, and new freeze protection for HOME and game exit.

### Added

- **Switch HOME layout.** **Settings > Home Screen > Home layout** gains
  **Switch**: one row of square tiles with empty placeholders, Switch-style top
  and bottom chrome, round shortcut buttons without labels, a white focus ring,
  the game name over the focused tile, a hidden orientation button, and
  Switch-style **System Settings** chrome while the layout is active. Wallpapers,
  gradients and hero backdrops still work. Ordering and layout choice stay live,
  while tile movement, sizing, spacing, presets, All Apps, the Game Card setting
  and the shortcut-bar options are greyed out.
- **Cartridge icons.** **Settings > Home Screen > Cartridge icons** draws each
  game as a Nintendo Switch game card, with an official-style red label band and
  wordmark, the Joy-Con dot, small triangle detail, fitted game art and no title
  text. It is greyed out and ignored while SteamGridDB poster artwork is on.
  Cartridge cards scale up to four times larger, match the tile highlight and
  opacity, and work in Flow, Fan and Switch layouts.
- **Cartridge launch animations.** **Settings > Launch Animation** gains
  **Cartridge Flip** (turns the card over to its back) and **Cartridge Insert**
  (pops a Switch console in from the bottom, slides the card into the top-right
  slot, shows the icon only once inserted, and plays a Switch-style click). Both
  are greyed out unless cartridge icons are active.
- **Wii U-style menu sounds.** Navigation, confirm, tab, toggle, volume and
  launch sounds are replaced with Wii U-style clips and per-step variation, and
  cartridge insertion has its own click. Custom 32 kHz mono WAV sound packs are
  now read at their real sample rate and channel count instead of being garbled.
- **Song toast.** When a new song starts in YouTube Music, a white Wii U-style
  card slides in at the top left, shows the title, artist and a turning record
  disc with the song cover, holds for three seconds, then slides out.
- **Delete Games Without Names.** **Settings > Storage** can now find and delete
  installed games that have no name, which removes corrupted forwarders. It asks
  for confirmation and reports progress, removed titles and any unreadable
  entries.
- **Per-game custom icon file.** **Game Options > Artwork > Choose image file**
  opens `sdmc:/config/SwitchU/game_icons`, lets you pick an image, and saves it
  as that game's icon until it is cleared or replaced.
- **YouTube Music and Discord switches.** **Settings > Shortcut Bar** and
  **Settings > YouTube Music** gain **Enable YouTube Music** and **Enable
  Discord**. Turning one off hides its shortcut and stops its screen, service
  polling, network and image work. A warning appears while both are on.
- **Full SteamGridDB scan and poster resolutions.** The artwork scan now asks
  for every missing kind: icons, logos, posters, wide grids, square covers and
  hero backdrops. Poster search fetches every portrait resolution that fits the
  2:3 tile (600x900, 342x482, 660x930 and others) and mixes them round-robin so a
  pile of one size cannot hide the rest.

### Changed

- **Settings reorganized and polished.** Tabs are grouped under Console,
  Connections, Appearance and Personal, with clearer names: **Home Screen**,
  **Carousel & Motion**, **Theme & Style**, **Screen Effects**, **Launch
  Animation**, **Shortcut Bar** and **Game Artwork**. A tab counter, smoother
  transitions and Switch-style header/footer in Switch layout make the screens
  easier to read and navigate.
- **YouTube Music reworked as a full music player.** The menu client has a
  cleaner professional layout. It plays the song you select first, advances to
  the next song when loop is off, keeps playlists in sync, and downloads work
  again. Online Discover works again.
- **Backgrounds and hero art unified.** Wallpaper look controls (soften,
  saturation, sharpness, vibrance, noise and backdrop tint) sit together under
  **Backgrounds**, and the two hero-resolution selectors are merged into one.
  Hero crossfades use a dedicated shader and blend smoothly while scrolling.
- **Start prompt and game info.** The focused game gets a white translucent
  frosted start prompt that follows the tile while scrolling and slides in and
  out smoothly. The time-played pill is text-only at the top right and stays
  visible while scrolling; the old pill no longer covers the prompt.
- **HOME and game-exit flow.** A game that exits by itself now returns through
  the same foreground handoff, settle delay and launch tracking as a HOME press.
  Normal performance and the last chosen refresh rate are restored on return,
  fixing low FPS after games.

### Fixed

- **HOME freeze protection.** The daemon now force-closes a stuck title when the
  foreground handoff fails, the HOME handoff deadline expires, the menu hangs
  before it is ready, or the menu dies before ready on a HOME return. This stops
  an unresponsive game from freezing the whole console.
- **Boot and hero freezes.** Removed the first-frame hero crossfade freeze,
  reworked the fade so it steps once per frame, and fixed black pops, shimmer
  and stale frames when passing several icons or when artwork changes.
- **YouTube Music reliability.** Fixed endless loading, online Discover timeouts,
  skipping past the chosen song, failures after one song, broken downloads, and
  background status polling that could block the menu. Playlist and overlay
  state now share one running-playlist file.
- **Start prompt and icons.** Fixed the prompt missing on some game icons,
  showing at the wrong place, or being covered by the playtime pill. Fixed icon
  glint not showing while scrolling, darkened cartridge icons, white borders on
  cartridge art, and cartridge text/logo details.
- **Contrast on dark themes.** Text and chrome switch to white on dark mode, dark
  wallpapers, gradients and background colours, so labels no longer blend in.
- **Sound and input polish.** Fixed custom WAV sound pack pitch/rate corruption
  and missing or blocky menu sounds. Fixed prompt translucency and color tint,
  and sharpened the prompt and tile motion during scrolling.
- **Settings responsiveness.** Fixed lag when changing a setting, stutter after
  leaving the lock or settings screens, and frame hitches from tab builds and
  SteamGridDB preview downloads.

### Performance and memory

- **Lower RAM.** All Apps releases page textures outside the current page and
  frees them all on close; the animated background frees its source image after
  12 seconds idle and reloads it on change; icon streaming and artwork caches are
  smaller; one GPU upload lane replaces two; and YouTube Music now has a lower
  memory footprint.
- **Smoother scrolling and 60 FPS targets.** The renderer skips redundant clip,
  scissor and uniform binds, shortcut labels and font measurements are cached,
  icon rendering and the bottom game card are lighter, the start prompt uses
  cached frost art, cartridge cards are image-based and cached, hero decode and
  fade work is trimmed, and tab loading no longer destroys in-flight workers on
  the render thread.

## 1.4.2-plus.4 — 2026-12-14

This release is the YouTube Music update: a rebuilt screen, a turning record
disc that shows the song cover, playlists that hold and play the songs saved on
the card, a working game mute, and touch and pad input that reaches every
point.

### Added

- **Playlist picker in YouTube Music.** A touch button on the now-playing
  card opens a playlist list. Tap a playlist (or press A) to put the current
  song into it. The picker also works with the d-pad.
- **Playlist maker in Settings > YouTube Music.** A new "Create playlist" row
  adds a playlist by name. Rename and Remove still work on every saved
  playlist, and each row shows how many songs it holds.
- **Menu sound stays on.** The mute now leaves both SwitchU title IDs alone,
  0100000000001000 (qlaunch slot) and 010000000000FFFF (menu NSP), because a
  console showed the running menu reports the second ID.
- **Game mute now opens the volume service.** The log showed
  `aud:a open failed 0x00004B59`, which is libnx error 2345-0037 (wrong firmware
  version). A sysmodule does not always learn the firmware version, so the
  service reads it from set:sys and sets it before it opens aud:a.
- **Game mute startup fixes.** The service now opens pm:dmnt before aud:a, so
  the log tells whether services work at all. It retries aud:a every two
  seconds and writes the result code on failure. The process handle table grew
  from 64 to 512, because a full table makes the aud:a open fail.
- **Game ID read the Horizon OC way.** The service uses pm:dmnt for the
  application process ID and pminfo for the title ID, and reads the result
  0x20f as "the menu is running", which Horizon OC does. Only that title keeps
  its sound.
- **Every song added to a playlist is kept.** Adding a song now reloads the
  playlist file first, and the writer starts from the file on the card and
  changes only the playlist it owns. An add can no longer replace the songs a
  playlist already held with one song.
- **Left/Right reach the card buttons, and playlists find the downloaded
  files.** Right from the song list enters "Add to playlist", Right again
  reaches "Playlists", and Left comes back. A song added to a playlist now gets
  its YouTube ID from the downloads index, and an older entry without an ID is
  looked up by title and artist when the playlist plays, so it finds the file on
  the card.
- **Touch confirms on the selected row, with no timer.** A tap in a panel or on
  a song row moves the cursor to that row. A tap on the row that already has the
  cursor confirms it, with no time window and no timer state. The header
  download chip is now as wide as the parts it draws, so it has no spare padding.
- **Touch selects first, and every point is on the d-pad.** A tap in a panel
  or on a song row now only moves the cursor to that row; a second tap on the
  same row confirms it, and a drag scrolls the list. The d-pad chain runs from
  the song list to "Add to playlist", "Playlists", the footer loop pill and the
  header download chip, each with a focus ring and an "A" action. The loop pill
  and the header chip use shared rect helpers, so drawing, touch and focus agree.
- **The record disc now turns, and the player card got a polish pass.** The
  disc speed ramps to 2.2 rad/s while sound plays and slows to a stop on pause,
  rotating groove ticks near the rim and the drawn fallback note turn too, so
  the movement shows even without a cover file. The card has a progress ring
  around the disc with a position knob, a round knob on the time bar, a
  breathing status dot, and two soft shadows under the card.
- **YouTube Music consistency and navigation pass.** The card buttons work
  from an empty list too, R3 opens the Playlists panel on a page that is not a
  playlist, Left/Right page every panel, the playlist tools gained "Add current
  song to playlist", every panel shares one row grid and one selected-row style,
  the error and empty states share one block, and the header, column heading and
  rows got hairlines and a faint zebra stripe.
- **The YouTube Music player shows the song cover on a turning record disc.**
  The screen finds the cover in the downloads index (or the `<id>.jpg` next to
  the song) and draws it as a 64-segment disc that turns at about one radian
  per second while music plays and holds when paused. It keeps a rim, a groove
  ring, a fixed sheen and a punched-out centre hole. Left/Right jump eight
  rows, the list scroll eases instead of jumping, and a focused card button
  shows a small "A" key cap.
- **Touch and d-pad reach the YouTube Music buttons.** The menu treated the
  open YouTube Music screen as a panel that owns input, so the screen never got
  a touch event. Touch now reaches it. Down from the last song row moves the
  focus to "Add to playlist" and then "Playlists", A presses the focused
  button, and the focus draws a bright ring.
- **New YouTube Music screen layout.** A header band with the source and the
  player state, a search strip, a two column body (song list and player card),
  cleaner rows with an accent bar, an "SD" chip and a scrollbar, one shared
  modal frame for the four pickers, and a notice line above the footer. All
  touch rects come from the same helpers as the drawing.
- **A "Playlists" button on the YouTube Music player card.** It opens a list of
  the saved playlists: A starts one, X switches its loop on or off, B closes
  it, and a tap works on every row. The "Add to playlist" button now answers a
  tap even when the touch started outside it, and it opens without the music
  service, so a song row can reach a playlist at any time.
- **The YouTube Music screen finds playlists and shows an "Add to playlist"
  button.** Every playlist the player lists, and every playlist page the user
  opens, is remembered and offered in the picker. With no playlist yet, the
  picker opens with "New playlist..." so a song can always reach a playlist.
  The now-playing card button is bigger and carries the full label.
- **Playlists can hold downloaded songs and play from the menu or the
  overlay.** The R3 playlist panel has "Add downloaded song" (the new song goes
  right after the selected row), "Play playlist" and "Loop playlist". A song
  keeps its YouTube ID, so the saved list plays in playlist order. Both players
  show the running playlist name, and a small shared file,
  `sdmc:/config/Switube/running_playlist.json`, carries the name, the loop flag
  and the song IDs. The overlay's Playlists page starts a playlist, shows the
  running one and flips its loop flag. Loop uses repeat-all in the sysmodule.
- **"Mute game audio" toggle in Settings > YouTube Music.** Turn it off to stop
  the game mute at once, with no file change on the SD card. The background
  service then gives the game or homebrew its volume back.
- **Playlist picker in the Switube overlay.** The Now playing page lists the
  saved playlists and adds the current song with one press.
- The menu, Settings and the overlay share one small file,
  `sdmc:/config/Switube/menu_playlists.json`, so a playlist made in Settings
  appears in both pickers. The file is local: YouTube Music's own account
  playlist is not changed, because the sysmodule has no playlist edit command.

### Fixed

- **Game and homebrew audio mutes while YouTube Music plays.**
  The mute now works like sys-tune's per-game volume: the service writes
  volume 0 to the game process every 100 ms while music plays, because a title
  resets its audio volume when its own audio output starts. One write was not
  enough. The title is read with pminfo (pm:dmnt stays as the fallback), the
  SwitchU menu and qlaunch are never muted, and the saved volume comes back
  when the music pauses or a game closes. The mute is also applied within a
  few seconds of boot instead of after 20 seconds. A failed volume read no
  longer stops the mute; it restores to 1.00 in that case. The log names the
  process ID, the saved volume and a failed read or write. The title ID decides
  the mute: only the menu title ID 0100000000001000 keeps its sound, and every
  other title ID is muted, games and homebrew alike. The Album applet is muted
  as well, so homebrew opened from the Album goes quiet like a game.
- **Quick Settings and YouTube Music no longer freeze.** The menu reads song,
  page and capability data from a small background thread. A slow, busy or
  stopped Switube service can no longer stop the menu from drawing, so the home
  menu stays usable.

### Added

- **Playlist settings live in the YouTube Music page.** **Settings → Personal →
  YouTube Music** now shows a **Playlist tools in the player** switch and one
  row for each saved playlist, with **Rename** on Select and **Reset** on ×.
  The page lists the saved song count, and **Clear playlist changes** still
  removes all of them. A rebuild after a rename or reset happens on the next
  frame, so the list never changes under a pressed row.
- **Resume the last YouTube Music song at start.** **Settings → Personal →
  YouTube Music** gains **Resume last song at start**. When it is on, the menu
  plays your last YouTube Music song from the Download library about three
  seconds after it boots, so no network is needed. The menu's own music pauses
  first, and a game that is already suspended is left alone. The last song is
  saved while the music plays, from the YouTube Music screen or the Quick
  Settings card. The option waits for the lock screen or profile picker to close
  before it starts.
- **YouTube Music settings page.** **Settings → Personal** gains a **YouTube
  Music** page. It shows if the music service runs, turns high quality audio on
  or off, opens the YouTube Music screen, and clears the saved playlist names
  and song orders. High quality is saved in the menu config and sent to the
  Switube service each time the screen connects.
- **Rename and reorder playlists in the menu.** On a page that opens from a
  playlist, album or song group, press **R3** for the **Playlist** panel:
  **Rename playlist**, **Move song up**, **Move song down** and **Reset order and
  name**. Songs play by their own page index, so a new order changes only the
  list. Names and orders are saved in
  `sdmc:/config/Switube/menu_playlists.json` and apply again the next time the
  page opens.
- **The game is muted while music plays.** While YouTube Music plays, the
  running game's own volume is set to zero, so the music is clear. The menu
  keeps its sounds: SwitchU, the album and the background service are never
  muted. When the music pauses or stops, or another app comes forward, the
  game's volume is restored to the value it had. This uses the system
  `aud:a` process volume on firmware 11.0.0 and newer (`audout:a` on older
  firmware), so the game's own volume slider does not fight it. Pausing the
  music restores the game volume within a fifth of a second, and the overlay's
  **Stop background playback** pauses first so a game is never left silent.
  The audio service opens on its own thread, so it can never delay the IPC
  that the menu screens wait on.
- **Quick Settings shows YouTube Music.** The music card shows one song with a
  **YouTube Music** tag: the current song, or the last played song when the
  music is paused or stopped. Its play, previous, next, repeat, shuffle and
  seek controls drive the background service. Local music returns when you
  start a local track. Opening YouTube Music from the menu pauses local music.
- **Loop control at the bottom of YouTube Music.** The new footer bar holds the
  loop mode (**off / all / one**) with **L3**, away from the **Download** button
  in the header. The song list also gets a cleaner header, a record disc on the
  now-playing card, and accent dots on section rows.
- **Tesla overlay v0.2.4.** The overlay is the English build and matches this
  release. Copy `Switube.ovl` from the SD package to update it.
- **Download music from YouTube Music.** The song list now has a **Download**
  button: select a song and press **ZL**. Switube saves the audio, the artwork
  and the metadata to `sdmc:/config/Switube/downloads`, so the song plays from
  the SD card with no network. The button shows live progress, and a saved song
  gets a check mark in the list. Press **Y** for the **Downloads** library to
  find and play every saved song; **ZR** opens the queue. The Switube app and
  the Tesla overlay read the same folder, so a song saved in the menu is also
  there.
- **CardsNX shortcut icons.** The nine HOME shortcuts use a matching
  rounded-tile set rebuilt from the [CardsNX](https://github.com/ad3333m/CardsNX)
  icon direction: Album, Mii Editor, Controllers, Sleep, Theme Shop, Settings,
  All Apps, YouTube Music and Discord. Every tile shares one gradient, rim and
  glyph size, so the row reads as one console icon set. Album is a photo again,
  and the old checkerboard power art is gone.
- **Recent games first.** A new toggle under **Settings → Icons & Wallpaper →
  Game order** pins recently opened games to the first cells of **My order**.
  Grid layouts swap only with an icon in the way; Carousel, Flow and Fan move
  recent games to the front of the row and leave each other game in its manual
  order. Gaps, folders and widgets keep their places. A-Z and Recent ignore
  the toggle.
- **Cards and Halo shortcut layouts.** **Settings → Shortcuts** gains a
  **Shortcut layout** picker after CardsNX's Look options. **Row** keeps the
  bare glyphs. **Cards** gives every shortcut a frosted card with its name on a
  plate underneath, like a CardsNX game card. **Halo** adds a soft wash and an
  accent ring around the focused shortcut, and lifts its artwork slightly.

### Changed

- **A pinned refresh rate locks to the display.** Choosing **60 Hz** (or any
  rate that is a whole number of panel refreshes) now waits for the display's
  own vblank. The old path slept a free-running 16.67 ms timer, which slipped
  against the panel clock and dropped one frame every few seconds — the
  stutter felt while scrolling. Rates the panel cannot divide keep the timer.
  A moving row also skips the Frame Tap and memory-inventory SD polls,
  folder-composite GPU uploads and texture retirement, so scroll frames stay
  inside the 16.7 ms budget instead of landing on a finished background job.
  A glide ends by restoring tile detail over two frames — the focused tile
  first — instead of giving every visible tile its captions, glass and shadows
  back on one frame.
- **Bottom HOME card follows the focused game and stays light.** It shows only
  the game's square icon, never the tall poster. While an icon loads, the card
  uses its own square placeholder. Icons load through the All Apps path with a
  console fallback, decode at 128 px, and stay in an eight-icon cache that
  reuses GPU slots. Version metadata is read on the same background loader, so
  the render thread does no SD read when the row stops. Several icon loads may
  finish after a fast scroll without blocking the new title. Fitted title text
  is cached too, so scrolling back over a game does not measure or decode it
  again. The name updates while the row moves.
- **Tile shadow controls reach every game icon.** The depth and strength
  sliders now update HOME, Fan and All Apps immediately. Depth 0 removes the
  normal tile halo, the Fan polygon shadow and the HOME card thumbnail seat.
- **Bottom HOME card polish.** The game name sits on its own line above the
  play-time row, the square thumbnail is the game icon even on poster layouts,
  and the plate uses the shared Opacity setting and panel-shadow strength. The
  card no longer rebuilds its text when the artwork pointer swaps, and version
  reads plus square-icon decodes stay off the frame path.
- **Console settings layout.** Settings now reads like a console menu: four
  groups (**Console**, **Connections**, **Appearance**, **Personal**), category
  icons in the rail, one neutral page surface, a solid focus outline, a
  breadcrumb header, quieter value selectors and section markers. Game options,
  folder options and automatic theme use the same header hierarchy.
- **Frosted Settings backdrop.** Settings and the Theme Shop now soften the
  captured HOME screen behind their glass sheet. The active page reads as the
  front layer instead of competing with sharp tiles and labels behind it.
- **Lighter list chrome.** All Apps reuses its header, footer and focused-title
  strings, and Quick Settings builds playlist folder labels and cover keys with
  the row list. Long lists no longer rebuild the same strings on every frame.
- **Consistent finish across the menu.** Fullscreen Settings and Theme Shop
  pages get a soft top sheen and floor shade, overlay header descriptions line
  up with their titles, and install/update dialogs use the same accent tick and
  caption sizes as the rest of the chrome. Game options, folder options and
  automatic theme use the same header scale. List rows keep one title size and
  ellipsize long names instead of shrinking them, and long tile captions no
  longer split accented characters.
- **Hero backdrop scrolling.** The per-focus SD-card checks are gone from the
  render thread, titles with no hero art hold the last backdrop while you
  sweep instead of flashing the wallpaper, and cached heroes cut in while the
  row moves instead of restarting the long fade at every game.
- **Game order works in every HOME layout.** Carousel, Flow and Fan now apply
  **A-Z** and **Recent** to their game cells while folders and widgets stay
  anchored. Before this, the Game order selector only changed a grid.
- **Focus stays put when order changes.** Rebuilding HOME from Settings no
  longer parks the grid on the first game; the last selected tile keeps focus.
- **Shortcut launches stay open.** A game opened from the shortcut row now
  suspends like a game opened from its tile. Press **X** on the suspended tile
  or on the pinned shortcut to close it. The old shortcut-only auto-close on
  the next HOME return is gone.
- **Pinned shortcut icons load one at a time.** A blank socket fills from the
  streamer when possible, then from one SD read on a later idle frame. The
  cache write runs on the worker pool, and a moving carousel postpones the
  read. Six blocking reads on the HOME return path no longer land in one
  frame.
- **YouTube Music wears the menu theme.** The browser now uses the HOME glass
  panel, theme rim, accent bar, accent pills and rounded cards instead of a
  flat near-black sheet. Song rows are cards, the source and status sit in
  pills, and the playing track has an accent cover tile, progress bar and
  state pill.
- **Discord wears the menu theme.** The panel keeps Discord's layout and
  server rail, but its surfaces, text and accent now come from the active
  theme. It has the same shadow, top sheen, rim and rounded cards as the rest
  of HOME.

### Credits

- Shortcut icon direction and the Discord mark from **CardsNX** by
  **ad3333m** (GPL-3.0), the same project credited for the media and Discord
  reference. The rounded-tile shortcut set is rebuilt for SwitchU Plus. See
  `THIRD_PARTY_NOTICES.md`.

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
