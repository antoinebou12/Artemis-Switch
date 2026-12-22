#pragma once

#include "remote_access_provider_id.hpp"

#include "HostDeviceOs.hpp"
#include "HostRecordIdentity.hpp"
#include "Singleton.hpp"
#include "UsableMac.hpp"
#include <borealis.hpp>
#include "../host/HostEndpoints.hpp"
#include "../streaming/StreamAspectRatio.hpp"
#include <map>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>
#ifdef __SWITCH__
#include <borealis/platforms/switch/half_joycon_mapping.hpp>
#endif

enum VideoCodec : int { H264, H265, AV1 };
std::string getVideoCodecName(VideoCodec codec);

enum UpscalingMode : int {
    UPSCALING_OFF = 0,
    UPSCALING_METALFX = 1,
    UPSCALING_FSR1 = 2,
    UPSCALING_SGSR1 = 3,
    UPSCALING_NIS = 4,
};

enum StreamAudioConfiguration : int {
    STREAM_AUDIO_STEREO = 0,
    STREAM_AUDIO_51_SURROUND = 1,
};

enum AudioBackend : int {
    SDL,
#ifdef __SWITCH__
    AUDREN,
#endif
};

enum KeyboardType : int { COMPACT, FULLSIZED, NUMPAD };

enum class DebugStatsCorner : int {
    TOP_LEFT = 0,
    TOP_RIGHT = 1,
    BOTTOM_LEFT = 2,
    BOTTOM_RIGHT = 3,
};

enum class ButtonOverrideType : int { NONE, SCREENSHOT, HOME, CHAT };

enum class StreamStatsMode : int { OFF, COMPACT, DETAILED };

enum class PowerProfile : int { AUTO, BATTERY_SAVER, PERFORMANCE };

// Values match the controller type identifiers in the Moonlight protocol.
enum class ReportedControllerType : int { AUTOMATIC = 0,
                                          XBOX = 1,
                                          PLAYSTATION = 2,
                                          NINTENDO = 3 };

// Settings and profile files can hold anything; unknown values are automatic.
inline ReportedControllerType reported_controller_type_from_int(long long value) {
    return value >= static_cast<int>(ReportedControllerType::AUTOMATIC) &&
                   value <= static_cast<int>(ReportedControllerType::NINTENDO)
               ? static_cast<ReportedControllerType>(value)
               : ReportedControllerType::AUTOMATIC;
}

struct KeyMappingLayout {
    std::string title;
    bool editable;
    std::map<int, int> mapping;
};

struct KeyComboOptions {
    int holdTime;
    std::vector<brls::ControllerButton> buttons;
};

struct App {
    std::string name;
    int app_id;
};

struct Host {
    std::string address;
    std::string remoteAddress;
    std::string hostname;
    std::string mac;
    std::string serverCert;
    std::vector<App> favorites;
    std::vector<HostEndpoint> endpoints;

    [[nodiscard]] std::vector<std::string> connection_addresses() const {
        return ordered_connection_addresses(endpoints, address, remoteAddress);
    }

    [[nodiscard]] std::string preferred_address() const {
        const auto addresses = connection_addresses();
        return addresses.empty() ? "" : addresses.front();
    }

    [[nodiscard]] bool has_address(const std::string& value) const {
        if (value.empty()) {
            return false;
        }
        for (const auto& candidate : connection_addresses()) {
            if (candidate == value) {
                return true;
            }
        }
        return false;
    }

    void ensure_endpoints() {
        if (endpoints.empty()) {
            endpoints = endpoints_or_legacy(endpoints, address, remoteAddress);
        }
        sync_legacy_fields_from_endpoints(endpoints, address, remoteAddress);
    }

    void add_endpoint(const std::string& label, const std::string& endpointAddress) {
        add_host_endpoint(endpoints, address, remoteAddress, label,
                          endpointAddress);
    }
};

inline bool hosts_match(const Host& lhs, const Host& rhs) {
    if (is_usable_mac(lhs.mac) && is_usable_mac(rhs.mac) &&
        normalize_mac_key(lhs.mac) == normalize_mac_key(rhs.mac))
        return true;

    auto shares_address = [&]() {
        for (const auto& address : lhs.connection_addresses()) {
            if (rhs.has_address(address))
                return true;
        }
        return false;
    };

    // Same PC name + same IP (or shared endpoint) is the same host.
    if (!lhs.hostname.empty() && lhs.hostname == rhs.hostname &&
        shares_address())
        return true;

    // When either side lacks a usable MAC, fall back to address identity.
    if (!is_usable_mac(lhs.mac) || !is_usable_mac(rhs.mac))
        return shares_address();

    return false;
}

