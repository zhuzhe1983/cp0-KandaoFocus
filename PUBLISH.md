# Application Store Publish Record

Keep this file in the application project root. Update it when package
metadata, listing copy, assets, privacy choices, or submission status changes.

Portal: <https://dev.cardputer.cc/#/mine> (submissions & uploads: <https://dev.cardputer.cc/#/upload>)

## Package

- Debian package path: `artifacts/kandao-focus_0.1.0-m5stack1_arm64.deb`
- Package: `kandao-focus`
- Complete Debian version (including revision): `0.1.0-m5stack1`
- Package size: `579476` bytes (0.6 MB)
- Package SHA-256: `b6338c9b01c561aadab88938006ff608021b243b51c204418694e60fc0f4e1d1`
- Binary SHA-256 (packaged stripped ELF): `cb89bb386406903da607f0eecd4213329eae24da6c88324c1475cdf496efb7cb` (unstripped `dist/M5CardputerZero-KandaoFocus`: `0154a65113909da66aa51458cd8707e70a98fab282d05f9a3a15217de520e4b5`)
- Architecture: `arm64`
- Maintainer: `Zhu Zhe <1917345+zhuzhe1983@users.noreply.github.com>`
- APPLaunch desktop path: `/usr/share/APPLaunch/applications/kandao-focus.desktop`
- Executable path: `/usr/share/APPLaunch/bin/M5CardputerZero-KandaoFocus`

## Source and Ownership

- Public source repository: <https://github.com/zhuzhe1983/cp0-KandaoFocus>
- Companion ESP32 Focus Bridge firmware repository: <https://github.com/zhuzhe1983/esp32-KandaoFocus> (`f87a7da`)
- Source branch / release tag / commit: `main` / tag `v0.1.0-m5stack1` (latest docs commit `0f7520d`)
- GitHub Release buffer asset URL & digest:
  - Release tag: <https://github.com/zhuzhe1983/packages/releases/tag/czdev-buffer>
  - Asset URL: <https://github.com/zhuzhe1983/packages/releases/download/czdev-buffer/kandao-focus_0.1.0-m5stack1_arm64.deb>
  - Asset SHA-256: `b6338c9b01c561aadab88938006ff608021b243b51c204418694e60fc0f4e1d1` (`579476` bytes)
- Expected GitHub uploader/owner: `zhuzhe1983`
- Hide uploader email: `true`

## Listing

- Application name: `Kandao Focus`
- One-line summary (maximum 80 characters): `Kandao Focus PTZ gimbal camera controller for USB direct and LAN Focus Bridge.` (78 chars)
- Description: Native 320x170 LVGL 9.5 controller for Kandao Focus (USB 3283:1110) motorized gimbal cameras on CardputerZero. Supports USB direct UVC Extension Unit + V4L2 video preview and LAN ESP32 Focus Bridge (WS-Discovery, REST API, MJPEG live preview, snapshots, video mode selection, UVC controls, USB software recovery, and bridge Wi-Fi setup). Localized in English, Simplified Chinese, and Japanese.
- Categories (1–2 from the current fixed enum): `Hardware & IoT`, `Media`
- Author display name / GitHub: `Zhu Zhe` / `zhuzhe1983`
- License: `MIT`
- Four-character share code: `KDFC`
- Seven explicit permission booleans: `camera: true`, `microphone: false`, `imu: false`, `network: true`, `additional_hardware: true`, `background_service: false`, `external_display: false`

## Assets

- 256 x 256 source icon: `share/images/kandao-focus.png` (`35343` bytes, SHA-256 `4c4a320ee87e25d0f6c545b53e6b4e0f7aaa23e83a0815063e0f5e71a584ca4f`)
- Icon packaged in `.deb`: `/usr/share/APPLaunch/share/images/kandao-focus.png`
- Screenshot 1 (320 x 170): `store/screenshots/kandao-live-320x170.png` (SHA-256 `6816570b070743a8b21f0b62b82b8a8097f80afca2b58214946dd99a0e5607b5`)
- Screenshot 2 (320 x 170): `store/screenshots/kandao-targets-320x170.png` (SHA-256 `3c12dcb11bedad9c57780facd53722f5b5a61058ea6b2dd111de689da6ab575b`)
- Screenshot 3 (320 x 170): `store/screenshots/kandao-settings-320x170.png` (SHA-256 `849a92f2db4ed26cd6ee2504ba53baf2a46549b06c48bfdcf8f6a4c9aa045d86`)
- Screenshot 4 (320 x 170): `store/screenshots/kandao-video-320x170.png` (SHA-256 `e91e91560633295b88ead1616db9bbf13abdf051957923a28db723dfdce1090e`)
- Screenshot provenance (device/version/state; identify any generated test media): Captured on 2026-12-06 from `kandao-focus 0.1.0-m5stack1` via LVGL 9.5 SDL (`SDL_VIDEODRIVER=dummy`) offscreen snapshot (`320 x 170`) against local mock ESP32 Focus Bridge `tests/mock_focus_bridge.py` (`127.0.0.1:18821`, synthetic studio JPEG stream, zero private data). Real USB direct (`3283:1110`) live V4L2 preview was separately verified on physical CardputerZero `/dev/fb_lcd`.

