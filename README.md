# FluxDS

Unofficial [Fluxer](https://fluxer.app) client for modded Nintendo 3DS.
Fork of [TriCord](https://github.com/2b-zipper/TriCord).

Not affiliated with Fluxer Platform AB. Use at your own risk.

Source is in [`FluxDS/`](FluxDS/).

## Features

- Fluxer handoff-code login
- Encrypted multi-account storage
- Community, channel, and DM navigation
- Messages: history, send, edit, delete, replies, reactions, embeds, attachments
- Typing and presence via Fluxer gateway v1
- Themes and eight languages

## Install

Scan in FBI for the latest CIA:

![Install with FBI](fbi-cia.png)

Or grab the `.cia` / `.3dsx` from
https://github.com/dogbonewish/fluxds/releases

3DSX goes in `/3ds/FluxDS/`. Data goes under `sdmc:/3ds/FluxDS/`.

## Login

Handoff shows a short code. Open
`https://web.fluxer.app/login?desktop_handoff=1`, sign in, enter the code,
approve.

Dev recovery: put a session token in `sdmc:/3ds/FluxDS/token.txt`. It gets
imported and deleted on launch.

## Build

devkitPro (devkitARM, libctru, citro2d, citro3d, libcurl, mbedtls, zlib):

```sh
make -C FluxDS -j"$(nproc)"
```

```sh
make -C FluxDS test
```

## License

GPL-3.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).

TriCord: [2b-zipper](https://github.com/2b-zipper). Fluxer:
https://github.com/fluxerapp/fluxer