inline bool hosts_match_for_upsert(const Host& lhs, const Host& rhs) {
    return hosts_match(lhs, rhs) ||
           hosts_share_display_name(lhs.hostname, rhs.hostname);
}

class Settings : public Singleton<Settings> {
  public:
    [[nodiscard]] std::string working_dir() const { return m_working_dir; }

    void set_working_dir(const std::string& working_dir);

    [[nodiscard]] std::string launch_path() const { return m_launch_path; }
    void set_launch_path(const std::string& launch_path) { m_launch_path = launch_path; }

    [[nodiscard]] std::string key_dir() const { return m_key_dir; }

    [[nodiscard]] std::string boxart_dir() const { return m_boxart_dir; }

    [[nodiscard]] std::string log_path() const { return m_log_path; }

    [[nodiscard]] std::string gamepad_mapping_path() const { return m_gamepad_mapping_path; }

    [[nodiscard]] std::vector<Host> hosts() const { return m_hosts; }

    void add_host(const Host& host);
    void remove_host(const Host& host);
    // Certificate saved for this host, empty if it isn't saved or not pinned
    [[nodiscard]] std::string server_cert(const Host& host) const;

    void add_favorite(const Host& host, const App& app);
    void remove_favorite(const Host& host, int app_id);
    bool is_favorite(const Host& host, int app_id);
    bool has_any_favorite();

    [[nodiscard]] int resolution() const { return m_resolution; }
    void set_resolution(int resolution) { m_resolution = resolution; }

    [[nodiscard]] artemis::streaming::StreamAspectRatio aspect_ratio() const {
        return m_aspect_ratio;
    }
    void set_aspect_ratio(artemis::streaming::StreamAspectRatio aspect) {
        m_aspect_ratio = artemis::streaming::normalizeAspectRatio(aspect);
    }

    [[nodiscard]] int native_resolution_scale() const {
        return m_native_resolution_scale;
    }
    void set_native_resolution_scale(int native_resolution_scale) {
        switch (native_resolution_scale) {
        case 50:
        case 75:
        case 100:
        case 200:
            m_native_resolution_scale = native_resolution_scale;
            break;
        default:
            m_native_resolution_scale = 100;
            break;
        }
    }

    [[nodiscard]] int fps() const { return m_fps; }
    void set_fps(int fps) { m_fps = fps; }

    // 0 = derive from fps * 100. Non-zero enables Sunshine/Apollo fractional
    // NTSC pacing (e.g. 5994 for 59.94 Hz).
    [[nodiscard]] int client_refresh_rate_x100() const {
        return m_client_refresh_rate_x100;
    }
    void set_client_refresh_rate_x100(int value) {
        m_client_refresh_rate_x100 = value < 0 ? 0 : value;
    }

    [[nodiscard]] VideoCodec video_codec() const { return m_video_codec; }
    void set_video_codec(VideoCodec video_codec) { m_video_codec = video_codec; }

    [[nodiscard]] AudioBackend audio_backend() const { return m_audio_backend; }
    void set_audio_backend(AudioBackend audio_backend) { m_audio_backend = audio_backend; }

    [[nodiscard]] int bitrate() const { return m_bitrate; }
    void set_bitrate(int bitrate) { m_bitrate = bitrate; }

    [[nodiscard]] bool request_hdr() const { 
#ifdef SUPPORT_HDR
        return m_enable_hdr; 
#else
        return false; 
#endif
    }
    void set_request_hdr(bool request_hdr) { m_enable_hdr = request_hdr; }

