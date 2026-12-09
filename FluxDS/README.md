# FluxDS

Unofficial Fluxer client for modded Nintendo 3DS. Fork of
[TriCord](https://github.com/2b-zipper/TriCord).

## Features

- Fluxer handoff-code login
- Encrypted multi-account storage
- Community, channel, and DM navigation
- Messages: history, send, edit, delete, replies, reactions, embeds, attachments
- Typing and presence via Fluxer gateway v1
- Themes and eight languages

## Install

Scan in FBI for the latest CIA:

![Install with FBI](../fbi-cia.png)

Or grab the `.cia` / `.3dsx` from
https://github.com/dogbonewish/fluxds/releases

3DSX goes in `/3ds/FluxDS/`. Data goes under `sdmc:/3ds/FluxDS/`.

## Login

Handoff shows a short code. Open
`https://fluxer.com/login?desktop_handoff=1`, sign in, enter the code,
approve.

Dev recovery: put a session token in `sdmc:/3ds/FluxDS/token.txt`. It gets
imported and deleted on launch.

## Build

devkitPro (devkitARM, libctru, citro2d, citro3d, libcurl, mbedtls, opus, zstd, zlib):

```sh
make -j"$(nproc)"
```

The first 3DS build compiles mbed TLS 2.28.8 with DTLS-SRTP into `portlibs-srtp/`
(gitignored). Stock devkitARM leaves that switch off, so voice keying would not link.

```sh
make test
```

Host ICE helpers, separate from `make test`: `tests/stun_dump.cpp`,
`tests/ice_host_check.py`, and `tests/livekit_ice_host.py` (needs a local LiveKit).

## License

GPL-3.0. See [LICENSE](LICENSE).

TriCord: [2b-zipper](https://github.com/2b-zipper). Fluxer:
https://github.com/fluxerapp/fluxer
