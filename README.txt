================================================================================
 SWITCHU
 A Wii U-style custom HOME menu replacement for Nintendo Switch
 Version 1.4.2-plus.6
 Fork of SwitchU by PoloNX, based on upstream v1.4.2.
 Independently maintained by paparys; not an official upstream release.
================================================================================

SwitchU replaces the Nintendo Switch HOME menu with a Wii U-inspired
interface. It keeps your installed games and folders, adds a theme shop and a
deep set of HOME customization tools, and can be enabled or disabled at boot
with the included manager.

CUSTOM FIRMWARE REQUIRED
SwitchU runs as an Atmosphere HOME-menu override. Read the install steps
before copying anything to your SD card, and back up your SD card first.

Screenshots are in the screenshots/ folder (01-diddy-kong-racing.jpg through
05-kirby-logo.jpg).

CONTENTS
--------
  Install
  First boot
  Using SwitchU
  Fork changes
  Features
  Settings reference
  SwitchU Manager
  Optional MTP
  Data and backups
  Build from source
  Troubleshooting
  Uninstall
  Credits
  License


================================================================================
 INSTALL
================================================================================

Requirements
------------
  * A Nintendo Switch that can boot Atmosphere:
    https://github.com/Atmosphere-NX/Atmosphere
  * A microSD card with enough free space for the menu assets.
  * A way to read and write the SD card from your computer.
  * Internet access only for Theme Shop browsing and Manager update checks.

Fresh install
-------------
  1. Back up your SD card. At minimum, keep a copy of the folders you are
     about to merge into.

  2. Download SwitchU-sd.zip from the latest release:
     https://github.com/paparys/switchu-plus/releases/latest

  3. Extract the archive. A normal release contains:

         atmosphere/
         switch/
         optional/        (only when the release includes optional components)

  4. Copy the CONTENTS of atmosphere/ and switch/ to the ROOT of your SD
     card. Merge them with the folders already there; do not create an extra
     SwitchU/ wrapper folder.

  5. If you want the optional USB MTP feature, also copy
     optional/switchu-mtp/atmosphere/ to the SD root. Otherwise leave
     optional/ alone. See the Optional MTP section below.

  6. Eject the SD card safely, put it back in the console, and boot
     Atmosphere.

  7. SwitchU should now appear instead of the stock HOME menu.

Important installed paths
-------------------------
  atmosphere/contents/0100000000001000/exefs.nsp
      The SwitchU boot sysmodule that overrides the HOME menu.

  switch/SwitchU/
      Menu payload, fonts, sounds, themes, icons and translations.

  switch/SwitchU-Manager/SwitchU-Manager.nro
      Manager app, launched from hbmenu.

  optional/switchu-mtp/
      Optional MTP sysmodule; not installed by default.

NOTE: Do not copy the sd_out folder itself. sd_out is an install tree; its
CONTENTS belong at the SD card root.

If SwitchU does not appear
--------------------------
  1. Make sure Atmosphere boots normally without SwitchU.

  2. Open the homebrew menu (hbmenu) and launch SwitchU Manager from
     switch/SwitchU-Manager/SwitchU-Manager.nro.

  3. Choose Enable SwitchU, confirm, and select Restart now.

  4. If Manager reports a missing or conflicting override, re-copy the
     atmosphere/contents/0100000000001000/ folder from the release and try
     again.


================================================================================
 FIRST BOOT
================================================================================

On the first launch, SwitchU shows a short tutorial explaining navigation.
After that, the HOME menu opens with your installed games, folders and
sidebar shortcuts.

The initial configuration is created automatically under sdmc:/config/SwitchU/.
Keep that folder when updating if you want to preserve your settings. Built-in
themes and menu assets live under sdmc:/switch/SwitchU/; user themes, icon
packs and music are stored on the SD card.


================================================================================
 USING SWITCHU
================================================================================

  * D-pad / left stick moves focus.
  * A selects or opens.
  * B goes back or closes an overlay.
  * + on a game opens its per-game options.
  * Touch works throughout the UI, including scrolling and sliders.
  * Hand pointer (on by default) follows controller tilt or the right stick.
    Each connected controller gets its own hand, up to four; hover a tile or
    shortcut and press A to open it. Turn it off under Settings > Appearance >
    Hand pointer.
  * Minus cycles the HOME layouts. On an empty HOME page, hold Minus to
    remove that page.
  * In All Apps, A launches, X opens game options, Y opens the sort and
    favourites menu, L/R change pages, and B closes the screen.
  * Search is a field in the Carousel shortcut strip. Type part of a game
    name, then pick a result to jump to its HOME tile.
  * Minus or Change View cycles Carousel, Shelf (5x2), Showcase (3x2),
    Poster Wall (6x2), Deck (3x2 wide), Cover (2x2), Metro (4x3), Grid (5x3),
    Flow (poster coverflow), Fan (center stage), List (rows), Switch, Wii U and
    Wii (channels). Inside a folder it toggles the folder's grid and single-row
    views.
  * Quick Settings opens from the battery widget and provides brightness,
    volume, network, music and power controls.
  * Theme Shop in the sidebar opens the installed and community theme store.
  * Settings in the sidebar opens the full settings app.
  * Sleep and the power menu are available from the sidebar and Quick
    Settings.