    [[nodiscard]] bool upscaling() const {
#ifdef SUPPORT_UPSCALING
        return m_upscaling_mode != UPSCALING_OFF;
#else
        return false;
#endif
    }
    void set_upscaling(bool upscaling) {
#if defined(PLATFORM_APPLE) && !defined(PLATFORM_TVOS)
        m_upscaling_mode = upscaling ? UPSCALING_METALFX : UPSCALING_OFF;
#else
        m_upscaling_mode = upscaling ? UPSCALING_FSR1 : UPSCALING_OFF;
#endif
    }
    [[nodiscard]] UpscalingMode upscaling_mode() const {
#ifdef SUPPORT_UPSCALING
#if defined(PLATFORM_TVOS)
        return m_upscaling_mode == UPSCALING_OFF ? UPSCALING_OFF : UPSCALING_FSR1;
#else
        return m_upscaling_mode;
#endif
#else
        return UPSCALING_OFF;
#endif
    }
    void set_upscaling_mode(UpscalingMode mode) {
#if defined(PLATFORM_APPLE) && !defined(PLATFORM_TVOS)
        if (mode == UPSCALING_METALFX || mode == UPSCALING_FSR1)
            m_upscaling_mode = mode;
        else
            m_upscaling_mode = UPSCALING_OFF;
#elif defined(PLATFORM_SWITCH)
        if (mode == UPSCALING_FSR1 || mode == UPSCALING_SGSR1 ||
            mode == UPSCALING_NIS)
            m_upscaling_mode = mode;
        else
            m_upscaling_mode = UPSCALING_OFF;
#else
        m_upscaling_mode = mode == UPSCALING_OFF ? UPSCALING_OFF : UPSCALING_FSR1;
#endif
    }

        [[nodiscard]] bool dithering() const {
        #ifdef SUPPORT_UPSCALING
            return m_enable_dithering;
        #else
            return false;
        #endif
        }
        void set_dithering(bool dithering) { m_enable_dithering = dithering; }

        [[nodiscard]] float dithering_strength() const {
        #ifdef SUPPORT_UPSCALING
            return static_cast<float>(m_dithering_strength);
        #else
            return 3.0f;
        #endif
        }
        void set_dithering_strength(float strength) {
            if (strength < 1.0f)
                strength = 1.0f;
            else if (strength > 10.0f)
                strength = 10.0f;

            m_dithering_strength = static_cast<int>(strength + 0.5f);
        }

        [[nodiscard]] bool rcas() const {
        #ifdef SUPPORT_UPSCALING
            return m_enable_rcas;
        #else
            return false;
        #endif
        }
        void set_rcas(bool rcas) { m_enable_rcas = rcas; }

        [[nodiscard]] float rcas_strength() const {
        #ifdef SUPPORT_UPSCALING
            return static_cast<float>(m_rcas_strength) / 100.0f;
        #else
            return 0.2f;
        #endif
        }
        void set_rcas_strength(float strength) {
            if (strength < 0.0f)
                strength = 0.0f;
            else if (strength > 1.0f)
                strength = 1.0f;

            m_rcas_strength = static_cast<int>(strength * 100.0f);
        }

    [[nodiscard]] bool click_by_tap() const { return m_click_by_tap; }
    void set_click_by_tap(bool click_by_tap) { m_click_by_tap = click_by_tap; }

    void set_decoder_threads(int decoder_threads) { m_decoder_threads = decoder_threads; }
    [[nodiscard]] int decoder_threads() const { return m_decoder_threads; }

    void set_frames_queue_size(int frames_queue_size) { m_frames_queue_size = frames_queue_size; }
    [[nodiscard]] int frames_queue_size() const { return m_frames_queue_size; }

    void set_low_latency_pacing(bool value) { m_low_latency_pacing = value; }
    [[nodiscard]] bool low_latency_pacing() const { return m_low_latency_pacing; }

    void set_sops(bool sops) { m_sops = sops; }
    [[nodiscard]] bool sops() const { return m_sops; }

    void set_play_audio(bool play_audio) { m_play_audio = play_audio; }
    [[nodiscard]] bool play_audio() const { return m_play_audio; }

    void set_wireguard_enabled(bool enabled) { m_wireguard_enabled = enabled; }
    [[nodiscard]] bool wireguard_enabled() const { return m_wireguard_enabled; }

    void set_wireguard_config_path(std::string path) {
        m_wireguard_config_path = std::move(path);
    }
    [[nodiscard]] std::string wireguard_config_path() const {
        return m_wireguard_config_path;
    }

