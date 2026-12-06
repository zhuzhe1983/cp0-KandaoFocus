#include "lvgl/lvgl.h"
#include "compat/input_keys.h"
#include "keyboard_input.h"
#include "kf_controller.h"
#include "kf_net.h"
#include "kf_protocol.h"
#include "kf_ui.h"
#include "kf_usb.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

#if LV_USE_LINUX_FBDEV
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#endif

static volatile sig_atomic_t g_shutdown_requested = 0;

static void handle_signal(int sig) {
    (void)sig;
    g_shutdown_requested = 1;
    LVGL_RUN_FLAGE = 0;
}

static const char *getenv_default(const char *name, const char *dflt) {
    const char *v = std::getenv(name);
    return (v && v[0]) ? v : dflt;
}

static std::string get_executable_dir(const char *argv0) {
    char buf[1024] = {0};
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    std::string path = (n > 0) ? std::string(buf, static_cast<size_t>(n)) : (argv0 ? std::string(argv0) : "");
    size_t slash = path.rfind('/');
    return (slash != std::string::npos) ? path.substr(0, slash) : ".";
}

// Headless CLI mode (--cli <command> ...): works without display/LVGL
static int run_cli_mode(const std::vector<std::string> &args) {
    kfocus::NetBridgeClient::global_init();
    auto cancel = []() { return g_shutdown_requested != 0; };

    std::string mode = "auto";
    std::string host;
    int speed = 5;
    int duration_ms = 150;
    bool execute = false;
    bool pause_tracking = false;
    std::string output_path;
    std::vector<std::string> pos;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string &a = args[i];
        if (a == "--mode" && i + 1 < args.size()) mode = args[++i];
        else if (a == "--host" && i + 1 < args.size()) host = args[++i];
        else if (a == "--speed" && i + 1 < args.size()) speed = std::atoi(args[++i].c_str());
        else if (a == "--duration-ms" && i + 1 < args.size()) duration_ms = std::atoi(args[++i].c_str());
        else if ((a == "--output" || a == "-o") && i + 1 < args.size()) output_path = args[++i];
        else if (a == "--execute") execute = true;
        else if (a == "--pause-tracking") pause_tracking = true;
        else pos.push_back(a);
    }

    auto fail = [](const std::string &msg) -> int {
        nlohmann::json j = {{"ok", false}, {"error", msg}};
        std::fprintf(stderr, "%s\n", j.dump().c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 1;
    };

    if (pos.empty()) {
        return fail("Usage: --cli [--mode auto|usb|net] [--host IP] <discover|detect|status|move|stop|tracking|options|video|control|recover-usb|snapshot>");
    }

    const std::string &cmd = pos[0];
    if (cmd == "discover") {
        auto list = kfocus::NetBridgeClient::discover(1800, cancel);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto &b : list) {
            arr.push_back({{"host", b.host}, {"address", b.xaddr}, {"source", b.source_ip}});
        }
        std::printf("%s\n", arr.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "detect") {
        auto usb = kfocus::UsbCameraClient::probe_device();
        auto bridges = kfocus::NetBridgeClient::discover(1400, cancel);
        nlohmann::json j = {
            {"usb", {
                {"present", usb.present},
                {"usbfs_path", usb.usbfs_path},
                {"video_device", usb.video_device},
                {"vc_interface", usb.vc_interface},
                {"error", usb.error},
            }},
            {"bridges", nlohmann::json::array()},
        };
        for (const auto &b : bridges) {
            j["bridges"].push_back({{"host", b.host}, {"address", b.xaddr}, {"source", b.source_ip}});
        }
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    // Dry-run check for mutating commands
    bool is_mutation = (cmd == "move" || cmd == "tracking" || cmd == "video" || cmd == "control" || cmd == "recover-usb");
    if (is_mutation && !execute) {
        nlohmann::json plan = {{"dry_run", true}, {"command", cmd}, {"mode", mode}, {"host", host}};
        if (cmd == "move" && pos.size() >= 2) {
            kfocus::Direction dir;
            if (!kfocus::parse_direction(pos[1], dir)) return fail("Invalid direction");
            std::vector<uint8_t> pkt;
            std::string perr;
            if (!kfocus::build_ptz_start_packet(dir, speed, duration_ms, pkt, perr)) return fail(perr);
            auto stop_pkt = kfocus::build_ptz_stop_packet(dir);
            plan["direction"] = kfocus::direction_name(dir);
            plan["speed"] = speed;
            plan["duration_ms"] = duration_ms;
            plan["pause_tracking"] = pause_tracking;
            plan["start_packet_hex"] = kfocus::bytes_to_hex(pkt.data(), pkt.size());
            plan["stop_packet_hex"] = kfocus::bytes_to_hex(stop_pkt.data(), stop_pkt.size());
        }
        std::printf("%s\n", plan.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    // Resolve target transport
    bool use_usb = false;
    if (mode == "usb") {
        use_usb = true;
    } else if (mode == "net") {
        if (host.empty()) {
            auto found = kfocus::NetBridgeClient::discover(1500, cancel);
            if (!found.empty()) host = found[0].host;
            else return fail("--host required (no Focus bridge discovered on LAN)");
        }
    } else {
        auto usb = kfocus::UsbCameraClient::probe_device();
        if (usb.present) {
            use_usb = true;
        } else if (!host.empty()) {
            use_usb = false;
        } else {
            auto found = kfocus::NetBridgeClient::discover(1500, cancel);
            if (!found.empty()) host = found[0].host;
            else return fail("No Kandao Focus USB camera or LAN bridge found");
        }
    }

    kfocus::UsbCameraClient usb_client;
    std::string err;

    if (cmd == "status") {
        kfocus::CameraStatus st;
        bool ok = use_usb ? usb_client.read_status(st, err)
                          : kfocus::NetBridgeClient::get_status(host, st, err, cancel);
        if (!ok) return fail(err);
        nlohmann::json j = {
            {"ok", true},
            {"transport", use_usb ? "usb" : "net"},
            {"target", st.target_label},
            {"connected", st.connected},
            {"control_ready", st.control_ready},
            {"streaming", st.streaming},
            {"firmware", st.firmware_version},
            {"codec", st.codec},
            {"width", st.width},
            {"height", st.height},
            {"fps", st.fps},
            {"tracking_known", st.tracking_known},
            {"tracking", st.tracking_enabled},
            {"position_feedback", false},
        };
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "move") {
        if (pos.size() < 2) return fail("move requires direction (up|down|left|right)");
        kfocus::Direction dir;
        if (!kfocus::parse_direction(pos[1], dir)) return fail("Invalid direction");
        bool ok = false;
        if (use_usb) {
            ok = usb_client.move(dir, speed, duration_ms, pause_tracking, cancel, err);
        } else {
            bool paused = false;
            if (pause_tracking) {
                kfocus::CameraStatus st;
                std::string serr;
                if (kfocus::NetBridgeClient::get_status(host, st, serr, cancel) && st.tracking_known && st.tracking_enabled) {
                    if (kfocus::NetBridgeClient::set_tracking(host, false, serr, cancel)) paused = true;
                }
            }
            ok = kfocus::NetBridgeClient::move(host, dir, speed, duration_ms, err, cancel);
            if (paused) {
                std::string rerr;
                kfocus::NetBridgeClient::set_tracking(host, true, rerr, nullptr);
            }
        }
        if (!ok) return fail(err);
        nlohmann::json j = {{"ok", true}, {"transport", use_usb ? "usb" : "net"}, {"direction", kfocus::direction_name(dir)},
                            {"speed", speed}, {"duration_ms", duration_ms}, {"stop_sent", true}};
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "stop") {
        bool all = (pos.size() < 2);
        kfocus::Direction dir = kfocus::Direction::Up;
        if (!all && !kfocus::parse_direction(pos[1], dir)) return fail("Invalid direction");
        bool ok = use_usb ? usb_client.stop(all, dir, err)
                          : kfocus::NetBridgeClient::stop(host, err, nullptr);
        if (!ok) return fail(err);
        nlohmann::json j = {{"ok", true}, {"stop_sent", true}, {"direction", all ? "all" : kfocus::direction_name(dir)}};
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "tracking") {
        if (pos.size() < 2 || (pos[1] != "on" && pos[1] != "off")) return fail("tracking requires on|off");
        bool en = (pos[1] == "on");
        bool ok = use_usb ? usb_client.set_tracking(en, err)
                          : kfocus::NetBridgeClient::set_tracking(host, en, err, cancel);
        if (!ok) return fail(err);
        nlohmann::json j = {{"ok", true}, {"tracking", en}};
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "snapshot") {
        if (output_path.empty()) return fail("snapshot requires --output <file.jpg>");
        std::vector<uint8_t> jpg;
        bool ok = use_usb ? usb_client.capture_snapshot_jpeg(jpg, err)
                          : kfocus::NetBridgeClient::fetch_snapshot(host, jpg, err, cancel);
        if (!ok) return fail(err);
        std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char *>(jpg.data()), static_cast<std::streamsize>(jpg.size()));
        if (!ofs.good()) return fail("Failed to write snapshot file");
        nlohmann::json j = {{"ok", true}, {"saved", output_path}, {"bytes", jpg.size()}};
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "options" && !use_usb) {
        kfocus::CameraOptions opts;
        if (!kfocus::NetBridgeClient::get_options(host, opts, err, cancel)) return fail(err);
        nlohmann::json j = {{"ok", true}, {"epoch", opts.epoch}, {"selected_mode", opts.selected_mode},
                            {"modes", nlohmann::json::array()}, {"controls", nlohmann::json::array()}};
        for (const auto &m : opts.modes) {
            j["modes"].push_back({{"id", m.id}, {"width", m.width}, {"height", m.height}, {"fps", m.fps}, {"codec", m.codec}});
        }
        for (const auto &c : opts.controls) {
            j["controls"].push_back({{"id", c.id}, {"label", c.label}, {"value", c.value}, {"writable", c.writable}});
        }
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "video" && !use_usb && pos.size() >= 2) {
        kfocus::CameraOptions opts;
        if (!kfocus::NetBridgeClient::get_options(host, opts, err, cancel)) return fail(err);
        int mode_id = std::atoi(pos[1].c_str());
        if (!kfocus::NetBridgeClient::select_video(host, opts.epoch, mode_id, err, cancel)) return fail(err);
        nlohmann::json j = {{"ok", true}, {"queued_mode", mode_id}};
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "control" && !use_usb && pos.size() >= 3) {
        kfocus::CameraOptions opts;
        if (!kfocus::NetBridgeClient::get_options(host, opts, err, cancel)) return fail(err);
        int64_t val = std::atoll(pos[2].c_str());
        if (!kfocus::NetBridgeClient::set_control(host, opts.epoch, pos[1], val, err, cancel)) return fail(err);
        nlohmann::json j = {{"ok", true}, {"id", pos[1]}, {"value", val}};
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    if (cmd == "recover-usb" && !use_usb) {
        if (!kfocus::NetBridgeClient::recover_usb(host, err, cancel)) return fail(err);
        nlohmann::json j = {{"ok", true}, {"recovered", true}};
        std::printf("%s\n", j.dump(2).c_str());
        kfocus::NetBridgeClient::global_cleanup();
        return 0;
    }

    return fail("Unsupported command or transport for: " + cmd);
}

#if LV_USE_LINUX_FBDEV
static int detect_cardputer_fbdev(char *dev_path, size_t buf_size) {
    if (!dev_path || buf_size == 0) return -1;
    if (access("/dev/fb_lcd", F_OK) == 0) {
        std::snprintf(dev_path, buf_size, "/dev/fb_lcd");
        return 0;
    }
    FILE *fp = std::fopen("/proc/fb", "r");
    if (!fp) return -1;

    char line[256];
    int preferred_fb = -1, geometry_fb = -1, first_fb = -1, count = 0;
    while (std::fgets(line, sizeof(line), fp) != nullptr) {
        int fb_num = -1;
        char driver[128] = {0};
        if (std::sscanf(line, "%d %127s", &fb_num, driver) != 2) continue;
        if (count == 0) first_fb = fb_num;
        count++;
        if (std::strcmp(driver, "fb_st7789v") == 0 || std::strcmp(driver, "panel-mipi-dbid") == 0) {
            preferred_fb = fb_num;
            break;
        }
        char candidate[64];
        std::snprintf(candidate, sizeof(candidate), "/dev/fb%d", fb_num);
        int fd = open(candidate, O_RDONLY);
        if (fd >= 0) {
            struct fb_var_screeninfo vinfo{};
            if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) == 0 && vinfo.xres == 320 && vinfo.yres == 170) {
                geometry_fb = fb_num;
            }
            close(fd);
        }
    }
    std::fclose(fp);
    int chosen = preferred_fb >= 0 ? preferred_fb : (geometry_fb >= 0 ? geometry_fb : (count == 1 ? first_fb : -1));
    if (chosen < 0) return -1;
    std::snprintf(dev_path, buf_size, "/dev/fb%d", chosen);
    return 0;
}

static void init_display() {
    char fbdev[64] = {0};
    const char *device = getenv_default("LV_LINUX_FBDEV_DEVICE", nullptr);
    if (!device && detect_cardputer_fbdev(fbdev, sizeof(fbdev)) == 0) device = fbdev;
    if (!device) {
        std::fprintf(stderr, "CardputerZero framebuffer not found\n");
        return;
    }
    std::fprintf(stderr, "KandaoFocus using framebuffer: %s\n", device);
    lv_display_t *disp = lv_linux_fbdev_create();
    if (disp) lv_linux_fbdev_set_file(disp, device);
}

static void keypad_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    data->state = LV_INDEV_STATE_RELEASED;
    data->key = 0;
    data->continue_reading = false;

    struct key_item *key = nullptr;
    pthread_mutex_lock(&keyboard_mutex);
    if (!STAILQ_EMPTY(&keyboard_queue)) {
        key = STAILQ_FIRST(&keyboard_queue);
        STAILQ_REMOVE_HEAD(&keyboard_queue, entries);
    }
    data->continue_reading = !STAILQ_EMPTY(&keyboard_queue);
    pthread_mutex_unlock(&keyboard_mutex);

    if (!key) return;
    lv_obj_t *root = lv_screen_active();
    if (root && LV_EVENT_KEYBOARD != 0) {
        lv_obj_send_event(root, static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), key);
    }
    std::free(key);
}