================================================================================
 FORK CHANGES
================================================================================

This fork is SwitchU Plus, based on upstream SwitchU v1.4.2.

This release (1.4.2-plus.6, 2026-12-24)
---------------------------------------
  * Wii U HOME layout: glossy white square tiles with inset art, cyan page dots
    with a sliding active pill, frosted page arrows with touch and edge paging,
    a white game-name bubble, a white profile card with an orange HOME badge, a
    bottom row of bare shortcuts and a pale wall. Folders use white glass tiles
    with a 3x3 preview, and the focused tile turns aqua with a white Start
    strip. Wii U icons per row (3-6) and Wii U rows (2-4) set the wall
    separately from the normal grid size. A glossy white top-right battery shows
    aqua cells, percentage and a charging bolt, and stays clear of the dots.
    The menu clock is always hidden in the Wii U layout.
  * Wii (channels) layout: a 4x3 wall of wide 16:9 channels with peeking side
    columns, glossy channel frames, a curved Wii bottom bar with the Wii button,
    SD card, clock and date, mail and page arrows, a top shortcut row and a
    light Wii wall.
  * Hand pointer: Settings > Appearance > Hand pointer shows a Wii-style hand
    on HOME for up to four controllers. Aim with controller tilt or the right
    stick, hover a tile or shortcut and press A to open it. Players 2-4 get
    coloured, numbered hands.
  * Korean language support: complete Korean text for the menu and SwitchU
    Manager, a Korean 2-beolsik on-screen keyboard with live Hangul composition
    and a Won key, and shared system font fallbacks for Korean and other CJK
    text in the menu, tutorial and Manager.
  * Wii U and Wii polish: both layouts use their own backgrounds and chrome,
    hide the generic cursor ring, title capsule, play-time badge and action
    hints, and animate selection and page slides smoothly.
  * Layout, artwork and fixes: automatic sort moves every game and folder,
    empty pages and folders are trimmed, animated wallpapers survive layout
    changes, wide SteamGridDB searches fetch more resolutions, hero crossfades
    no longer flash, cartridge focus rings fit the card, and Wii U arrow or
    extra-controller pointer touches no longer open the wrong tile.

Previous release (1.4.2-plus.5, 2026-12-22)
-------------------------------------------
  * Switch HOME layout: one row of square tiles with empty placeholders,
    Switch-style top/bottom chrome, round shortcut buttons without labels, a
    white focus ring and the game name over the focused tile. Backgrounds work;
    tile movement/sizing/spacing, presets, All Apps, Game Card and shortcut-bar
    options grey out; Settings uses Switch-style System Settings chrome.
  * Cartridge icons: official-style Switch game cards with fitted art, the
    Nintendo Switch label and no title text. Greyed out while poster artwork is
    on, scales up to four times larger, and works in Flow, Fan and Switch.
  * Launch animations: Cartridge Flip turns the card over; Cartridge Insert pops
    a Switch console in, slides the card into the top-right slot, shows the icon
    on insert and plays a Switch-style click. Both are greyed out without
    cartridge icons.
  * Wii U menu sounds and song toast: navigation, confirm, tab, toggle, volume
    and launch sounds have Wii U-style clips and variation; the white song toast
    slides in at the top left with a turning disc cover and holds for 3 seconds.
  * YouTube Music and Discord can be disabled in Settings; they hide their
    shortcuts and stop their services and network work. A warning shows when
    both are on. YouTube Music has a cleaner player, fixed Discover/downloads,
    correct song order and lower RAM use.
  * Storage can delete games without names (corrupted forwarders). Game Options
    can pick a custom icon file from the SD card. SteamGridDB scans every
    artwork kind and mixes all portrait poster resolutions that fit 2:3.
  * Settings is regrouped into Console, Connections, Appearance and Personal
    with clearer tab names. The focused icon has a white frosted start prompt
    that follows the tile, and time played is text-only at the top right. RAM
    use is lower, scrolling is smoother, dark-theme text is white, and the
    daemon force-closes a stuck game when HOME cannot take over.

