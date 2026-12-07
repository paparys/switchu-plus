# Third-party notices

SwitchU Plus is licensed under GPL-3.0-or-later. The following components are
included in, linked with, or shipped alongside the menu. Their own licenses
continue to apply.

## Switube

- Upstream: https://github.com/dl3g0/Switube
- Copyright: Switube contributors, led by dl3g0.
- License: GNU General Public License v3.0 or later.
- Shipped: `switch/Switube/Switube.nro`, `switch/.overlays/Switube.ovl` and
  `atmosphere/contents/4200000000535755/` (background player sysmodule).
- Used by: the in-menu **YouTube Music** browser through Switube's documented
  IPC protocol (`projects/menu/src/switube`).
- Switube's own notices credit **Switify** by DomazinUS for the overlay UI
  design and **BitChord** for the search, filter and browse reference. Its
  bundled Borealis (Apache-2.0) and libultrahand/libtesla (GPL-2.0-only)
  components retain their own notices in `switch/Switube/THIRD_PARTY_NOTICES.md`.

## SwitchCord and the HomeNX Discord panel

- Upstream: https://github.com/vbe0201/switchcord
- HomeNX panel: https://github.com/ad3333m/CardsNX (`projects/menu/src/discord`,
  `social/DiscordService`, `widgets/DiscordPanel`)
- Copyright: SwitchCord contributors and ad3333m.
- License: GNU General Public License v3.0 or later.
- Used by: the in-menu **Discord** client (`projects/menu/src/discord`,
  `projects/menu/src/net`, `projects/menu/src/social`,
  `projects/menu/src/widgets/DiscordPanel.cpp`).
- CardsNX also provides the media-player reference for the in-menu **YouTube
  Music** screen (`projects/menu/src/widgets/YouTubeMusicScreen.cpp`).
- **Cyan:** CardsNX credits Cyan for the lock screen, Discord token sign-in,
  the music player and RAM fixes. The Discord sign-in and YouTube Music player
  reference used here derive from that work.

## yyjson

- Upstream: https://github.com/ibireme/yyjson
- Copyright: Yao Yuan and contributors.
- License: MIT.
- Used by: Discord JSON parsing (`projects/menu/src/third_party/yyjson.*`).

## QR Code generator library

- Upstream: https://github.com/nayuki/QR-Code-generator
- Copyright: Project Nayuki.
- License: MIT.
- Used by: Discord QR sign-in (`projects/menu/src/third_party/qrcodegen.*`).

## Mbed TLS

- Upstream: https://www.trustedfirmware.org/projects/mbed-tls/
- License: Apache-2.0 OR GPL-2.0-or-later.
- Used by: Discord remote authentication, linked from devkitPro's portlibs.

## curl and zlib

- Upstream: https://curl.se/ and https://zlib.net/
- Licenses: curl MIT-like; zlib zlib License.
- Used by: existing Theme Shop networking and Discord's HTTP/WebSocket
  transport (linked from devkitPro's portlibs).

## Atmosphère haze

- Upstream: https://github.com/Atmosphere-NX/Atmosphere
- Copyright: Atmosphère contributors.
- License: GPLv2 for haze, with the upstream component notices applying.
- Shipped: `optional/switchu-mtp/atmosphere/contents/01000000000008FE/`
  (optional USB MTP sysmodule).
- Used by: the optional MTP component only. SwitchU runs under Atmosphère but
  does not bundle the custom firmware itself.

The full texts of the GPL-3.0, MIT, Apache-2.0 and zlib licenses are available
from the upstream projects and from the `LICENSE` file in this repository.