    // Remote access provider selection. "Off" means no tunnel is active; it
    // does NOT mean the feature was left out of the build -- WireGuard and
    // NetBird are compiled into every Switch NRO.
    void set_remote_access_provider(RemoteAccessProviderId provider) {
        m_remote_access_provider = provider;
    }
    [[nodiscard]] RemoteAccessProviderId remote_access_provider() const {
        return m_remote_access_provider;
    }

    void set_netbird_server(std::string server) {
        m_netbird_server = std::move(server);
    }
    [[nodiscard]] std::string netbird_server() const {
        return m_netbird_server;
    }

    // The setup key is a credential: never log it, never include it in
    // diagnostics output.
    void set_netbird_setup_key(std::string key) {
        m_netbird_setup_key = std::move(key);
    }
    [[nodiscard]] std::string netbird_setup_key() const {
        return m_netbird_setup_key;
    }

    // Legacy/debug static-bundle path. The normal NetBird path is a setup-key
    // login through netbird_init(); this is only a fallback.
    void set_netbird_config_path(std::string path) {
        m_netbird_config_path = std::move(path);
    }
    [[nodiscard]] std::string netbird_config_path() const {
        return m_netbird_config_path;
    }

    // Experimental: let Tailscale look for a direct UDP path (STUN + disco)
    // instead of relaying every packet through DERP. Off by default.
    void set_tailscale_direct_connections(bool enabled) {
        m_tailscale_direct_connections = enabled;
    }
    [[nodiscard]] bool tailscale_direct_connections() const {
        return m_tailscale_direct_connections;
    }

    void set_remote_access_prefer_lan(bool prefer) {
        m_remote_access_prefer_lan = prefer;
    }
    [[nodiscard]] bool remote_access_prefer_lan() const {
        return m_remote_access_prefer_lan;
    }

    // Experimental Tailscale control endpoint. Normally the TS2021 Noise key
    // is fetched over verified TLS; a manual override uses mkey: plus exactly
    // 64 lowercase hexadecimal characters.
    // An absent host or key keeps the provider fail-closed.
    void set_tailscale_control_host(std::string host) {
        m_tailscale_control_host = std::move(host);
    }
    [[nodiscard]] std::string tailscale_control_host() const {
        return m_tailscale_control_host;
    }
    void set_tailscale_control_port(std::uint16_t port) {
        m_tailscale_control_port = port;
    }
    [[nodiscard]] std::uint16_t tailscale_control_port() const {
        return m_tailscale_control_port;
    }
    void set_tailscale_control_public_key(std::string key) {
        m_tailscale_control_public_key = std::move(key);
    }
    [[nodiscard]] std::string tailscale_control_public_key() const {
        return m_tailscale_control_public_key;
    }
    void set_tailscale_hostname(std::string hostname) {
        m_tailscale_hostname = std::move(hostname);
    }
    [[nodiscard]] std::string tailscale_hostname() const {
        return m_tailscale_hostname;
    }
    // Only the location is persisted. The auth key itself is loaded directly
    // into transient provider memory and is never serialized by Settings.
    void set_tailscale_auth_key_path(std::string path) {
        m_tailscale_auth_key_path = std::move(path);
    }
    [[nodiscard]] std::string tailscale_auth_key_path() const {
        return m_tailscale_auth_key_path;
    }

    void set_remote_access_auto_connect(bool enabled) {
        m_remote_access_auto_connect = enabled;
    }
    [[nodiscard]] bool remote_access_auto_connect() const {
        return m_remote_access_auto_connect;
    }

    void set_show_host_web_config(bool enabled) {
        m_show_host_web_config = enabled;
    }
    [[nodiscard]] bool show_host_web_config() const {
        return m_show_host_web_config;
    }

    void set_show_performance_tab(bool enabled) {
        m_show_performance_tab = enabled;
    }
    [[nodiscard]] bool show_performance_tab() const {
        return m_show_performance_tab;
    }

    void set_host_device_os(HostDeviceOs os) { m_host_device_os = os; }
    [[nodiscard]] HostDeviceOs host_device_os() const { return m_host_device_os; }

    void set_stream_audio_configuration(StreamAudioConfiguration config) {
        m_stream_audio_configuration = config;
    }
    [[nodiscard]] StreamAudioConfiguration stream_audio_configuration() const {
        return m_stream_audio_configuration;
    }

    void set_terminate_app_on_disconnect(bool terminate_app_on_disconnect) {
        m_terminate_app_on_disconnect = terminate_app_on_disconnect;
    }
    [[nodiscard]] bool terminate_app_on_disconnect() const {
        return m_terminate_app_on_disconnect;
    }

