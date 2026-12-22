#ifdef __SWITCH2__
#include "switch2_build_id.hpp"
#endif
//
//  main.cpp
//  Moonlight
//
//  Created by XITRIX on 26.05.2021.
//

// Switch include only necessary for demo videos recording
#ifdef __SWITCH__
#include <switch.h>
#include <sys/stat.h>
#endif

#ifdef __PSV__
extern "C" {
// PVR_PSP2 allocates its EGL/GLES state from the Sony libc heap. Match the
// memory model used by working Borealis Vita applications such as wiliwili.
unsigned int _newlib_heap_size_user      = 220 * 1024 * 1024;
unsigned int _pthread_stack_default_user = 2 * 1024 * 1024;
unsigned int sceLibcHeapSize             = 24 * 1024 * 1024;
}
#endif

#include <cstdlib>
#include <filesystem>

#include <borealis.hpp>
#include <string>

#include "add_host_tab.hpp"
#if defined(__SWITCH__) && (defined(ENABLE_NETBIRD) || defined(ENABLE_WIREGUARD) || defined(ENABLE_TAILSCALE))
#include "remote_access/RemoteAccessManager.hpp"
#include "remote_access/providers/NetBirdProvider.hpp"
#include "remote_access/providers/TailscaleProvider.hpp"
#include "remote_access/providers/WireGuardProvider.hpp"
#include <memory>
#endif
#include "artemis_settings_tab.hpp"
#include "host_tab.hpp"
#include "link_cell.hpp"
#include "main_activity.hpp"
#include "main_tabs_view.hpp"
#include "performance_tab.hpp"
#include "settings_tab.hpp"
#include "wifi_performance_graph.hpp"
#include "views/boolean_slider_cell.hpp"

#include "DiscoverManager.hpp"
#include "MoonlightSession.hpp"
#include "Settings.hpp"
#include "SwitchMoonlightSessionDecoderAndRenderProvider.hpp"
#if defined(__SWITCH__) && (defined(ENABLE_NETBIRD) || defined(ENABLE_WIREGUARD) || defined(ENABLE_TAILSCALE))
#include "vpn/WireGuardManager.hpp"
#endif


#if defined(_WIN32) && defined(__SDL2__)
#include <SDL.h>
#define SDL_MAIN
#endif

#if defined(__SDL3__)
#include <SDL3/SDL_main.h>
#elif defined(__SDL2__)
#include <SDL_main.h>
#endif
#include <main_args.hpp>

using namespace brls::literals; // for _i18n

#ifdef __SWITCH__
namespace {

s32 selectAllowedSwitchCore(u64 affinityMask, int ordinal) {
    s32 lastAllowedCore = -1;

    for (s32 core = 0; core < 64; core++)
    {
        if ((affinityMask & (1ULL << core)) == 0) {
            continue;
        }

        lastAllowedCore = core;
        if (ordinal == 0) {
            return core;
        }

        ordinal--;
    }

    return lastAllowedCore;
}

void preferSwitchCore(int ordinal) {
    s32 preferredCore = -1;
    u64 affinityMask = 0;
    if (R_FAILED(svcGetThreadCoreMask(&preferredCore, &affinityMask, CUR_THREAD_HANDLE))) {
        return;
    }

    s32 targetCore = selectAllowedSwitchCore(affinityMask, ordinal);
    if (targetCore >= 0 && targetCore != preferredCore) {
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, targetCore, static_cast<u32>(affinityMask));
    }
}

} // namespace
#endif