Previous release (1.4.2-plus.4, 2026-12-14)
-------------------------------------------
  * The YouTube Music screen is rebuilt: a header band with the source and the
    player state, a search strip, a two column body with the song list and the
    player card, 46 px rows with an accent bar, an SD chip and a scrollbar, one
    shared modal frame for the four pickers, and a notice line above the
    footer. Error and empty pages share one block, and long lists have
    hairlines and a faint zebra stripe.
  * The song cover turns on a record disc. The card finds the cover in the
    downloads index or in the <id>.jpg next to the song, draws it as a
    64-segment disc, ramps to 2.2 rad/s while sound plays and slows to a stop
    on pause. Groove ticks turn with it, and a fixed sheen, a rim and a punched
    centre hole keep the record look. The card adds a progress ring with a
    position knob, a knob on the time bar and a breathing status dot.
  * Touch and the pad reach every point. A tap moves the cursor to the row you
    touch, and a tap on the row that already has the cursor confirms it, so one
    tap never jumps a step. The pad chain runs from the song list to Add to
    playlist, Playlists, the footer loop pill and the header download chip;
    Left and Right walk the two card buttons; every stop shows a focus ring.
  * Playlists hold downloaded songs and play them. The add button, the picker
    and the R3 tools save into sdmc:/config/Switube/menu_playlists.json. A song
    keeps its YouTube ID from the downloads index, an older entry is looked up
    by title and artist at play time, and the Playlists panel starts a
    playlist, flips its loop flag and shows every saved song. An add reloads
    the file first, so it never replaces the songs the playlist already held.
  * The game goes quiet while YouTube Music plays. The service reads the game
    title ID the way Horizon OC does, writes volume 0 every 100 ms, and never
    mutes the two SwitchU title IDs. Settings > YouTube Music gains a Mute game
    audio switch.
  * Settings > YouTube Music gains playlist tools: create, rename, reset and
    clear saved playlists, the saved song count, a switch for the R3 playlist
    tools, and Resume last song at start.

Older release (1.4.2-plus.3, 2026-12-07)
-----------------------------------------
  * Fan HOME layout: the focused game sits large and upright in the center,
    with two angled neighbours either side stepping down into a shallow arc
    and the rest dissolving outwards. Fan follows the single-row poster
    setting and uses the same 2:3 SteamGridDB posters by default; Force poster
    cards in Fan layout also forces posters when single-row poster artwork is
    off. Turn both poster options off for square cards. Games, folders and widgets
    all take the same turned silhouette. Minus or Change View cycles to it
    with the other layouts.
  * Launch Animations settings: choose Zoom, Fade, Slide or Pulse for a cold
    launch, then tune animation speed (50-150%), motion amount (0-100%) and
    fade-to-black time (80-800 ms). Resuming a suspended game keeps its short
    black fade.
  * Expanded animated background gradients: nine styles (Sweep, Hoops, Dots,
    Curves, Lines, Splotches, Spiral, PS3 and Mesh), one to five gradient
    colors, a main background color and strength, and per-style speed,
    strength, scale, detail, closeness and variation. The animation keeps
    moving while the carousel scrolls.
  * Adjustable floating specks: density, drift speed, a 25-200% size slider,
    direction (Up, Down, Left, Right or Random), random size and random glow
    toggles. Random headings are sideways or diagonal, never straight up or
    down, and the global size still preserves the random size variation.
  * Expanded colour pickers: the shared accent, gradient, opacity and
    highlight palettes now offer 32 colours (up from 9), and folders offer 32
    (up from 8). Original indexes are preserved, so saved settings, themes and
    folders keep their colours; new folders start with the original eight.
  * YouTube Music and Discord: the sidebar opens Switube's online Discover
    feed with YouTube Music search and playback, or the saved Downloads
    library; the bundled sysmodule keeps music playing in the background. The
    Discord panel adds QR sign-in, DMs, servers, channels, message history and
    replies.

  The Manager in plus.2 still checks upstream SwitchU, so install plus.3
  manually once. Manager builds from plus.3 onward check this fork and include
  the Switube app, overlay and sysmodule in updates.

Previous update (1.4.2-plus.2)
------------------------------
  * Bottom game card with the focused game's cover, play time, version and
    Play/options actions. It follows the shortcut bar's moving gradient, stays
    put while focus visits the shortcuts or HUD, and is inspired by CardsNX
    by ad3333m (github.com/ad3333m/CardsNX). Toggle it in Style > Home card.
  * Ten HOME layouts: Carousel, Shelf, Showcase, Poster Wall, Deck, Cover,
    Metro, Grid, Flow (poster coverflow) and List. Minus or Change View cycles
    them; All Apps remains in the sidebar.
  * Refresh Rate target in Display settings (Auto, 60, 70, 72, 75, 90, 100 or
    120 Hz), with frame-rate-independent navigation repeat timing.
  * The bottom card no longer lets carousel covers overlap it and no longer
    rebuilds its text on every crossed tile while the row moves.

Compared with the v1.4.0 base the fork started from:

Added
-----
  * All Apps screen with a configurable grid, A-Z / Recently played /
    Favourites sorting, favourite toggling, playtime and page controls.
  * Game search in the Carousel shortcut strip, with a result list that
    jumps focus to the matching HOME tile.
  * Playtime tracking (sdmc:/config/SwitchU/playtime.json) and Recent game
    ordering.
  * Eleven HOME layouts: Carousel, Shelf (5x2), Showcase (3x2), Poster Wall
    (6x2), Deck, Cover, Metro, Grid, Flow (poster coverflow), Fan (center
    stage, with games, folders and widgets turning together on the arc)
    and List.
  * Local wallpapers, including a preview-before-apply picker, an
    animated-wallpaper toggle and a 5-30 fps cap.
  * Style settings tab, including chrome, focus, title capsule, top bar,
    bottom game-card toggle, wallpaper and motion controls plus three Look
    presets.
  * All Apps grid controls in Icons & Wallpaper: 3-8 columns and 2-5 rows.
  * Frame Tap-aware memory handling when a connected viewer needs capture
    headroom.
  * Windows build recipe (build_windows.sh).
  * Shared chrome, focus, text-fitting and keycap helpers plus a frame
    profiler (internal rendering changes).

Changed
-------
  * Minus or Change View now cycles the eleven HOME layouts instead of
    switching only between grid and single-row. All Apps remains in the
    sidebar.
  * The sidebar exposes seven applet shortcuts, including All Apps.
  * Game order offers My order, A-Z and Recent. Recent games first pins
    recently opened games to the first icons without moving the rest of a
    hand-made layout.
  * Layout presets and All Apps grid controls sit at the bottom of Icons &
    Wallpaper instead of separate rail entries.

Removed or retired
------------------
  * On-screen page-arrow controls and their left/right arrow assets; D-pad,
    ZL/ZR, All Apps L/R and touch swipes still page through the library.
  * The standalone Opacity tab; panel appearance is now controlled from
    Style, and the old opacity colour/solid controls are no longer exposed.
  * The standalone All Apps and Layout presets rail entries. Their controls
    remain at the bottom of Icons & Wallpaper.
  * Unused Theme Shop loading GIF/WebP art, the default leaf icon, the
    page-arrow icons and the liquid-glass shader. Panels now use themed
    translucent or flat plates.

Everything else from upstream v1.4.2 remains, including Theme Shop, folders,
SteamGridDB artwork, Manager, MTP, themes, music and accessibility.


================================================================================
 FEATURES
================================================================================

A complete HOME-menu replacement
-------------------------------
  * Runs as an Atmosphere qlaunch override, so it becomes the HOME menu rather
    than a separate app.
  * Wii U-inspired focus movement, tile depth, page transitions and launch
    animations.
  * Optional bottom game card with the focused game's cover, play time,
    version and Play/options actions, inspired by CardsNX.
  * Eleven HOME layouts: Carousel (single row), Shelf (5x2), Showcase (3x2),
    Poster Wall (6x2), Deck (wide cards), Cover (large covers), Metro (wide
    live tiles), Grid (5x3), Flow (poster coverflow), Fan (center stage,
    2:3 posters by default or square when poster artwork is off) and List
    (full-width rows),
    with an animated switch between them.
  * Page and row navigation designed for both controllers and touch.
  * Multiple user profiles, each with their own saved settings, plus an
    optional default profile.
  * First-run tutorial and per-user lock-screen support.
  * Original Nintendo HOME menu can be restored at any time from Manager.

Game library
------------
  * Shows installed games, game cards and folders on HOME.
  * All Apps lists the installed applications in a paged grid, opened from
    the sidebar:
      - Sort by A-Z, Recently played or Favourites with Y.
      - Add or remove the focused app from Favourites from the same menu.
      - Launch with A, open game options with X, and page with L/R.
      - HOME tiles show accumulated playtime; the All Apps metadata strip
        shows playtime and whether the app has been played.
      - Grid size is configurable from Icons & Wallpaper: 3-8 columns and
        2-5 rows.
  * Search games from the field in the Carousel shortcut strip. Results are
    matched against installed game names; choosing one jumps focus to that
    game on HOME.
  * Game order can be My order, A-Z or Recent. Recent uses the last time each
    game was opened. It applies to grid and single-row layouts. With My order,
    Recent games first pins recent games to the front of every HOME layout and
    leaves the other games in your manual order.
  * Playtime is tracked per title, shown on HOME tiles and in All Apps, and
    stored in sdmc:/config/SwitchU/playtime.json.
  * Per-game tiles can be rearranged by moving them on the HOME menu.
  * Tile sizes: 1x1, 2x1, 4x2, 2x2 and 2x3, including tall poster tiles.

  * Per-game options panel, opened with +:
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

  * Game-card software is shown correctly and cannot be uninstalled from the
    console through the delete action.

Folders
-------
  * Wii U-style folders with an opening animation and an icon preview of their
    contents.
  * Create, rename and organize folders, and move games in or out.
  * Folder options include color, tile size, cover behavior, default view and
    whether the folder shows its cover.
  * Folders work in both the grid and single-row views.
  * Folder layout changes are kept separate from the main HOME view.