    void set_encrypt_video(bool encrypt_video) {
        m_encrypt_video = encrypt_video;
    }
    [[nodiscard]] bool encrypt_video() const {
        return m_encrypt_video;
    }

    void set_write_log(bool write_log) { m_write_log = write_log; }
    [[nodiscard]] bool write_log() const { return m_write_log; }

    void set_swap_ui_ab(bool value) { m_swap_ui_ab = value; }
    [[nodiscard]] bool swap_ui_ab() const { return m_swap_ui_ab; }

    void set_swap_ui_xy(bool value) { m_swap_ui_xy = value; }
    [[nodiscard]] bool swap_ui_xy() const { return m_swap_ui_xy; }

    // Legacy combined helper used by older callers / migration.
    void set_swap_ui_keys(bool swap_ui_keys) {
        m_swap_ui_ab = swap_ui_keys;
        m_swap_ui_xy = swap_ui_keys;
    }
    [[nodiscard]] bool swap_ui_keys() const {
        return m_swap_ui_ab || m_swap_ui_xy;
    }

    void set_stream_stats_mode(StreamStatsMode mode) { m_stream_stats_mode = mode; }
    [[nodiscard]] StreamStatsMode stream_stats_mode() const { return m_stream_stats_mode; }

    void set_power_profile(PowerProfile profile) { m_power_profile = profile; }
    [[nodiscard]] PowerProfile power_profile() const { return m_power_profile; }

    void set_swap_joycon_stick_to_dpad(bool value) { m_swap_joycon_stick_to_dpad = value; }
    [[nodiscard]] bool swap_joycon_stick_to_dpad() const { return m_swap_joycon_stick_to_dpad; }

    void set_swap_mouse_keys(bool swap_mouse_keys) { m_swap_mouse_keys = swap_mouse_keys; }
    [[nodiscard]] bool touchscreen_mouse_mode() const { return m_touchscreen_mouse_mode; }

    void set_touchscreen_mouse_mode(bool touchscreen_mouse_mode) { m_touchscreen_mouse_mode = touchscreen_mouse_mode; }
    [[nodiscard]] bool swap_mouse_keys() const { return m_swap_mouse_keys; }

    void set_swap_mouse_scroll(bool swap_mouse_scroll) { m_swap_mouse_scroll = swap_mouse_scroll; }
    [[nodiscard]] bool swap_mouse_scroll() const { return m_swap_mouse_scroll; }

    void set_swap_mouse_sticks(bool swap_mouse_sticks) { m_swap_mouse_sticks = swap_mouse_sticks; }
    [[nodiscard]] bool swap_mouse_sticks() const { return m_swap_mouse_sticks; }

    void set_guide_key_options(KeyComboOptions options) { m_guide_key_options = std::move(options); }
    [[nodiscard]] KeyComboOptions guide_key_options() const { return m_guide_key_options; }

    void set_overlay_options(KeyComboOptions options) { m_overlay_options = std::move(options); }
    [[nodiscard]] KeyComboOptions overlay_options() const { return m_overlay_options; }

    void set_disable_overlay_swipe(bool disable) { m_disable_overlay_swipe = disable; }
    [[nodiscard]] bool disable_overlay_swipe() const { return m_disable_overlay_swipe; }

    void set_mouse_input_options(KeyComboOptions options) { m_mouse_input_options = std::move(options); }
    [[nodiscard]] KeyComboOptions mouse_input_options() const { return m_mouse_input_options; }

    void set_disconnect_options(KeyComboOptions options) { m_disconnect_options = std::move(options); }
    [[nodiscard]] KeyComboOptions disconnect_options() const { return m_disconnect_options; }

    void set_volume_amplification(bool allow) { m_volume_amplification = allow; }
    [[nodiscard]] bool get_volume_amplification() const { return m_volume_amplification; }

    void set_volume(int volume) { m_volume = volume; }
    [[nodiscard]] int get_volume() const { return m_volume; }

    void set_use_hw_decoding(bool hw_decoding) { m_use_hw_decoding = hw_decoding; }
    [[nodiscard]] bool use_hw_decoding() const {
#if defined(__SWITCH2__) || (defined(__linux__) && defined(PLATFORM_DESKTOP))
        return m_use_hw_decoding;
#else
        return true;
#endif
    }

