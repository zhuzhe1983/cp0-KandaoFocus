<div align="center">
  <img src="share/images/kandao-focus.png" width="96" height="96" alt="Kandao Focus Icon" />
  <h1>Kandao Focus for CardputerZero</h1>
  <p><strong>Native 320 × 170 LVGL 9.5 PTZ controller for Kandao Focus (<code>3283:1110</code>) motorized gimbal cameras on CardputerZero</strong></p>
  <p>USB Direct (UVC XU + V4L2) · LAN ESP32 Focus Bridge · Live Preview · Bounded PTZ &amp; STOP Safety · AI Tracking · Snapshots</p>
  <p>
    <a href="https://github.com/zhuzhe1983/esp32-KandaoFocus">ESP32 Focus Bridge Firmware</a> ·
    <a href="https://github.com/zhuzhe1983/cp0-rakazo">Rakazo (Built-in Camera Skill)</a> ·
    <a href="https://cardputer.cc">CardputerZero Store</a>
  </p>
</div>

---

## Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <img src="store/screenshots/kandao-live-320x170.png" width="340" alt="Live Viewfinder &amp; PTZ Control" /><br />
      <b>Live 16:9 Viewfinder &amp; D-Pad PTZ HUD</b>
    </td>
    <td align="center" width="50%">
      <img src="store/screenshots/kandao-targets-320x170.png" width="340" alt="USB Direct &amp; LAN Bridge Discovery" /><br />
      <b>USB Direct &amp; ONVIF WS-Discovery Targets</b>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="store/screenshots/kandao-settings-320x170.png" width="340" alt="Camera Settings &amp; Bridge Wi-Fi" /><br />
      <b>PTZ Tuning, Image Controls, USB Recovery &amp; Wi-Fi</b>
    </td>
    <td align="center" width="50%">
      <img src="store/screenshots/kandao-video-320x170.png" width="340" alt="Video Modes" /><br />
      <b>Video Mode Switching (720p / 1080p / 4K / H.264)</b>
    </td>
  </tr>
</table>

> **Warning / 供电提示（USB 直连）**：纯 CardputerZero 通过 USB 直连 Kandao Focus 电动云台摄像头时，在开启视频流或驱动云台电机瞬间可能会出现**供电不足导致摄像头重启/掉线**的情况。建议在 USB 直连模式下使用**带辅助供电的 USB 分线/Hub 或外接 5V 辅助供电**；若需独立供电与无线远程控制，推荐搭配 **[esp32-KandaoFocus](https://github.com/zhuzhe1983/esp32-KandaoFocus)** ESP32 网络桥接固件使用。

## Related Projects

- **CardputerZero App Repository**: <https://github.com/zhuzhe1983/cp0-KandaoFocus>
- **ESP32 Focus Bridge Firmware (Wi-Fi / ONVIF / RTSP / MJPEG / REST Bridge)**: <https://github.com/zhuzhe1983/esp32-KandaoFocus>

## Features

- **Dual Transport Engine**
  - **USB Direct (`3283:1110`)**: Validates full USB configuration descriptor (`VC interface 0`, `XU ID 2`, GUID `2c49d16a-32b8-4485-3ea8-643a152362f2`, PTZ selector 3 bit), sends exact EP0 UVC XU control frames (`usbfs` `USBDEVFS_CONTROL` + coexistent `UVCIOC_CTRL_QUERY`), and streams live V4L2 MJPEG/YUYV preview.
  - **LAN ESP32 Focus Bridge** ([zhuzhe1983/esp32-KandaoFocus](https://github.com/zhuzhe1983/esp32-KandaoFocus)): Auto-discovers bridges via ONVIF WS-Discovery (`239.255.255.250:3702`), connects to AP (`192.168.4.1`) or LAN IP, streams live MJPEG preview (`/stream.mjpg`), saves JPEG snapshots (`/snapshot.jpg`), switches video modes (`/api/camera/video`), adjusts UVC controls (`/api/camera/control`), performs software USB recovery (`/api/camera/recover`), and configures bridge Wi-Fi (`/api/wifi/scan`, `/api/wifi`).
- **Safety-First PTZ Control**
  - Bounded raw speed `1–20`, bounded host duration `1–1000 ms`, never relies on unverified camera `TIME` auto-stop: enforces monotonic host deadline + explicit STOP packet.
  - Emergency 4-direction STOP (`Space` or `6`).
  - AI Tracking guard: blocks manual movement when AI Tracking is enabled unless `Pause AI on Move` is explicitly enabled (temporarily disables and restores tracking cleanly).
  - Never exposes firmware flashing, factory reset, or unknown XU SET commands.
- **Headless CLI Mode**
  - Run `M5CardputerZero-KandaoFocus --cli [--mode auto|usb|net] [--host IP] <discover|detect|status|move|stop|tracking|snapshot|options|video|control|recover-usb>` for automation and scripting.
- **Multilingual CardputerZero UI**
  - English, Simplified Chinese (`zh-CN`), and Japanese (`ja`) with system font policy (`DejaVu Sans`, `JetBrains Mono`, `Noto Sans CJK SC/JP`), framebuffer auto-detection (`/dev/fb_lcd`, `fb_st7789v`, `panel-mipi-dbid`), and TCA8418 keymap loading.

## Controls

### Live Viewfinder
- **`F` / `X` / `Z` / `C`** or **Arrows**: Bounded PTZ pan/tilt step
- **`Space`** or **`6`**: Instant emergency 4-way **STOP**
- **`Enter` / `S`** or **`5`**: Capture and save JPEG snapshot (`~/Pictures/KandaoFocus/`)
- **`T`** or **`7`**: Toggle AI Tracking ON/OFF
- **`Q` / `E`**: Adjust PTZ speed (`1..20`)
- **`A` / `D`**: Adjust PTZ step duration (`100..1000 ms`)
- **`4`**: Open Target / Discovery screen (USB Direct, LAN WS-Discovery, AP `192.168.4.1`, Add IP)
- **`8`**: Open Camera Settings (PTZ tuning, Video Modes, Image Controls, USB Recovery, Bridge Wi-Fi, Diagnostics, Language)
- **Short `Esc`**: Return one screen / cancel move
- **Long `Esc` (~0.85 s)**: Send STOP if moving and exit cleanly

## Build, Test & Package

```bash
# Unit & live mock-bridge integration tests
c++ -std=c++17 -I main/include -I /opt/homebrew/include \
  tests/kf_protocol_test.cpp main/src/kf_protocol.cpp main/src/kf_config.cpp \
  main/src/kf_net.cpp main/src/kf_image.cpp \
  -L /opt/homebrew/lib -lcurl -ljpeg -lpthread -o /tmp/kf_protocol_test
python3 tests/mock_focus_bridge.py 18821 &
/tmp/kf_protocol_test http://127.0.0.1:18821

# macOS SDL debug build
scons -j8

# CardputerZero ARM64 cross-build & .deb package
./scripts/build_deb.sh

# Deploy to CardputerZero over SSH
CARDPUTER_ZERO_PASSWORD=pi ./deploy_cardputerzero.sh 192.168.199.179 pi
```

## License

MIT — see [LICENSE](LICENSE).