Sidebar and shortcuts
---------------------
  * Dedicated applet shortcuts for Album, Mii Editor, All Apps, Settings,
    YouTube Music, Controllers, Theme Shop, Discord and Sleep.
  * In the Carousel layout, the shortcut strip also includes the game search
    field.
  * Up to six pinned game shortcuts in the HOME sidebar. A game opened from a
    shortcut suspends like a tile game; press X on the tile or the shortcut to
    close it.
  * Each pinned game can be assigned to the left or right side of the shortcut
    area.
  * Shortcut size, position, single-strip background, moving gradient and
    vertical offset are adjustable.
  * Shortcut layout offers CardsNX's card presentation: Row (bare glyphs),
    Cards (a frosted card with the name) and Halo (a focus halo and lifted
    artwork).
  * The shortcut glyphs use a matching rounded-tile set rebuilt from the
    CardsNX icon direction.
  * Shortcuts and game tiles use the same visual language but have independent
    sizing controls.

YouTube Music and Discord
-------------------------
  * YouTube Music opens from the sidebar and controls the background Switube
    player. It starts on the online Discover feed, searches YouTube Music for
    songs, opens recommendation shelves and plays any track. Y switches to the
    saved Downloads library. Playback continues while the menu or a game is
    in front.
  * Online search and discovery use the anonymous YouTube Music catalog; no
    account or API key is needed. Use the bundled Switube app to download
    tracks for offline play; they appear under Y -> Downloads.
  * Discord opens CardsNX's SwitchCord-derived panel: QR sign-in, DMs,
    servers, channels, message history and replies.
  * The SD package includes switch/Switube/Switube.nro, its overlay and the
    atmosphere/contents/4200000000535755 sysmodule with its boot flag. Reboot
    after installing so the service registers; no YouTube API key or account
    is needed.
  * Discord credentials live in sdmc:/config/SwitchU/discord.json.

SteamGridDB artwork
-------------------
  * Optional SteamGridDB integration for game artwork.
  * Per-game Hero, Logo, Poster, Poster wide and Replacement icon artwork.
  * Supports searching for missing artwork across the library.
  * Separate display options for grid, single-row and folder views.
  * Poster artwork can be enabled specifically for the Carousel layout, with
    a matching logo overlay.
  * Landscape artwork aspect preferences for 16:9 and 4:3 sources.
  * API key is configured in Settings > SteamGridDB.

Theme Shop
----------
Open Theme Shop from the sidebar to browse and manage visual themes.

  Themes tab:
    * Installed themes and a community catalog.
    * Download, install, apply and remove themes.
    * Themes can include backgrounds, chrome, sounds, icons and lock-screen
      assets.

  Icons tab:
    * Browse and install icon packs.
    * Icon Shop for community icon packs.
    * Icon tint studio with Atmos, Flatten, Grayscale and custom tint options.

  Sounds tab:
    * Menu music toggle.
    * Music and SFX volume.
    * Theme-music override, playlist inclusion and play-on-apply behavior.

  Interface tab:
    * Sort large tiles when the current HOME layout supports them.
    * Adaptive icon contrast.
    * Theme icon override.
    * Action-hint style.
    * Automatic Theme scheduling.
    * Cursor movement and page transition (Translate or Teleport).

  Lock Screen tab:
    * Theme-provided lock-screen art and clock.
    * Clock font selection.
    * Lock transition style and zoom/wipe directions.

Theme Shop browsing and downloads require a network connection. Installed
themes and icon packs are kept on the SD card.

Personalization
---------------
  * Home layouts: Carousel, Shelf, Showcase, Poster Wall, Deck, Cover,
    Metro, Grid, Flow, Fan, List, Switch, Wii U and Wii (channels). Minus or
    Change View cycles them; folders keep their own grid/single-row layout.
  * Home card: show or hide the focused game's bottom card in Style. Its card
    design is inspired by CardsNX by ad3333m.
  * Icons & Wallpaper: game order, HOME layout, icon corners, corner
    roundness, icon size, spacing, vignette, highlight and horizontal nudges.
    The bottom of the tab contains three save/load layout preset slots, a
    reset action, and All Apps grid columns and rows.
  * Backgrounds: preview and pick a local wallpaper, toggle animated
    playback, cap it from 5 to 30 fps; choose an always-moving animated
    gradient with nine styles (including PS3 and Mesh), one to five colours,
    a main background colour and per-style tuning; adjust speck density,
    drift speed, size, direction and random size/glow; and tune per-game
    background resolution, blur, fade-in, slow drift, drift speed and shapes.
  * Launch Animations: pick Zoom, Fade, Slide or Pulse for a cold launch and
    tune speed, motion amount and fade-to-black time.
  * Style: panel tint mix, border and rim, panel grain and shadow; focus ring
    thickness, glow, lift and overshoot; title-capsule text scale, corner
    style and strength; top-bar gap and clock/date/battery/profile
    visibility; bottom game-card visibility; wallpaper soften, saturation,
    sharpness, vibrance, noise and tint; page slide timing; and three Look
    presets.
  * Carousel settings: scroll speed, icon shrink, carousel fade-out, vertical
    position and motion preset.
  * Display: brightness, TV output and the docked layout, with its own icon
    and shortcut sizes and carousel position; both docked and handheld render
    at 720p.
  * Screen treatment: menu roundness, screen dim, corner vignette, tile
    shadow depth and strength, action hints, clock position, game-name
    visibility and title position.
  * Shortcuts: shortcut size, position, single-strip background, moving
    gradient colours, top-edge connection and vertical nudge.
  * Lock Screen: require a per-user D-pad code, choose the user, set the code
    step and configure unlock behavior.