int main(int argc, char* argv[]) {
#ifdef __SWITCH2__
    // Keep diagnostics available after a failed launch or streaming session.
    mkdir("sdmc:/switch/Moonlight-Switch", 0777);
    if (FILE* log = fopen("sdmc:/switch/Moonlight-Switch/startup.log", "w"))
    {
        setvbuf(log, nullptr, _IONBF, 0);
        brls::Logger::setLogOutput(log);
        dup2(fileno(log), fileno(stderr));
        setvbuf(stderr, nullptr, _IONBF, 0);
    }
    brls::Logger::info("SWITCH2_BUILD: id={} renderer=native-vulkan", MOONLIGHT_SWITCH2_BUILD_ID);
    brls::Logger::info(
        "Switch 2 startup: libounce, native Vulkan UI/video over OunceVK; H.264/AV1 hardware available; HEVC software");
#endif
    // Enable recording for Twitter memes
#ifdef __SWITCH__
    appletInitializeGamePlayRecording();
    appletSetWirelessPriorityMode(AppletWirelessPriorityMode_OptimizedForWlan);

    // Keep the UI loop away from the hottest streaming worker core.
    preferSwitchCore(0);

    // Keep the main thread above others so that the program stays responsive
    // when doing software decoding
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x20);

    // auto at = appletGetAppletType();
    // g_application_mode = at == AppletType_Application || at == AppletType_SystemApplication;

    // // To get access to /dev/nvhost-nvjpg, we need nvdrv:{a,s,t}
    // // However, nvdrv:{a,s} have limited address space for gpu mappings
    // extern u32 __nx_nv_service_type, __nx_nv_transfermem_size;
    // __nx_nv_service_type     = NvServiceType_Factory;
    // __nx_nv_transfermem_size = (g_application_mode ? 16 : 3) * 0x100000;
#endif

    // Set log level
    // We recommend to use INFO for real apps
    brls::Logger::setLogLevel(brls::LogLevel::LOG_DEBUG);

    // Apply persisted UI language before Borealis loads translations.
    const auto appLocale = Settings::peek_app_locale();
    brls::Platform::APP_LOCALE_DEFAULT =
        appLocale == "auto" ? brls::LOCALE_AUTO : appLocale;

    // Init the app and i18n
    if (!brls::Application::init()) {
        brls::Logger::error("Unable to init Borealis application");
        return EXIT_FAILURE;
    }

    registerDeepLinkHandler();

#if defined(PLATFORM_VISIONOS)
    brls::Application::setMaximumUIScale(1.0f);
#endif

    MoonlightSession::set_provider(
            new SwitchMoonlightSessionDecoderAndRenderProvider());

    brls::Application::createWindow("title"_i18n);

#ifdef __SWITCH__
    // Present once per display refresh. This keeps both the UI and streamed
    // video synchronized to the Switch display instead of exposing partial frames.
    brls::Application::setSwapInterval(1);
#endif

    auto home = Application::getPlatform()->getHomeDirectory("Artemis-Switch");
    {
        const auto legacy =
            Application::getPlatform()->getHomeDirectory("Moonlight-Switch");
        std::error_code ec;
        const auto artemisSettings =
            std::filesystem::path(home) / "settings.json";
        const auto legacySettings =
            std::filesystem::path(legacy) / "settings.json";
        if (!std::filesystem::exists(artemisSettings, ec) &&
            std::filesystem::exists(legacySettings, ec)) {
            std::filesystem::create_directories(home, ec);
            for (const char* name :
                 {"settings.json", "profile.json", "artemis_profiles.json"}) {
                const auto src = std::filesystem::path(legacy) / name;
                const auto dst = std::filesystem::path(home) / name;
                if (std::filesystem::exists(src, ec) &&
                    !std::filesystem::exists(dst, ec)) {
                    std::filesystem::copy_file(src, dst, ec);
                }
            }
            const auto legacyKey = std::filesystem::path(legacy) / "key";
            const auto artemisKey = std::filesystem::path(home) / "key";
            if (std::filesystem::exists(legacyKey, ec) &&
                !std::filesystem::exists(artemisKey, ec)) {
                std::filesystem::copy(legacyKey, artemisKey,
                                      std::filesystem::copy_options::recursive,
                                      ec);
            }
            if (!std::filesystem::exists(artemisSettings, ec))
                home = legacy;
        }
    }
    Settings::instance().set_working_dir(home);
    Settings::instance().set_launch_path(argc > 0 ? argv[0] : "");
    brls::Logger::info("Working dir, {}", home);

