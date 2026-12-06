# Application Store Publish Record

Keep this file in the application project root. Update it when package
metadata, listing copy, assets, privacy choices, or submission status changes.

Portal: <https://dev.cardputer.cc/#/upload>

## Package

- Debian package path: `artifacts/kandao-focus_0.1.0-m5stack1_arm64.deb`
- Package: `kandao-focus`
- Complete Debian version (including revision): `0.1.0-m5stack1`
- Package size: `579428` bytes
- Package SHA-256: `0aa2ef9a276cc0c802fe5dfdb48dac47b40a387d4b3d91ce7a3e40eca114897d`
- Binary SHA-256 (packaged stripped ELF): `1f107c04948ee9a3ae6d74be0b682f34b95db35a5817e82a578d93b180b4641d` (unstripped `dist/M5CardputerZero-KandaoFocus`: `5d859c96cf11c54bfa1afe18c7216976601494d06478f41448cc21a332830c87`)
- Architecture: `arm64`
- Maintainer: `Zhu Zhe <1917345+zhuzhe1983@users.noreply.github.com>`
- APPLaunch desktop path: `/usr/share/APPLaunch/applications/kandao-focus.desktop`
- Executable path: `/usr/share/APPLaunch/bin/M5CardputerZero-KandaoFocus`

## Source and Ownership

- Public source repository: `https://github.com/zhuzhe1983/cp0-kandao-focus` (TODO: push public repo before submission)
- Source commit / integration branch: TODO
- GitHub Release URL and asset digest, if in scope: TODO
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
- Screenshot provenance (device/version/state; identify any generated test media): Captured on 2026-12-06 from `kandao-focus 0.1.0-m5stack1` via LVGL 9.5 SDL (`SDL_VIDEODRIVER=dummy`) offscreen snapshot (`320 x 170`) against local mock ESP32 Focus Bridge `tests/mock_focus_bridge.py` (`127.0.0.1:18821`, synthetic studio JPEG stream, zero private data).

## Device Delivery (when in scope)

- Timestamped backup / rollback path: TODO (device `192.168.199.179` offline at build time)
- Previous installed version and executable SHA-256: N/A (new app)
- Verified installed version and executable SHA-256: TODO (deploy with `./deploy_cardputerzero.sh` once device is online)
- APPLaunch service scope / process UID / active state: TODO
- Physical entry launch, meaningful operation, keyboard and clean return: TODO
- User settings and cached-data preservation check: Config stored in `~/.config/cardputerzero-kandao-focus/config.json` (`0600`), snapshots saved in `~/Pictures/KandaoFocus/`.

## Preflight

- [x] `.deb` exists and can be parsed (`artifacts/kandao-focus_0.1.0-m5stack1_arm64.deb`).
- [x] Control fields contain Package, Version, Architecture, and Maintainer.
- [x] Architecture is appropriate for the package (`arm64`).
- [x] APPLaunch `.desktop`, executable, and PNG icon exist inside the package.
- [x] Package name (`kandao-focus`) and share code (`KDFC`) checked unique locally.
- [x] Listing copy and categories passed `prepublish_check.py` (0 errors, 0 warnings) and `install_path_policy.py` (`PASS`).
- [x] 4 clean, visually verified 320 x 170 RGB PNG screenshots exist.
- [x] Filename and control version agree (`0.1.0-m5stack1`).
- [x] No credentials, tokens, or private server details are embedded.
- [ ] Physical device deployment & demo video (pending device online).
- [ ] External store submission (not requested yet).

## Submission Result

- Status: `not submitted`
- Submitted at: TODO
- Portal message: TODO
- Actions URL: TODO
- Tracking or pull-request URL: TODO
- Submission type: `new app`
- PR route: TODO
- Validation report: Local `prepublish_check.py` + `install_path_policy.py` passed.
- Merge commit/time: TODO
- Packages deployment / website registry synchronization: TODO

## Review Evidence

- Physical-device demo video path: TODO
- Video shows launch, main functionality and exit: TODO
- Video attachment / PR comment URL: TODO
- New-app maintainer review: TODO
- Actual published icon / screenshot paths: TODO
- Metadata published_at / updated_at: TODO
- Final live-store verification: TODO
- Global / China catalog version, review state and permissions: TODO
- Public download URL / size / independently verified SHA-256: TODO
- Published screenshot URLs / dimensions / hashes: TODO