Quick Settings and music
------------------------
  * Brightness slider.
  * BGM and SFX volume sliders.
  * Airplane-mode and Wi-Fi toggles.
  * Music player with now-playing information, album art and progress.
  * Previous, play/pause, next, shuffle and repeat controls.
  * Playlist view with track selection, reordering and album folders.
  * Seek and full-screen cover view.
  * Power actions: Lock, Sleep, Reboot and Shut down.
  * Battery and charging status.

User music is read from sdmc:/switch/SwitchU/music/.

System settings and maintenance
-------------------------------
  * System information: firmware, custom firmware, emuNAND, console nickname,
    serial number and battery lot.
  * Date and time, including a 12-hour clock option.
  * USB 3.0, UI language, region, auto-update and error-reporting settings.
  * Display: brightness, auto-brightness, burn-in reduction, TV resolution,
    HDMI RGB range, TV screen size and album storage.
  * Audio: speaker auto-mute, headphone warning and TV audio output.
  * Internet: Wi-Fi status and toggle, IP/MAC/DNS details and auto app
    download.
  * Controllers: input test, grip/order pairing, button remapping, vibration,
    USB wired communication and NFC/amiibo.
  * Bluetooth: paired devices, discovery and Bluetooth/AFH settings.
  * Sleep: power actions, handheld and docked auto-sleep, media sleep and wake
    on power-state change.
  * Storage: system and SD-card usage, installed-game summary and software
    uninstall.
  * Hidden Games: see and restore games hidden from HOME.
  * About: version, author, license and source link.

Accessibility and language support
----------------------------------
  * Voice guidance with adjustable speech rate.
  * Spoken action hints.
  * Optional spoken location on every focus change.
  * Spoken position and context.
  * Eight UI languages: English, German, Spanish, French, Italian, Dutch,
    Portuguese (Brazil) and Russian.
  * Controller and touch input throughout the interface.


================================================================================
 SETTINGS REFERENCE
================================================================================

System
  Firmware/CFW information, date and time, 12-hour clock, USB 3.0, battery lot,
  UI language, region, auto-update and error reporting.

Display
  Brightness, auto-brightness, burn-in reduction, TV resolution, HDMI RGB
  range, TV screen size, album storage and UI wireframe. Also includes Docked
  mode: icon/shortcut sizes and carousel position, with both output modes at
  720p.

Audio
  Speaker auto-mute, headphone volume warning and TV audio output.

Internet
  Wi-Fi status and toggle, IP/MAC/DNS information and automatic app downloads.

Controllers
  Input test, controller pairing, button remapping, vibration, USB wired
  communication and NFC/amiibo.

Bluetooth
  Paired devices, device discovery, Bluetooth and AFH.

Sleep
  Power actions, handheld/docked auto-sleep, media sleep and wake behavior.

Storage
  System and SD-card usage, installed-game details and uninstall.

SteamGridDB
  Enable artwork, grid/single-row/folder display, poster/logo options, API key
  and missing-artwork scan.

About
  SwitchU version, author, license, source code and acknowledgements.

Backgrounds
  Preview-before-apply wallpaper picker (PNG, JPEG, WebP, GIF,
  Motion-JPEG MP4/MOV/M4V), animated-wallpaper toggle and 5-30 fps cap;
  animated gradient with nine styles, one to five colours, main-colour strength
  and per-style tuning; floating specks with density, speed, size, direction
  and random size/glow; per-game background resolution, blur, fade-in, drift,
  drift speed and shapes.

Launch Animations
  Cold-launch transition (Zoom/Fade/Slide/Pulse/Cartridge Flip/Cartridge
  Insert), animation speed, motion amount and fade-to-black time.

Icons & Wallpaper
  Game order (My order/A-Z/Recent), Recent games first, HOME layout (Carousel/Shelf/Showcase/
  Poster Wall/Deck/Cover/Metro/Grid/Flow/Fan/List/Switch/Wii U/Wii), icon corners, roundness, size,
  spacing, vignette, highlight
  and nudges; three layout preset slots with reset; All Apps columns (3-8)
  and rows (2-5).

Carousel settings
  Scroll speed, icon shrink, fade-out, vertical position and motion preset.

