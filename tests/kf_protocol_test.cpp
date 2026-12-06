#include "kf_config.h"
#include "kf_image.h"
#include "kf_net.h"
#include "kf_protocol.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace kfocus;

static void test_protocol_wire_format() {
    // Verify exact documented wire packets from ~/Workspace/kandao_focus/skill/kandao-focus/references/protocol.md
    // Right speed=10 time=250 -> data: 0c 00 00 00 01 01 03 00 00 00 0a 00 00 00 fa 00 00 00
    std::vector<uint8_t> pkt;
    std::string err;
    assert(build_ptz_start_packet(Direction::Right, 10, 250, pkt, err));
    assert(pkt.size() == 18);
    assert(bytes_to_hex(pkt.data(), pkt.size()) == "0c0000000101030000000a000000fa000000");

    // Setup packet for PTZ start: 21 01 00 03 00 02 12 00
    auto setup_start = build_usb_setup(kUvcSetCur, kSelPtz, kXuUnitId, 0, static_cast<uint16_t>(pkt.size()));
    assert(bytes_to_hex(setup_start.data(), setup_start.size()) == "2101000300021200");

    // Stop Right -> data: 04 00 00 00 01 02 03 00 00 00
    auto stop_pkt = build_ptz_stop_packet(Direction::Right);
    assert(stop_pkt.size() == 10);
    assert(bytes_to_hex(stop_pkt.data(), stop_pkt.size()) == "04000000010203000000");

    // Read select firmware (selector 6, cmd 1) -> 00 00 00 00 00 01
    auto sel = build_xu_read_select(1);
    assert(bytes_to_hex(sel.data(), sel.size()) == "000000000001");

    // Read response firmware "v1.2.1" -> 06 00 00 00 76 31 2e 32 2e 31 00 00
    const uint8_t fw_raw[] = {0x06, 0x00, 0x00, 0x00, 'v', '1', '.', '2', '.', '1', 0x00, 0x00};
    std::vector<uint8_t> fw_out;
    assert(parse_xu_response(fw_raw, sizeof(fw_raw), 8, fw_out, err));
    assert(std::string(fw_out.begin(), fw_out.end()) == "v1.2.1");

    // Bounds enforcement
    assert(!build_ptz_start_packet(Direction::Up, 0, 150, pkt, err));
    assert(!build_ptz_start_packet(Direction::Up, 21, 150, pkt, err));
    assert(!build_ptz_start_packet(Direction::Up, 5, 0, pkt, err));
    assert(!build_ptz_start_packet(Direction::Up, 5, 1001, pkt, err));

    // Tracking packet
    auto tr_on = build_tracking_packet(true);
    assert(bytes_to_hex(tr_on.data(), tr_on.size()) == "01000000010101");
    auto tr_off = build_tracking_packet(false);
    assert(bytes_to_hex(tr_off.data(), tr_off.size()) == "01000000010100");
}

static void test_descriptor_validator() {
    // Build a minimal valid USB configuration descriptor with VC interface 0 + Kandao XU ID 2
    std::vector<uint8_t> cfg;
    // Configuration descriptor (9 bytes)
    cfg.insert(cfg.end(), {9, 2, 0, 0, 1, 1, 0, 0x80, 250});
    // Interface descriptor: iface 0, alt 0, class 14 (Video), subclass 1 (VC)
    cfg.insert(cfg.end(), {9, 4, 0, 0, 1, 14, 1, 0, 0});
    // XU descriptor: len=29 (24 + 1 pin + 4 control bytes), type=0x24, subtype=6, unitID=2
    std::vector<uint8_t> xu = {29, 0x24, 6, 2};
    xu.insert(xu.end(), kXuGuid.begin(), kXuGuid.end());
    xu.push_back(18);   // bNumControls
    xu.push_back(1);    // bNrInPins
    xu.push_back(3);    // baSourceID(1)
    xu.push_back(4);    // bControlSize
    xu.insert(xu.end(), {0xFF, 0xFF, 0x00, 0x00});  // bmControls (bit 2 = selector 3 set)
    xu.push_back(0);    // iExtension
    assert(xu.size() == 29);
    cfg.insert(cfg.end(), xu.begin(), xu.end());
    cfg[2] = static_cast<uint8_t>(cfg.size() & 0xFF);
    cfg[3] = static_cast<uint8_t>((cfg.size() >> 8) & 0xFF);

    uint8_t vc = 99;
    std::string err;
    assert(find_kandao_vc_interface(cfg.data(), cfg.size(), vc, err));
    assert(vc == 0);

    // Build sysfs descriptors (18-byte device descriptor + config descriptor)
    std::vector<uint8_t> sysfs(18, 0);
    sysfs[0] = 18; sysfs[1] = 1;
    sysfs[8] = 0x83; sysfs[9] = 0x32;  // VID 0x3283
    sysfs[10] = 0x10; sysfs[11] = 0x11; // PID 0x1110
    sysfs.insert(sysfs.end(), cfg.begin(), cfg.end());
    assert(find_kandao_vc_in_sysfs_descriptors(sysfs.data(), sysfs.size(), vc, err));
    assert(vc == 0);

    // Reject wrong GUID
    auto bad_guid = cfg;
    bad_guid[9 + 9 + 4] ^= 0xFF;
    assert(!find_kandao_vc_interface(bad_guid.data(), bad_guid.size(), vc, err));

    // Reject missing PTZ control bit (selector 3 = bit 2)
    auto no_ptz = cfg;
    no_ptz[9 + 9 + 24] = 0x00;
    assert(!find_kandao_vc_interface(no_ptz.data(), no_ptz.size(), vc, err));

    // Host normalization
    std::string base;
    assert(normalize_bridge_host("192.168.4.1", base, err) && base == "http://192.168.4.1");
    assert(normalize_bridge_host("http://127.0.0.1:18821/", base, err) && base == "http://127.0.0.1:18821");
    assert(!normalize_bridge_host("https://example.com", base, err));
    assert(!normalize_bridge_host("192.168.4.1/evil", base, err));
}