    void set_keyboard_type(KeyboardType type) { m_keyboard_type = type; }
    [[nodiscard]] KeyboardType get_keyboard_type() const { return m_keyboard_type; }

    void set_overlay_system_button(ButtonOverrideType type) { m_overlay_system_button = type; }
    [[nodiscard]] ButtonOverrideType get_overlay_system_button() const { return m_overlay_system_button; }

    void set_guide_system_button(ButtonOverrideType type) { m_guide_system_button = type; }
    [[nodiscard]] ButtonOverrideType get_guide_system_button() const { return m_guide_system_button; }

    void set_keyboard_fingers(int fingers) { m_keyboard_fingers = fingers; }
    [[nodiscard]] int get_keyboard_fingers() const { return m_keyboard_fingers; }

    void set_keyboard_locale(int locale) { m_keyboard_locale = locale; }
    [[nodiscard]] int get_keyboard_locale() const { return m_keyboard_locale; }

    void set_app_locale(const std::string& locale);
    [[nodiscard]] std::string get_app_locale() const { return m_app_locale; }

    // Reads settings.app_locale before Application::init() when possible.
    static std::string peek_app_locale();

    void set_debug_stats_corner(DebugStatsCorner corner) {
        m_debug_stats_corner = corner;
    }
    [[nodiscard]] DebugStatsCorner get_debug_stats_corner() const {
        return m_debug_stats_corner;
    }

    void set_rumble_force(float rumble_force) { m_rumble_force = int(rumble_force * 100); }
    [[nodiscard]] float get_rumble_force() const { return float(m_rumble_force) / 100.f; }

    void set_mouse_speed_multiplier(int mouse_speed_multiplier);
    [[nodiscard]] int get_mouse_speed_multiplier() const { return m_mouse_speed_multiplier; }
    // Slider 0..100 maps to effective mouse speed 0.1x .. 2.0x.
    [[nodiscard]] float mouse_speed_scale() const {
        return 0.1f + (static_cast<float>(m_mouse_speed_multiplier) / 100.f) * 1.9f;
    }

    void set_mouse_scroll_multiplier(int percent);
    [[nodiscard]] float get_mouse_scroll_multiplier() const { return m_mouse_scroll_multiplier / 100.0f; }

    void set_deadzone_stick_left(float deadzone) { m_deadzone_stick_left = deadzone; }
    [[nodiscard]] float get_deadzone_stick_left() const { return m_deadzone_stick_left; }

    void set_deadzone_stick_right(float deadzone) { m_deadzone_stick_right = deadzone; }
    [[nodiscard]] float get_deadzone_stick_right() const { return m_deadzone_stick_right; }

    [[nodiscard]] ReportedControllerType reported_controller_type() const {
        return m_reported_controller_type;
    }
    void set_reported_controller_type(ReportedControllerType type) {
        m_reported_controller_type = type;
    }

    int get_current_mapping_layout();
    void set_current_mapping_layout(int layout) { m_current_mapping_layout = layout; }
#ifdef __SWITCH__
    const brls::HalfJoyConMapping& get_halfcon_mapping(brls::HalfJoyConSide side) const;
    void set_halfcon_mapping(brls::HalfJoyConSide side, const brls::HalfJoyConMapping& mapping);
#endif

    std::vector<KeyMappingLayout>* get_mapping_laouts() { return &m_mapping_laouts; }

    void load();
    void save();

  private:
    std::string m_working_dir;
    std::string m_launch_path;
    std::string m_key_dir;
    std::string m_boxart_dir;
    std::string m_log_path;
    std::string m_gamepad_mapping_path;