Screen treatment
  Menu roundness, screen dim, vignette, tile shadow, action hints, clock
  position, game-name visibility and title position.

Style
  Panel tint, border/rim, grain and shadow; focus ring, glow, lift and
  overshoot; title capsule; top bar; Home card; wallpaper soften/saturation/
  sharpness/vibrance/noise/tint; page slide; three Look presets.

Shortcuts
  Shortcut size, position, single-strip background, moving gradient colours,
  top-edge connection and vertical nudge.

Hidden Games
  Restore games hidden from HOME.

Lock Screen
  Per-user D-pad lock code and unlock behavior.

Accessibility
  Voice guidance, language, speech rate, spoken hints, context and position.


================================================================================
 SWITCHU MANAGER
================================================================================

SwitchU-Manager.nro is installed at
switch/SwitchU-Manager/SwitchU-Manager.nro and is launched from hbmenu.

Manager can:

  * Show whether SwitchU is enabled or disabled for the next boot.
  * Enable SwitchU or Disable SwitchU. The change takes effect after a
    restart.
  * Check for updates, download the latest GitHub release and install it.
  * Restart now after a change.
  * Report a missing or conflicting override instead of changing files
    blindly.

Updates preserve your settings, themes and other user data. If an update
installs successfully, restart when prompted.

From 1.4.2-plus.3 onward, Manager checks the paparys/switchu-plus feed and
installs the bundled Switube service with an update. The Manager included in
1.4.2-plus.2 still checks upstream SwitchU; users on that build must install
plus.3 manually once.


================================================================================
 OPTIONAL MTP
================================================================================

The release can include a separate MTP sysmodule under optional/switchu-mtp/.
It lets a PC mount the SD card over USB while SwitchU HOME is open.

To install it, copy:

    optional/switchu-mtp/atmosphere/contents/01000000000008FE/

to the same path on the SD card, then reboot. SwitchU writes
sdmc:/config/SwitchU/mtp_enable while the menu is running and removes it when
the menu exits, so USB is released for games.

To remove it, delete atmosphere/contents/01000000000008FE/ and reboot. MTP is
optional and is not required for SwitchU itself. The optional component uses
Atmosphere haze and is licensed separately under GPLv2.


================================================================================
 DATA AND BACKUPS
================================================================================

SwitchU keeps its files in two places:

  sdmc:/switch/SwitchU/
      Menu payload, fonts, sounds, translations, built-in themes, icon packs
      and user music.

  sdmc:/config/SwitchU/
      Settings, per-user profiles, logs, update staging and runtime state.

Local wallpapers live in sdmc:/config/SwitchU/wallpapers/.

Useful files inside config/SwitchU/ include:

  settings.json
      Global settings.

  users/<uid>.json
      Per-user settings.

  playtime.json
      Accumulated per-title playtime used by tiles, All Apps and Recent
      ordering.

  manager.log
      Manager/update log.

  update/
      Temporary update download and staging area.

  wallpapers/
      Local wallpaper files.

To back up your setup, copy sdmc:/config/SwitchU/ and the theme, icon and music
folders under sdmc:/switch/SwitchU/. Do not copy the update/ staging folder
while an update is in progress.


================================================================================
 BUILD FROM SOURCE
================================================================================

Requirements
------------
  * devkitPro with the Switch toolchain:
    https://devkitpro.org/wiki/Getting_Started
  * Xmake:
    https://xmake.io/
  * Git, with submodules available.

Clone
-----
    git clone --recursive https://github.com/paparys/switchu-plus
    cd switchu-plus

If you cloned without --recursive:

    git submodule update --init --recursive

Build the production menu
-------------------------
    xmake f -p cross --toolchain=devkita64 --homebrew=n --backend=deko3d
    xmake

This builds the menu NSP, daemon, optional MTP sysmodule and the Manager NRO.
Build outputs are placed under build/cross/.

To create an SD-card install tree:

    xmake install -o sd_out

The resulting sd_out/atmosphere and sd_out/switch folders can be copied to the
SD card root in the same way as a release.


Build on Windows (Git Bash)
---------------------------
The fork includes build_windows.sh for Git Bash with the devkitPro MSYS2
installation:

    ./build_windows.sh
    HOMEBREW=y ./build_windows.sh
    ./build_windows.sh clean

The script expects xmake's dev channel (3.1.2+dev), devkitPro under
msys64/opt/devkitpro, and uam on PATH. Set XMAKE or DEVKITPRO if they are
installed elsewhere.


Build a standalone homebrew NRO
-------------------------------
For UI testing without installing the HOME override:

    xmake f -p cross --toolchain=devkita64 --homebrew=y --backend=deko3d
    xmake

The homebrew build is a test target. It does not replace the HOME menu.

Clean
-----
    xmake clean


================================================================================
 TROUBLESHOOTING
================================================================================