static void test_live_bridge(const std::string &host) {
    NetBridgeClient::global_init();
    CameraStatus st;
    std::string err;
    assert(NetBridgeClient::get_status(host, st, err));
    assert(st.connected && st.control_ready && !st.tracking_enabled);
    assert(st.width == 1280 && st.height == 720 && st.codec == "MJPEG");

    CameraOptions opts;
    assert(NetBridgeClient::get_options(host, opts, err));
    assert(opts.loaded && opts.epoch == 3 && opts.modes.size() >= 4 && opts.controls.size() >= 4);

    // Move right + automatic STOP
    assert(NetBridgeClient::move(host, Direction::Right, 8, 80, err));

    // Toggle tracking ON -> manual move must be rejected -> toggle OFF
    assert(NetBridgeClient::set_tracking(host, true, err));
    assert(NetBridgeClient::get_status(host, st, err) && st.tracking_enabled);
    assert(!NetBridgeClient::move(host, Direction::Left, 5, 60, err));
    assert(NetBridgeClient::set_tracking(host, false, err));

    // Snapshot fetch + JPEG -> RGB565 decode
    std::vector<uint8_t> jpg;
    assert(NetBridgeClient::fetch_snapshot(host, jpg, err));
    assert(jpg.size() > 100 && jpg[0] == 0xFF && jpg[1] == 0xD8);
    std::vector<uint8_t> rgb565;
    uint32_t rw = 0, rh = 0;
    assert(decode_jpeg_to_rgb565(jpg.data(), jpg.size(), 222, 122, rgb565, rw, rh));
    assert(rw > 0 && rw <= 222 && rh > 0 && rh <= 122 && rgb565.size() == rw * rh * 2u);

    // Video mode switch + UVC control + USB recover + Wi-Fi scan
    assert(NetBridgeClient::select_video(host, opts.epoch, 1, err));
    assert(NetBridgeClient::set_control(host, opts.epoch, "zoom", 150, err));
    assert(NetBridgeClient::recover_usb(host, err));
    std::vector<BridgeWifiNetwork> nets;
    assert(NetBridgeClient::scan_wifi(host, nets, err) && !nets.empty());
    assert(NetBridgeClient::configure_wifi(host, "Studio-5G", "secret123", err));

    // MJPEG stream frame delivery
    int frames = 0;
    auto stop_after_2 = [&]() { return frames >= 2; };
    NetBridgeClient::stream_mjpeg(host, [&](const uint8_t *d, size_t n) {
        if (n > 4 && d[0] == 0xFF && d[1] == 0xD8) frames++;
    }, stop_after_2, err);
    assert(frames >= 2);

    NetBridgeClient::global_cleanup();
}

int main(int argc, char **argv) {
    test_protocol_wire_format();
    test_descriptor_validator();
    if (argc >= 2) {
        test_live_bridge(argv[1]);
    }
    std::printf("ALL KANDAO FOCUS TESTS PASSED\n");
    return 0;
}