    std::vector<Host> m_hosts;
    int m_resolution = 720;
    artemis::streaming::StreamAspectRatio m_aspect_ratio =
        artemis::streaming::StreamAspectRatio::Ratio16x9;
    int m_native_resolution_scale = 100;
    int m_fps = 60;
    int m_client_refresh_rate_x100 = 0;
#if defined(__PSV__) || defined(__SWITCH2__)
    VideoCodec m_video_codec = H264;
#else
    VideoCodec m_video_codec = H265;
#endif
#ifdef __SWITCH__
    AudioBackend m_audio_backend = AUDREN;
#else
    AudioBackend m_audio_backend = SDL;
#endif
    int m_bitrate = 10000;
    bool m_enable_hdr = false;
    UpscalingMode m_upscaling_mode = UPSCALING_OFF;
    bool m_enable_dithering = false;
    int m_dithering_strength = 3;
    bool m_enable_rcas = true;
    int m_rcas_strength = 20;
    bool m_click_by_tap = false;
    int m_decoder_threads = 4;
    int m_frames_queue_size = 3;
    bool m_low_latency_pacing = false;
    bool m_sops = false;
    bool m_play_audio = false;
    bool m_wireguard_enabled = false;
    std::string m_wireguard_config_path;
    RemoteAccessProviderId m_remote_access_provider = RemoteAccessProviderId::Off;
    std::string m_netbird_server = "https://api.netbird.io:443";
    std::string m_netbird_setup_key;
    std::string m_netbird_config_path;
    std::string m_tailscale_control_host = "controlplane.tailscale.com";
    std::uint16_t m_tailscale_control_port = 443;
    std::string m_tailscale_control_public_key = "mkey:7d2792f9c98d753d2042471536801949104c247f95eac770f8fb321595e2173b";
    std::string m_tailscale_hostname = "artemis-switch";
    std::string m_tailscale_auth_key_path;
    bool m_remote_access_prefer_lan = true;
    bool m_tailscale_direct_connections = false;
    bool m_remote_access_auto_connect = false;
    bool m_show_host_web_config = true;
    bool m_show_performance_tab = true;
    HostDeviceOs m_host_device_os = HostDeviceOs::Windows;
    StreamAudioConfiguration m_stream_audio_configuration = STREAM_AUDIO_STEREO;
    bool m_terminate_app_on_disconnect = false;
    bool m_encrypt_video = true;
    bool m_write_log = false;
    bool m_swap_ui_ab = false;
    bool m_swap_ui_xy = false;
    StreamStatsMode m_stream_stats_mode = StreamStatsMode::OFF;
    PowerProfile m_power_profile = PowerProfile::AUTO;
    bool m_swap_joycon_stick_to_dpad = false;
    bool m_touchscreen_mouse_mode = false;
    bool m_swap_mouse_keys = false;
    bool m_swap_mouse_scroll = false;
    bool m_disable_overlay_swipe = false;
    bool m_swap_mouse_sticks = false;
    int m_rumble_force = 100;
    ReportedControllerType m_reported_controller_type = ReportedControllerType::AUTOMATIC;
    int m_volume = 100;
    bool m_use_hw_decoding = true;
    KeyboardType m_keyboard_type = COMPACT;
    ButtonOverrideType m_overlay_system_button = ButtonOverrideType::NONE;
    ButtonOverrideType m_guide_system_button = ButtonOverrideType::NONE;
    int m_keyboard_fingers = 3;
    int m_keyboard_locale = 0;
    std::string m_app_locale = "auto";
    DebugStatsCorner m_debug_stats_corner = DebugStatsCorner::TOP_LEFT;
    bool m_volume_amplification = false;
    int m_mouse_speed_multiplier = 47; // ~1.0x with 0.1 + progress*1.9
    int m_mouse_scroll_multiplier              = 100;
    int m_current_mapping_layout               = 0;
#ifdef __SWITCH__
    std::array<brls::HalfJoyConMapping, 2> m_halfcon_mappings
        = { brls::defaultHalfJoyConMapping(brls::HalfJoyConSide::LEFT),
              brls::defaultHalfJoyConMapping(brls::HalfJoyConSide::RIGHT) };
#endif
    std::vector<KeyMappingLayout> m_mapping_laouts;
    KeyComboOptions m_guide_key_options {
        .holdTime = 0,
        .buttons  = { },
    };
    KeyComboOptions m_overlay_options {
        .holdTime = 0,
        .buttons  = { brls::ControllerButton::BUTTON_BACK, brls::ControllerButton::BUTTON_START },
    };
    KeyComboOptions m_mouse_input_options{
        .holdTime = 0,
        .buttons = {},
    };
    KeyComboOptions m_disconnect_options{
        .holdTime = 0,
        .buttons = {},
    };

    float m_deadzone_stick_left = 0;
    float m_deadzone_stick_right = 0;

    void loadBaseLayouts();
};