## Device Delivery (when in scope)

- Timestamped backup / rollback path: `/home/pi/backups/kandao-rakazo-backup-20261206-100841` on CardputerZero (`cp0`, user `pi`)
- Previous installed version and executable SHA-256: N/A (new app)
- Verified installed version and executable SHA-256: `0.1.0-m5stack1` installed via `dpkg -i`; `/usr/share/APPLaunch/bin/M5CardputerZero-KandaoFocus` SHA-256 `cb89bb386406903da607f0eecd4213329eae24da6c88324c1475cdf496efb7cb` (`ldd` OK)
- APPLaunch service scope / process UID / active state: user service `systemctl --user is-active APPLaunch.service` -> `active` (user `pi`)
- Physical entry launch, meaningful operation, keyboard and clean return: Verified on `/dev/fb_lcd` (320x170 RGB565), including real USB `3283:1110` connection (`USB · 3283:1110`), live V4L2 camera video rendering, ONVIF WS-Discovery filtering, clean SIGTERM exit, and `APPLaunch.service` restored (`active`).
- User settings and cached-data preservation check: Config stored in `~/.config/cardputerzero-kandao-focus/config.json` (`0600`), snapshots saved in `~/Pictures/KandaoFocus/`.

## Preflight

- [x] `.deb` exists and can be parsed (`artifacts/kandao-focus_0.1.0-m5stack1_arm64.deb`).
- [x] Control fields contain Package, Version, Architecture, and Maintainer.
- [x] Architecture is appropriate for the package (`arm64`).
- [x] APPLaunch `.desktop`, executable, and PNG icon exist inside the package.
- [x] Package name (`kandao-focus`) and share code (`KDFC`) verified unique against live `https://cardputer.cc/generated/registry.json` (313 apps).
- [x] Listing copy and categories passed local `prepublish_check.py`, upstream `install_path_policy.py` (`PASS`), and upstream `store_meta_policy.py` (`0 errors, 0 warnings`).
- [x] 4 clean, visually verified 320 x 170 RGB PNG screenshots exist.
- [x] Filename and control version agree (`0.1.0-m5stack1`).
- [x] Physical device deployment completed: backup preserved, service active, checksum and real `/dev/fb_lcd` + live USB `3283:1110` video preview verified.
- [x] No credentials, tokens, or private server details are embedded.
- [x] User explicitly requested external store submission on 2026-12-06.

## Submission Result

- Status: `submitted — CI passed (0 warnings), awaiting physical-device demo video & maintainer review`
- Submitted at: `2026-12-06T03:04:41Z` (`2026-12-06 11:04:41 +08:00`)
- Submission type: `new app` (`kandao-focus` `0.1.0-m5stack1`, `arm64`)
- PR route: contributor fork `zhuzhe1983/packages:publish/kandao-focus-0.1.0-m5stack1-1796526268` -> `CardputerZero/packages:main`
- Tracking or pull-request URL: <https://github.com/CardputerZero/packages/pull/1352>
- Actions URLs:
  - Validate Package PR (`SUCCESS`): <https://github.com/CardputerZero/packages/actions/runs/47601394491>
  - Comment Package Validation (`SUCCESS`): <https://github.com/CardputerZero/packages/actions/runs/47601433567>
- Validation report: **Passed (`## ✅ Package Validation Passed`, 0 errors, 0 warnings)** — 5 files, 1 arm64 ELF, SHA-256 `b6338c9b01c561aadab88938006ff608021b243b51c204418694e60fc0f4e1d1`. Remains `OPEN` per new-app store policy pending physical-device demo video comment and maintainer merge.
- Merge commit/time: pending demo video & maintainer review
- Packages deployment / website registry synchronization: pending PR #1352 merge

## Review Evidence

- Physical-device demo video path: **PENDING** — please record a short phone video showing launch on CardputerZero, main functionality, and exit, and attach it in a comment on <https://github.com/CardputerZero/packages/pull/1352>
- Video shows launch, main functionality and exit: pending user recording
- Video attachment / PR comment URL: pending
- New-app maintainer review: pending (PR #1352 `OPEN`, all validation checks green with 0 warnings)
- Actual published icon / screenshot paths (in PR #1352):
  - `pool/main/kandao-focus/kandao-focus.png`
  - `pool/main/kandao-focus/screenshots/kandao-live-320x170.png`
  - `pool/main/kandao-focus/screenshots/kandao-targets-320x170.png`
  - `pool/main/kandao-focus/screenshots/kandao-settings-320x170.png`
  - `pool/main/kandao-focus/screenshots/kandao-video-320x170.png`
- Metadata published_at / updated_at: pending merge
- Final live-store verification: pending merge
- Global / China catalog version, review state and permissions: pending merge
- Public download URL / size / independently verified SHA-256: buffer asset `https://github.com/zhuzhe1983/packages/releases/download/czdev-buffer/kandao-focus_0.1.0-m5stack1_arm64.deb` (`579476` bytes, SHA-256 `b6338c9b01c561aadab88938006ff608021b243b51c204418694e60fc0f4e1d1`); official store mirror URL pending merge
- Published screenshot URLs / dimensions / hashes: pending merge