#if defined(__SWITCH__) && (defined(ENABLE_NETBIRD) || defined(ENABLE_WIREGUARD) || defined(ENABLE_TAILSCALE))
    if (Settings::instance().wireguard_config_path().empty()) {
        Settings::instance().set_wireguard_config_path(
            WireGuardManager::default_config_path());
    }

    // Both providers are compiled into every Switch build, so both are always
    // registered. Whether either one connects is a runtime setting.
    RemoteAccessManager::instance().registerProvider(
        std::make_unique<WireGuardProvider>());
    RemoteAccessManager::instance().registerProvider(
        std::make_unique<NetBirdProvider>());
    RemoteAccessManager::instance().registerProvider(
        std::make_unique<TailscaleProvider>());

    brls::Logger::info("Remote access: WireGuard backend {}, NetBird backend {}, Tailscale backend experimental",
                       WireGuardManager::instance().backend_is_real() ? "real" : "STUB",
                       "real");

    if (Settings::instance().remote_access_auto_connect()) {
        const auto providerId = remoteAccessProviderRuntimeId(
            Settings::instance().remote_access_provider());
        if (!providerId.empty()) {
            // A failure here surfaces in the Remote Access status row; it must
            // not block startup.
            RemoteAccessManager::instance().selectAndStartProvider(providerId);
        }
    }
#endif

    // Have the application register an action on every activity that will quit
    // when you press BUTTON_START
    brls::Application::setGlobalQuit(false);
    brls::Application::setFPSStatus(false);

    // Register custom views (including tabs, which are views)
    brls::Application::registerXMLView("BooleanSliderCell", BooleanSliderCell::create);
    brls::Application::registerXMLView("LinkCell", LinkCell::create);

    brls::Application::registerXMLView("MainTabs", MainTabs::create);
    brls::Application::registerXMLView("HostTab", HostTab::create);
    brls::Application::registerXMLView("AddHostTab", AddHostTab::create);
    brls::Application::registerXMLView("ArtemisSettingsTab", ArtemisSettingsTab::create);
    brls::Application::registerXMLView("SettingsTab", SettingsTab::create);
    brls::Application::registerXMLView("PerformanceTab", PerformanceTab::create);
    brls::Application::registerXMLView("WifiPerformanceGraph", WifiPerformanceGraph::create);

    // Add custom values to the theme
    brls::Theme::getLightTheme().addColor("captioned_image/caption",
                                   nvgRGB(2, 176, 183));
    brls::Theme::getDarkTheme().addColor("captioned_image/caption",
                                  nvgRGB(51, 186, 227));

    // Add custom values to the style
    brls::getStyle().addMetric("about/padding_top_bottom", 50);
    brls::getStyle().addMetric("about/padding_sides", 75);
    brls::getStyle().addMetric("about/description_margin", 50);

    // Create and push the main activity to the stack if cannot run game from arguments
    if (!startFromArgs(argc, argv)) {
        brls::Application::pushActivity(new MainActivity());
    }

    brls::Application::enableDebuggingView(Settings::instance().write_log());
    brls::Application::setSwapABInputKeys(Settings::instance().swap_ui_ab());
    brls::Application::setSwapXYInputKeys(Settings::instance().swap_ui_xy());

    // Run the app. The Vita development loop waits for this marker so a
    // successful launch means at least one complete Borealis frame rendered.
#ifdef __PSV__
    bool vitaHealthReported = false;
#endif
    while (brls::Application::mainLoop()) {
#ifdef __SWITCH2__
        static bool switch2Ready = false;
        if (!switch2Ready)
        {
            brls::Logger::info("SWITCH2_HEALTH: first UI frame completed");
            switch2Ready = true;
        }
#endif
#ifdef __PSV__
        if (!vitaHealthReported) {
            brls::Logger::info("VITA_HEALTH: READY");
            vitaHealthReported = true;
        }
#endif
#if defined(__SWITCH__) && (defined(ENABLE_NETBIRD) || defined(ENABLE_WIREGUARD) || defined(ENABLE_TAILSCALE))
        // Single central pump for every remote-access provider. lwIP timers,
        // WireGuard keepalives and TCP retransmission all depend on this
        // running every frame, so it must not live in a settings page or in
        // the discovery/streaming paths.
        RemoteAccessManager::instance().poll();
#endif
    }

#if defined(__SWITCH__) && (defined(ENABLE_NETBIRD) || defined(ENABLE_WIREGUARD) || defined(ENABLE_TAILSCALE))
    // Never leave a tunnel or its worker threads running past the main loop.
    RemoteAccessManager::instance().stopActiveProvider();
#endif

    // Exit
#if defined(PLATFORM_TVOS)
    exit(0);
#endif
    
    return EXIT_SUCCESS;
}