The stock HOME menu still appears
---------------------------------
  * Open SwitchU Manager from hbmenu and confirm SwitchU is enabled.
  * Check that atmosphere/contents/0100000000001000/exefs.nsp exists and is
    not named exefs.nsp.disabled.
  * Re-copy the atmosphere and switch folders from the release, then reboot.
  * Confirm Atmosphere itself is loading before troubleshooting SwitchU.

SwitchU Manager is missing from hbmenu
--------------------------------------
Check that switch/SwitchU-Manager/SwitchU-Manager.nro was copied to the SD
card. If you copied sd_out as a folder, move its contents to the SD root
instead.

Theme Shop or updates fail
--------------------------
  * Theme Shop browsing and Manager update checks need a working internet
    connection.
  * Check sdmc:/config/SwitchU/manager.log for Manager update errors.
  * If the catalog is temporarily unreachable, installed themes and settings
    still work.

SteamGridDB artwork does not load
---------------------------------
  * Add a valid API key in Settings > SteamGridDB.
  * Make sure the artwork toggles for the current view are enabled.
  * Run the missing-artwork scan from the SteamGridDB settings tab.

Wallpaper does not appear
-------------------------
  * Put files in sdmc:/config/SwitchU/wallpapers/; the picker creates the
    folder when it is missing.
  * Supported formats are PNG, JPEG, WebP, GIF and Motion-JPEG MP4, MOV or
    M4V.
  * PNG and JPEG stills always display. For animated files, enable Animate
    wallpapers in Backgrounds and raise Animation frame rate if needed.
  * Reopen the picker and apply the wallpaper again after moving or replacing
    a file.

MTP does not appear on my PC
----------------------------
  * MTP is optional and is not installed by copying only atmosphere and
    switch.
  * Copy optional/switchu-mtp/atmosphere/ to the SD root and reboot.
  * The MTP server is active only while SwitchU HOME is open; games release
    USB when they start.

I need to get back to the stock HOME menu quickly
------------------------------------------------
Launch SwitchU Manager, choose Disable SwitchU, confirm, and restart. You can
re-enable it later without reinstalling.


================================================================================
 UNINSTALL
================================================================================

  1. Launch SwitchU Manager and choose Disable SwitchU.
  2. Restart the console and confirm the stock HOME menu appears.
  3. Delete the following from the SD card:

         atmosphere/contents/0100000000001000/   (SwitchU override)
         switch/SwitchU/                          (menu assets and user content)
         switch/SwitchU-Manager/                  (Manager)
         atmosphere/contents/01000000000008FE/    (only if you installed MTP)
         config/SwitchU/                          (optional: settings and logs)

  4. Reboot.

Deleting config/SwitchU/ is optional. Keep it if you plan to reinstall and want
your settings back.

If Manager is unavailable, the manual fallback is to rename
atmosphere/contents/0100000000001000/exefs.nsp to exefs.nsp.disabled and
reboot. Manager is safer because it verifies the change and can roll it back.


================================================================================
 CREDITS
================================================================================

SwitchU was created by PoloNX. This fork preserves that credit and the
upstream project's licensing.

  * PoloNX - original SwitchU project, design and implementation.
  * Xortroll - help and inspiration from uLaunch.
  * Atmosphere - custom firmware and the optional haze MTP implementation.
  * bshurikan, TomasUribe and Jul879n - significant upstream contributions to
    SwitchU 1.4.0, including Frame Tap support and the Lock Screen prototype.
  * Everyone who contributed themes, translations, artwork and bug reports to
    the upstream project.
  * paparys - maintenance of this fork and fork-specific UI, cleanup and build
    changes.
  * ad3333m - CardsNX (github.com/ad3333m/CardsNX), the box-art card HOME
    design that inspired the bottom game card, the HomeNX Discord panel, the
    media-player reference, the Cards / Halo shortcut layouts and the shortcut
    icon artwork.
  * Cyan - credited by CardsNX for the lock screen, Discord token sign-in, the
    music player and RAM fixes; the Discord sign-in and music-player reference
    used here derive from that work.
  * dl3g0 - Switube (github.com/dl3g0/Switube), the YouTube Music engine and
    background player.
  * vbe0201 and SwitchCord contributors - the Discord client protocol code.
  * DomazinUS - Switify (github.com/DomazinUS/Switify), whose overlay UI design
    inspired Switube's presentation.
  * BitChord - the search, filter and browse reference used by Switube.
  * Yao Yuan and yyjson contributors - yyjson (MIT), used for Discord JSON.
  * Project Nayuki - QR Code generator (MIT), used for Discord QR sign-in.


================================================================================
 LICENSE
================================================================================

SwitchU is licensed under the GNU General Public License v3.0. See the LICENSE
file or https://github.com/paparys/switchu-plus/blob/master/LICENSE for the
full text.

The optional MTP component vendors Atmosphere haze and is distributed under
GPLv2; see its own license and headers for details.