static void init_input() {
    const char *kbd_dev = getenv_default("LV_LINUX_KEYBOARD_DEVICE",
                                         "/dev/input/by-path/platform-3f804000.i2c-event");
    if (kbd_dev) {
        pthread_t tid;
        if (pthread_create(&tid, nullptr, keyboard_read_thread, const_cast<char *>(kbd_dev)) == 0) {
            pthread_detach(tid);
        }
        lv_indev_t *indev = lv_indev_create();
        lv_indev_set_type(indev, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(indev, keypad_read_cb);
    }
}
#elif LV_USE_SDL
static void init_display() {
    const int w = std::atoi(getenv_default("LV_SDL_VIDEO_WIDTH", "320"));
    const int h = std::atoi(getenv_default("LV_SDL_VIDEO_HEIGHT", "170"));
    lv_sdl_window_create(w, h);
}
static void init_input() {
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();
}
#else
#error Unsupported LVGL display backend
#endif

static void run_capture_scenario(kfocus::KandaoFocusApp &app, const std::string &out_dir) {
    auto wait_ms = [&](int ms) {
        for (int i = 0; i < ms / 10; ++i) {
            app.tick();
            lv_timer_handler();
            usleep(10000);
        }
    };
    auto press = [&](uint32_t key_code, const char *utf8 = "") {
        struct key_item it{};
        it.key_code = key_code;
        it.key_state = KBD_KEY_PRESSED;
        if (utf8 && utf8[0]) {
            std::snprintf(it.utf8, sizeof(it.utf8), "%s", utf8);
            it.codepoint = static_cast<unsigned char>(utf8[0]);
        }
        app.handle_key(it);
        it.key_state = KBD_KEY_RELEASED;
        app.handle_key(it);
        wait_ms(140);
    };

    // 1. Live viewfinder with active MJPEG preview (let initial connect toast clear)
    wait_ms(2400);
    app.capture_png(out_dir + "/kandao-live-320x170.png");

    // 2. Targets & Discovery screen
    press(KEY_4, "4");
    wait_ms(500);
    app.capture_png(out_dir + "/kandao-targets-320x170.png");

    // 3. Return to Live -> Open More / Settings
    press(KEY_4, "4");
    wait_ms(200);
    press(KEY_8, "8");
    wait_ms(300);
    app.capture_png(out_dir + "/kandao-settings-320x170.png");

    // 4. Video Modes screen (index 4 in More)
    for (int i = 0; i < 4; ++i) press(KEY_X, "x");
    press(KEY_ENTER);
    wait_ms(300);
    app.capture_png(out_dir + "/kandao-video-320x170.png");
}

int main(int argc, char **argv) {
    std::signal(SIGPIPE, SIG_IGN);
    struct sigaction sa{};
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    std::string capture_dir;
    std::string config_override;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--cli") == 0) {
            std::vector<std::string> cli_args;
            for (int j = i + 1; j < argc; ++j) cli_args.emplace_back(argv[j]);
            return run_cli_mode(cli_args);
        }
        if (std::strcmp(argv[i], "--capture-scenario") == 0 && i + 1 < argc) {
            capture_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_override = argv[++i];
        }
    }

    lv_init();
    LV_EVENT_KEYBOARD = lv_event_register_id();

    init_display();
    init_input();

    kfocus::FocusController controller(config_override);
    controller.start();

    kfocus::KandaoFocusApp app(controller, get_executable_dir(argc > 0 ? argv[0] : ""));
    app.init();

    if (!capture_dir.empty()) {
        run_capture_scenario(app, capture_dir);
    } else {
        while (!g_shutdown_requested && LVGL_RUN_FLAGE && !app.quit_requested()) {
            app.tick();
            lv_timer_handler();
            usleep(5000);
        }
    }

    LVGL_RUN_FLAGE = 0;
    controller.shutdown();
    return 0;
}
