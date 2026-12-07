# CW2 for the UV-5R Mini NRFB

The CW2 system uses the normal transmit synthesizer startup and selects the zero-IF beat audio whenever the CW receive overlay is active. The speaker returns to that path between marks. Choosing a frequency in the standalone WATERFALL app opens MORSE when it is installed.

MORSE 1.5 is maintained in the apps repository. It opens directly in QSK. Up and Down tune, 4 and 6 adjust WPM, 2 selects local practice, 3 selects receive-only mode, and * opens the waterfall. The waterfall preserves visible history when panning. MENU tunes to the marker and returns to CW. [Exact MORSE 1.5 source](https://github.com/kubbur/UV-5R-Mini-Apps/tree/9a04bece03f555f122f8f43ce09a5451f4b73c6a/morseapp) · [Upstream app review](https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps/pull/1)

## Build identity

| | CW1 | CW2 |
| --- | --- | --- |
| NRFB system | `c138c56-cw1 / EE509096` | `c138c56-cw2 / 587CA101` |
| External MORSE | `1.4 / 9ECB4497` | `1.5 / D2EB0AE9` |

The tested BLE update is from the exact CW1 pair to the CW2 pair, with a matching reverse delta. The target is NRFB, kind 2, layout 3, API `0x000100D2`. Check the system and app identity before applying an NRFB update.

## Building the system

Build with the pi32v2 toolchain and BR23 SDK libraries in the upstream instructions. CW2 was built with pi32v2-llvm 23.1.6-2 on macOS arm64. Use the `nrfb` target and the explicit build identifier when reproducing this build. [Build instructions](BUILDING.md) · [Third-party libraries](THIRD-PARTY.md)

```sh
make nrfb TOOLCHAIN=/absolute/path/to/pi32v2-llvm/bin FW_BUILD=c138c56-cw2
shasum -a 256 build/fw/firmware-nrfb.bin
```

The tested native image's SHA-256 is `e817f14f824f182008f6dec81b302b152ce8515017a0cd07905e9f7d7b01052f`. The companion MORSE binary's SHA-256 is `94af7eea55ecd11a12c22ab39a92abc5e052f17c29cb20a4dd43c40d51b2d11d`.

## Verification

- Passed 1,224 keyer checks, 110 CW app checks, and the host radio and CW audio checks. The audio regression covers entry from an FM VFO, the gap between marks, and restoration of ordinary FM.
- The NRFB emulator exercised direct entry, the speaker audio selector, frequency tuning, receive-only mode, both waterfall entry points, and exit.
- Forward and reverse BLE serial transactions passed in the emulator, and the system-patch model passed 2,573 simulated power interruptions in each direction.
- On one NRFB unit, the operator confirmed a readable CW transmission on a remote SDR with CW1 and verified the CW2 identity after updating. A separate measurement of CW2 receive audio and usable QSK gap time remains open.

The CW app host check uses the linked MORSE 1.5 checkout. Run it from this repository with `UV5R_APPS` pointing to that checkout.

```sh
UV5R_APPS=/absolute/path/to/UV-5R-Mini-Apps python3 -B tests/cw_app_host.py
python3 -B tests/cw_chain_host.py
python3 -B tests/radio_host.py
```
