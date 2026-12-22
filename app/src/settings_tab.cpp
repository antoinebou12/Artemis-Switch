//
//  settings_tab.cpp
//  Moonlight
//
//  Created by XITRIX on 26.05.2021.
//

#ifdef PLATFORM_SWITCH
#include <borealis/platforms/switch/switch_input.hpp>
#endif

#include "settings_tab.hpp"
#include "Settings.hpp"
#include "MouseScrollSettings.hpp"
#include "SystemButtonSettings.hpp"
#include "helper.hpp"
#include "button_selecting_dialog.hpp"
#include "mapping_layout_editor.hpp"
#include "halfcon_mapping_view.hpp"
#include "UpscalingSupport.hpp"
#include "features/i18n/AppLocalePreference.hpp"
#include "features/input/InputSettingsStore.hpp"
#include "features/stream/BitrateSteps.hpp"
#include "features/video/UpscalingModeSelect.hpp"
#include "keyboard_view.hpp"
#include "StreamConfigProfileNormalize.hpp"
#ifdef __SWITCH2__
#include "Switch2VideoDecoder.hpp"
#endif
#include <cmath>
#include <iomanip>
#include <sstream>

#define SET_SETTING(n, func)                                                   \
    case n:                                                                    \
        Settings::instance().func;                                             \
        break;

#define GET_SETTINGS(combo_box, n, i)                                          \
    case n:                                                                    \
        combo_box->setSelection(i);                                            \
        break;

#define DEFAULT                                                                \
    default:                                                                   \
        break;

using namespace brls::literals;

namespace {
void updateStrengthControl(BooleanSliderCell* cell,
                           bool enabled, const std::string& detailText) {
    cell->setSliderVisibility(enabled ? brls::Visibility::VISIBLE
                                      : brls::Visibility::GONE);
    cell->setValueText(enabled ? detailText : "");
}

float sliderProgressToDitheringStrength(float progress) {
    return static_cast<float>(int(progress * 9.0f + 0.5f) + 1);
}

float ditheringStrengthToSliderProgress(float strength) {
    if (strength < 1.0f)
        strength = 1.0f;
    else if (strength > 10.0f)
        strength = 10.0f;

    return (strength - 1.0f) / 9.0f;
}

std::string getDitheringStrengthText(float strength) {
    return std::to_string(int(strength));
}

std::string getRcasStrengthText(float strength) {
    return std::to_string(int(strength * 100.0f)) + "%";
}

#ifdef __SWITCH2__
int codecFormats(VideoCodec codec) {
    switch (codec) {
    case H265:
        return VIDEO_FORMAT_MASK_H265;
    case AV1:
        return VIDEO_FORMAT_MASK_AV1;
    default:
        return VIDEO_FORMAT_MASK_H264;
    }
}
#endif
}

#if defined(__SWITCH__)
std::vector<std::string> audio_backends {
    "Audren",
};
#elif defined(__SDL2__) || defined(__SDL3__)
std::vector<std::string> audio_backends {
#if defined(__SDL3__)
    "SDL3",
#else
    "SDL2",
#endif
};
#else
std::vector<std::string> audio_backends;
#endif


SettingsTab::SettingsTab() {
    // Inflate the tab from the XML file
    this->inflateFromXMLRes("xml/tabs/settings.xml");

    {
        const auto locales = artemis::i18n::available_app_locales();
        std::vector<std::string> labels;
        labels.reserve(locales.size());
        int selected = 0;
        const auto current = Settings::instance().get_app_locale();
        for (size_t i = 0; i < locales.size(); i++) {
            if (locales[i].code == "auto") {
                labels.push_back("settings/language_system"_i18n);
            } else {
                labels.push_back(locales[i].label);
            }
            if (locales[i].code == current) {
                selected = static_cast<int>(i);
            }
        }
        appLocale->init("settings/language"_i18n, labels, selected,
                        [locales](int index) {
                            if (index < 0 ||
                                index >= static_cast<int>(locales.size())) {
                                return;
                            }
                            Settings::instance().set_app_locale(
                                locales[static_cast<size_t>(index)].code);
                            Settings::instance().save();
                            requestAppRestart();
                        });
    }

    std::vector<std::string> resolutions = {
        "settings/resolution_native"_i18n,
        "360p",
        "480p",
        "540p",
        "720p",
        "1080p",
#if !defined(__PSV__)
        "settings/resolution_1440p"_i18n,
#endif
#ifdef __SWITCH2__
        "2160p (4K)",
#endif
    };
    resolution->setText("settings/resolution"_i18n);
    resolution->setData(resolutions);
    switch (Settings::instance().resolution()) {
        GET_SETTINGS(resolution, -1, 0);
        GET_SETTINGS(resolution, 360, 1);
        GET_SETTINGS(resolution, 480, 2);
        GET_SETTINGS(resolution, 540, 3);
        GET_SETTINGS(resolution, 720, 4);
        GET_SETTINGS(resolution, 1080, 5);
#if !defined(__PSV__)
        GET_SETTINGS(resolution, 1440, 6);
#endif
#ifdef __SWITCH2__
        GET_SETTINGS(resolution, 2160, 7);
#endif
        DEFAULT;
    }

    aspectRatio->setText("settings/aspect_ratio"_i18n);
    aspectRatio->setData({"settings/aspect_ratio_16_9"_i18n,
                          "settings/aspect_ratio_4_3"_i18n});
    aspectRatio->setSelection(
        Settings::instance().aspect_ratio() ==
                artemis::streaming::StreamAspectRatio::Ratio4x3
            ? 1
            : 0);
    aspectRatio->getEvent()->subscribe([](int selected) {
        Settings::instance().set_aspect_ratio(
            selected == 1 ? artemis::streaming::StreamAspectRatio::Ratio4x3
                          : artemis::streaming::StreamAspectRatio::Ratio16x9);
        Settings::instance().save();
    });

    std::vector<std::string> nativeResolutionScales = {
        "0.5x", "0.75x", "1.0x",
#if !defined(__PSV__)
        "2.0x",
#endif
    };
    resolutionScale->setText("settings/resolution_scale"_i18n);
    resolutionScale->setData(nativeResolutionScales);
    switch (Settings::instance().native_resolution_scale()) {
        GET_SETTINGS(resolutionScale, 50, 0);
        GET_SETTINGS(resolutionScale, 75, 1);
        GET_SETTINGS(resolutionScale, 100, 2);
#if !defined(__PSV__)
        GET_SETTINGS(resolutionScale, 200, 3);
#endif
        default:
            resolutionScale->setSelection(2);
            break;
    }
    auto updateNativeResolutionScaleVisibility = [this]() {
        resolutionScale->setVisibility(
            resolution->getSelection() == 0 ? brls::Visibility::VISIBLE
                                            : brls::Visibility::GONE);
    };
    auto updateResolutionLagWarning = [this]() {
        const bool warn = artemis::streaming::highResolutionMayLag(
            Settings::instance().resolution(),
            Settings::instance().native_resolution_scale());
        resolutionLagWarning->setVisibility(
            warn ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    };
    updateNativeResolutionScaleVisibility();
    updateResolutionLagWarning();
    resolutionScale->getEvent()->subscribe(
        [updateResolutionLagWarning](int selected) {
        switch (selected) {
            SET_SETTING(0, set_native_resolution_scale(50));
            SET_SETTING(1, set_native_resolution_scale(75));
            SET_SETTING(2, set_native_resolution_scale(100));
#if !defined(__PSV__)
            SET_SETTING(3, set_native_resolution_scale(200));
#endif
            DEFAULT;
        }
        updateResolutionLagWarning();
    });

#ifdef SUPPORT_UPSCALING
    if (!isVideoUpscalingSupported()) {
        imageAdjustmentsHeader->removeFromSuperView(true);
        dithering->removeFromSuperView(true);
        upscaling->removeFromSuperView(true);
        upscalingMode->removeFromSuperView(true);
        rcas->removeFromSuperView(true);
    } else {
        // Dithering only masks upscaler banding, and the renderer now ignores
        // it while upscaling is off, so the cell follows the mode selector
        // instead of sitting there looking live with no effect.
        auto updateDitheringControls = [this](bool enabled) {
            const bool upscalingOn = Settings::instance().upscaling();
            dithering->setEnabled(upscalingOn);
            updateStrengthControl(dithering, upscalingOn && enabled,
                                  getDitheringStrengthText(
                                      Settings::instance().dithering_strength()));
        };
        auto updateRcasControls = [this](bool enabled) {
            updateStrengthControl(rcas, enabled,
                                  getRcasStrengthText(
                                      Settings::instance().rcas_strength()));
        };

        dithering->init("settings/dithering"_i18n, Settings::instance().dithering(),
                        [updateDitheringControls](bool value) {
                            Settings::instance().set_dithering(value);
                            updateDitheringControls(value);
                        });
        const float ditheringStrength = Settings::instance().dithering_strength();
        dithering->getProgressEvent()->subscribe([this](float value) {
            const float strength = sliderProgressToDitheringStrength(value);
            Settings::instance().set_dithering_strength(strength);
            updateStrengthControl(dithering,
                                  Settings::instance().dithering(),
                                  getDitheringStrengthText(strength));
        });
        dithering->setProgress(
            ditheringStrengthToSliderProgress(ditheringStrength));
        updateDitheringControls(Settings::instance().dithering());

        // Prefer an explicit Off/FSR1 (and MetalFX on Apple) selector so the
        // ENABLE_UPSCALING path is discoverable as FSR1/RCAS rather than a
        // vague boolean. BooleanCell is removed wherever the selector is shown.
        upscaling->removeFromSuperView(true);
#if defined(PLATFORM_APPLE) && !defined(PLATFORM_TVOS)
        constexpr bool kMetalFxChoices = true;
        upscalingMode->init(
            "settings/upscaling"_i18n,
            {"hints/off"_i18n, "MetalFX", "FSR1"},
            artemis::video::upscaling_selector_index(
                (int)Settings::instance().upscaling_mode(), kMetalFxChoices),
            [](int value) {
                Settings::instance().set_upscaling_mode((UpscalingMode)
                    artemis::video::upscaling_mode_from_selector(value, true));
            });
#elif defined(PLATFORM_SWITCH)
        upscalingMode->init(
            "settings/upscaling"_i18n,
            {"hints/off"_i18n, "FSR1", "SGSR1", "NIS"},
            artemis::video::switch_upscaling_selector_index(
                static_cast<int>(Settings::instance().upscaling_mode())),
            [updateDitheringControls](int value) {
                Settings::instance().set_upscaling_mode(static_cast<UpscalingMode>(
                    artemis::video::switch_upscaling_mode_from_selector(value)));
                updateDitheringControls(Settings::instance().dithering());
            });
#else
        constexpr bool kMetalFxChoices = false;
        upscalingMode->init(
            "settings/upscaling"_i18n,
            {"hints/off"_i18n, "FSR1"},
            artemis::video::upscaling_selector_index(
                (int)Settings::instance().upscaling_mode(), kMetalFxChoices),
            [](int value) {
                Settings::instance().set_upscaling_mode((UpscalingMode)
                    artemis::video::upscaling_mode_from_selector(value, false));
            });
#endif
        rcas->init("settings/rcas_sharpening"_i18n, Settings::instance().rcas(),
                   [updateRcasControls](bool value) {
                       Settings::instance().set_rcas(value);
                       updateRcasControls(value);
                   });

        const float rcasStrength = Settings::instance().rcas_strength();
        rcas->getProgressEvent()->subscribe([this](float value) {
            Settings::instance().set_rcas_strength(value);
            updateStrengthControl(rcas,
                                  Settings::instance().rcas(),
                                  getRcasStrengthText(value));
        });
        rcas->setProgress(rcasStrength);
        updateRcasControls(Settings::instance().rcas());
    }
#else
    imageAdjustmentsHeader->removeFromSuperView(true);
    dithering->removeFromSuperView(true);
    upscaling->removeFromSuperView(true);
    upscalingMode->removeFromSuperView(true);
    rcas->removeFromSuperView(true);
#endif

    resolution->getEvent()->subscribe([this, updateNativeResolutionScaleVisibility,
                                       updateResolutionLagWarning](int selected) {
        switch (selected) {
            SET_SETTING(0, set_resolution(-1));
            SET_SETTING(1, set_resolution(360));
            SET_SETTING(2, set_resolution(480));
            SET_SETTING(3, set_resolution(540));
            SET_SETTING(4, set_resolution(720));
            SET_SETTING(5, set_resolution(1080));
#if !defined(__PSV__)
            SET_SETTING(6, set_resolution(1440));
#endif
#ifdef __SWITCH2__
            SET_SETTING(7, set_resolution(2160));
#endif
            DEFAULT;
        }
        updateNativeResolutionScaleVisibility();
        updateResolutionLagWarning();
    });

#if defined(__PSV__)
    std::vector<std::string> fpss = {
        "24",
        "30",
        "40",
        "50",
        "60",
    };
#else
    std::vector<std::string> fpss = {
        "30",
        "40",
        "60",
        "90",
        "120",
    };
#endif
    fps->setText("settings/fps"_i18n);
    fps->setData(fpss);
    switch (Settings::instance().fps()) {
#if defined(__PSV__)
        GET_SETTINGS(fps, 24, 0);
        GET_SETTINGS(fps, 30, 1);
        GET_SETTINGS(fps, 40, 2);
        GET_SETTINGS(fps, 50, 3);
        GET_SETTINGS(fps, 60, 4);
#else
        GET_SETTINGS(fps, 30, 0);
        GET_SETTINGS(fps, 40, 1);
        GET_SETTINGS(fps, 60, 2);
        GET_SETTINGS(fps, 90, 3);
        GET_SETTINGS(fps, 120, 4);
#endif
        DEFAULT;
    }
    fps->getEvent()->subscribe([](int selected) {
        switch (selected) {
#if defined(__PSV__)
            SET_SETTING(0, set_fps(24));
            SET_SETTING(1, set_fps(30));
            SET_SETTING(2, set_fps(40));
            SET_SETTING(3, set_fps(50));
            SET_SETTING(4, set_fps(60));
#else
            SET_SETTING(0, set_fps(30));
            SET_SETTING(1, set_fps(40));
            SET_SETTING(2, set_fps(60));
            SET_SETTING(3, set_fps(90));
            SET_SETTING(4, set_fps(120));
#endif
            DEFAULT;
        }
    });

    std::vector<std::string> decoders = {"settings/zero_threads"_i18n, "2", "3",
                                         "4"};
    decoder->setText("settings/decoder_threads"_i18n);
    decoder->setData(decoders);
    switch (Settings::instance().decoder_threads()) {
        GET_SETTINGS(decoder, 0, 0);
        GET_SETTINGS(decoder, 2, 1);
        GET_SETTINGS(decoder, 3, 2);
        GET_SETTINGS(decoder, 4, 3);
        DEFAULT;
    }
    decoder->getEvent()->subscribe([](int selected) {
        switch (selected) {
            SET_SETTING(0, set_decoder_threads(0));
            SET_SETTING(1, set_decoder_threads(2));
            SET_SETTING(2, set_decoder_threads(3));
            SET_SETTING(3, set_decoder_threads(4));
            DEFAULT;
        }
    });

#ifdef __SWITCH2__
    // Offer the codecs the decoder takes, in hardware or through FFmpeg.
    std::vector<VideoCodec> supportedCodecs;
    for (VideoCodec candidate : {H264, H265, AV1}) {
        if (codecFormats(candidate) & (Switch2VideoDecoder::hardwareFormats() |
                                       Switch2VideoDecoder::softwareFormats()))
            supportedCodecs.push_back(candidate);
    }
#else
    std::vector<VideoCodec> supportedCodecs = {
        H264,
#if !defined(__PSV__)
        H265,
        // Experimental software AV1 — Switch has no hardware AV1 decode.
        AV1,
#endif
    };
#endif

    std::vector<std::string> supportedCodecNames;
    for (int i = 0; i < supportedCodecs.size(); i++) {
        std::string name = getVideoCodecName(supportedCodecs[i]);
#ifdef __SWITCH2__
        if (!(codecFormats(supportedCodecs[i]) & Switch2VideoDecoder::hardwareFormats()))
            name += " (software)";
#endif
        supportedCodecNames.push_back(name);
    }

    auto it = find(supportedCodecs.begin(), supportedCodecs.end(), Settings::instance().video_codec());

    int selected = 0;
    if (it != supportedCodecs.end()) {
        int index = it - supportedCodecs.begin();
        selected = index;
    }

    codec->init("settings/video_codec"_i18n, supportedCodecNames, selected,
        [this, supportedCodecs](int selected)
        {
            Settings::instance().set_video_codec(supportedCodecs[selected]);
#ifdef __SWITCH2__
            updateHwDecoding(supportedCodecs[selected]);
#endif
        });

    requestHdr->init("settings/request_hdr"_i18n, Settings::instance().request_hdr(),
                     [](bool value) { Settings::instance().set_request_hdr(value); });
#ifndef SUPPORT_HDR
    requestHdr->removeFromSuperView(true);
#endif

    hwDecoding->init("settings/use_hw_decoding"_i18n, Settings::instance().use_hw_decoding(),
        [](bool value) { Settings::instance().set_use_hw_decoding(value); });

#if defined(__SWITCH2__)
    updateHwDecoding(supportedCodecs[selected]);
#elif defined(__linux__) && defined(PLATFORM_DESKTOP)
    hwDecoding->setEnabled(true);
#else
    hwDecoding->setEnabled(false);
#endif

#ifdef __SWITCH2__
    powerProfile->init("settings/power"_i18n,
                       {"settings/power_auto"_i18n, "settings/power_battery_saver"_i18n,
                        "settings/power_performance"_i18n},
                       (int)Settings::instance().power_profile(),
                       [](int selected) {
                           Settings::instance().set_power_profile((PowerProfile)selected);
                       });
#else
    powerProfile->removeFromSuperView(true);
#endif

    const auto bitrateRange = artemis::stream::bitrateSliderRange();

    float progress = artemis::stream::sliderProgressFromBitrate(
        Settings::instance().bitrate(), bitrateRange);
    slider->getProgressEvent()->subscribe([this, bitrateRange](float progress) {
        int bitrate =
            artemis::stream::bitrateFromSliderProgress(progress, bitrateRange);
        float fbitrate = bitrate / 1000.0f;
        std::stringstream stream;
        stream << std::fixed << std::setprecision(1) << fbitrate;
        header->setSubtitle(stream.str() + " Mbps");
        Settings::instance().set_bitrate(bitrate);
    });
    slider->setProgress(progress);

#if defined(__SWITCH__)
    audioBackend->init("settings/audio_backend"_i18n, audio_backends, 0,
                       [](int) { Settings::instance().set_audio_backend(AUDREN); });
#elif defined(__SDL2__) || defined(__SDL3__)
    audioBackend->init("settings/audio_backend"_i18n, audio_backends, Settings::instance().audio_backend(),
                       [](int selected) { Settings::instance().set_audio_backend((AudioBackend)selected); });
#else
    audioBackend->removeFromSuperView(true);
#endif

    optimal->init("settings/usops"_i18n, Settings::instance().sops(),
                  [](bool value) { Settings::instance().set_sops(value); });

    pcAudio->init(
        "settings/paop"_i18n, Settings::instance().play_audio(),
        [](bool value) { Settings::instance().set_play_audio(value); });

    streamAudioConfiguration->init(
        "settings/stream_audio_configuration"_i18n,
        {"settings/audio_stereo"_i18n, "settings/audio_51_surround"_i18n},
        static_cast<int>(Settings::instance().stream_audio_configuration()),
        [](int value) {
            Settings::instance().set_stream_audio_configuration(
                static_cast<StreamAudioConfiguration>(value));
        });

    const auto updateEncryptionWarning = [this](bool encrypt) {
        encryptVideoWarning->setVisibility(encrypt ? brls::Visibility::GONE
                                                   : brls::Visibility::VISIBLE);
    };
    encryptVideo->init("settings/encrypt_video"_i18n,
                       Settings::instance().encrypt_video(),
                       [updateEncryptionWarning](bool value) {
                           Settings::instance().set_encrypt_video(value);
                           updateEncryptionWarning(value);
                       });
    updateEncryptionWarning(Settings::instance().encrypt_video());

    terminateAppOnDisconnect->init(
        "settings/terminate_app_on_disconnect"_i18n,
        Settings::instance().terminate_app_on_disconnect(), [](bool value) {
            Settings::instance().set_terminate_app_on_disconnect(value);
        });

    swapUiAb->init("settings/swap_ui_ab"_i18n, Settings::instance().swap_ui_ab(),
                   [](bool value) {
                       Settings::instance().set_swap_ui_ab(value);
                       brls::async([value] {
                           brls::sync([value] {
                               brls::Application::setSwapABInputKeys(value);
                           });
                       });
                   });
    swapUiXy->init("settings/swap_ui_xy"_i18n, Settings::instance().swap_ui_xy(),
                   [](bool value) {
                       Settings::instance().set_swap_ui_xy(value);
                       brls::async([value] {
                           brls::sync([value] {
                               brls::Application::setSwapXYInputKeys(value);
                           });
                       });
                   });

    reportedControllerType->init(
        "settings/reported_controller_type"_i18n,
        {"settings/reported_controller_type_auto"_i18n, "Xbox", "PlayStation", "Nintendo"},
        static_cast<int>(Settings::instance().reported_controller_type()),
        [](int selected) {
            Settings::instance().set_reported_controller_type(
                reported_controller_type_from_int(selected));
        });

    std::vector<std::string> layouts;
    for (KeyMappingLayout layout : *Settings::instance().get_mapping_laouts())
        layouts.push_back(layout.title);
    layouts.push_back("settings/keys_mapping_create_new"_i18n);

    swapGame->setText("settings/keys_mapping_title"_i18n);
#ifdef __SWITCH__
    halfconMapping->setText("halfcon/title"_i18n);
    halfconMapping->registerClickAction(
        [this](View*)
        {
            this->present(new HalfConMappingView());
            return true;
        });
#else
    halfconMapping->setVisibility(Visibility::GONE);
#endif
    swapGame->setDetailTextColor(Application::getTheme()["brls/list/listItem_value_color"]);
    swapGame->setDetailText(layouts[Settings::instance().get_current_mapping_layout()]);

    swapGame->registerClickAction([this](View* view) {
        auto layouts = *Settings::instance().get_mapping_laouts();
        int current = Settings::instance().get_current_mapping_layout();

        std::vector<std::string> layoutTexts;
        for (KeyMappingLayout layout : layouts)
            layoutTexts.push_back(layout.title);
        layoutTexts.push_back("settings/keys_mapping_create_new"_i18n);

        Dropdown* dropdown = new Dropdown(
            swapGame->title->getFullText(), layoutTexts,
            [this, layoutTexts](int selected) {
                if (selected <
                    Settings::instance().get_mapping_laouts()->size()) {
                    Settings::instance().set_current_mapping_layout(selected);
                    swapGame->setDetailText(layoutTexts[selected]);
                }
            },
            Settings::instance().get_current_mapping_layout(),
            [this](int selected) {
                if (Settings::instance().get_mapping_laouts()->size() ==
                    selected) {
                    KeyMappingLayout layout;
                    layout.title = "settings/keys_mapping_new_title"_i18n;
                    layout.editable = true;
                    Settings::instance().get_mapping_laouts()->push_back(
                        layout);
                    Settings::instance().set_current_mapping_layout(selected);
                    swapGame->setDetailText(layout.title);

                    // Show layout editor View
                    MappingLayoutEditor* editor =
                        new MappingLayoutEditor(selected, [this] {
                            auto currentLayout =
                                Settings::instance().get_mapping_laouts()->at(
                                    Settings::instance()
                                        .get_current_mapping_layout());
                            this->swapGame->setDetailText(currentLayout.title);
                        });
                    this->present(editor);
                }
            });

        dropdown->registerAction(
            "common/edit"_i18n, BUTTON_Y, [this, dropdown](View* view) {
                Application::popActivity(
                    brls::TransitionAnimation::FADE, [this, dropdown]() {
                        RecyclerCell* cell = dynamic_cast<RecyclerCell*>(
                            dropdown->getDefaultFocus());
                        if (cell) {
                            // Show layout editor View
                            int index = cell->getIndexPath().row;
                            MappingLayoutEditor* editor =
                                new MappingLayoutEditor(index, [this] {
                                    auto currentLayout =
                                        Settings::instance()
                                            .get_mapping_laouts()
                                            ->at(
                                                Settings::instance()
                                                    .get_current_mapping_layout());
                                    this->swapGame->setDetailText(
                                        currentLayout.title);
                                });
                            this->present(editor);
                        }
                    });
                return true;
            });
        dropdown->setActionAvailable(BUTTON_Y, current < layouts.size() &&
                                                   layouts[current].editable);

        dropdown->getCellFocusDidChangeEvent()->subscribe(
            [dropdown](RecyclerCell* cell) {
                auto layouts = Settings::instance().get_mapping_laouts();
                int index = cell->getIndexPath().row;
                int layoutsCount =
                    (int)Settings::instance().get_mapping_laouts()->size();
                dropdown->setActionAvailable(BUTTON_Y,
                                             index < layoutsCount &&
                                                 layouts->at(index).editable);
            });

        Application::pushActivity(new Activity(dropdown));
        return true;
    });


    deadzoneStickLeft->setText("settings/deadzone/stick_left"_i18n);
    deadzoneStickRight->setText("settings/deadzone/stick_right"_i18n);

    updateDeadZoneItems();

    deadzoneStickLeft->registerClickAction([this](View* view) {
        int currentValue = int(Settings::instance().get_deadzone_stick_left() * 100);
        bool res = Application::getImeManager()->openForNumber([&](long number) {
                                                        Settings::instance().set_deadzone_stick_left(float(number) / 100.f);
                                                        this->updateDeadZoneItems();
                                                    },
                                                    "settings/deadzone/stick_left"_i18n, "settings/deadzone/input_hint"_i18n, 2,
                                                    currentValue > 0 ? std::to_string(currentValue) : "", "",
                                                    "", 0);

        if (!res) {
            Settings::instance().set_deadzone_stick_left(0);
            this->updateDeadZoneItems();
        }

        return true;
    });

    deadzoneStickRight->registerClickAction([this](View* view) {
        int currentValue = int(Settings::instance().get_deadzone_stick_right() * 100);
        bool res = Application::getImeManager()->openForNumber([&](long number) {
                                                        Settings::instance().set_deadzone_stick_right(float(number) / 100.f);
                                                        this->updateDeadZoneItems();
                                                    },
                                                    "settings/deadzone/stick_right"_i18n, "settings/deadzone/input_hint"_i18n, 2,
                                                    currentValue > 0 ? std::to_string(currentValue) : "", "",
                                                    "", 0);

        if (!res) {
            Settings::instance().set_deadzone_stick_right(0);
            this->updateDeadZoneItems();
        }

        return true;
    });

    float rumbleForceProgress = Settings::instance().get_rumble_force();
    rumbleForceSlider->getProgressEvent()->subscribe([this](float value) {
        std::stringstream stream;
        stream << std::fixed << std::setprecision(1) << int(value * 100);
        rumbleForceHeader->setSubtitle(stream.str() + "%");
        Settings::instance().set_rumble_force(value);
    });
    rumbleForceSlider->setProgress(rumbleForceProgress);

    swapStickToDpad->init("settings/swap_stick_to_dpad"_i18n, Settings::instance().swap_joycon_stick_to_dpad(),
                          [](bool value) { Settings::instance().set_swap_joycon_stick_to_dpad(value); });

    guideKeyButtons->setText("settings/guide_key_buttons"_i18n);
    setupButtonsSelectorCell(guideKeyButtons,
                             Settings::instance().guide_key_options().buttons);
    guideKeyButtons->registerClickAction([this](View* view) {
        ButtonSelectingDialog* dialog = ButtonSelectingDialog::create(
            "settings/guide_key_setup_message"_i18n, [this](auto buttons) {
                auto options = Settings::instance().guide_key_options();
                options.buttons = buttons;
                Settings::instance().set_guide_key_options(options);
                setupButtonsSelectorCell(guideKeyButtons, buttons);
            });

        dialog->open();
        return true;
    });

#ifndef PLATFORM_SWITCH
    guideBySystemButton->removeFromSuperView();
    overlayBySystemButton->removeFromSuperView();
#else
    guideBySystemButton->init(
        "settings/use_system_button"_i18n,
        systemButtonOptions(),
        (int) Settings::instance().get_guide_system_button(), [this](int value) {
            if (value != 0 && Settings::instance().get_overlay_system_button() == (ButtonOverrideType) value) {
                brls::sync([this, value](){
                    showError("settings/system_button_duplication_error"_i18n, [](){});
                });
                guideBySystemButton->setSelection((int) Settings::instance().get_guide_system_button(), true);
                return;
            }

            Settings::instance().set_guide_system_button((ButtonOverrideType) value);

            auto color = Settings::instance().get_guide_system_button() == ButtonOverrideType::NONE ?
                Application::getTheme()["brls/text_disabled"] : Application::getTheme()["brls/accent"];
            guideBySystemButton->setDetailTextColor(color);
        });
    auto color = Settings::instance().get_guide_system_button() == ButtonOverrideType::NONE ?
         Application::getTheme()["brls/text_disabled"] : Application::getTheme()["brls/accent"];
    guideBySystemButton->setDetailTextColor(color);

    overlayBySystemButton->init(
        "settings/use_system_button"_i18n,
        systemButtonOptions(),
        (int) Settings::instance().get_overlay_system_button(), [this](int value) {
            if (value != 0 && Settings::instance().get_guide_system_button() == (ButtonOverrideType) value) {
                brls::sync([this, value](){
                    showError("settings/system_button_duplication_error"_i18n, [](){});
                });
                overlayBySystemButton->setSelection((int) Settings::instance().get_overlay_system_button(), true);
                return;
            }

            Settings::instance().set_overlay_system_button((ButtonOverrideType) value);

            auto color = Settings::instance().get_overlay_system_button() == ButtonOverrideType::NONE ?
                Application::getTheme()["brls/text_disabled"] : Application::getTheme()["brls/accent"];
            overlayBySystemButton->setDetailTextColor(color);
        });
    color = Settings::instance().get_overlay_system_button() == ButtonOverrideType::NONE ?
         Application::getTheme()["brls/text_disabled"] : Application::getTheme()["brls/accent"];
    overlayBySystemButton->setDetailTextColor(color);
#endif

    debugStatsCorner->init(
        "settings/debug_stats_corner"_i18n,
        {"settings/corner_top_left"_i18n, "settings/corner_top_right"_i18n,
         "settings/corner_bottom_left"_i18n,
         "settings/corner_bottom_right"_i18n},
        static_cast<int>(Settings::instance().get_debug_stats_corner()),
        [](int value) {
            if (value < 0 || value > 3) {
                return;
            }
            Settings::instance().set_debug_stats_corner(
                static_cast<DebugStatsCorner>(value));
        });

    overlayTime->init(
        "settings/overlay_time"_i18n,
        {"settings/overlay_zero_time"_i18n, "1", "2", "3", "4", "5"},
        Settings::instance().overlay_options().holdTime, [](int value) {
            auto options = Settings::instance().overlay_options();
            options.holdTime = value;
            Settings::instance().set_overlay_options(options);
        });

    overlayButtons->setText("settings/overlay_buttons"_i18n);
    setupButtonsSelectorCell(overlayButtons,
                             Settings::instance().overlay_options().buttons);
    overlayButtons->registerClickAction([this](View* view) {
        ButtonSelectingDialog* dialog = ButtonSelectingDialog::create(
            "settings/overlay_setup_message"_i18n, [this](auto buttons) {
                if (buttons.empty())
                    return;

                auto options = Settings::instance().overlay_options();
                options.buttons = buttons;
                Settings::instance().set_overlay_options(options);
                setupButtonsSelectorCell(overlayButtons, buttons);
            });

        dialog->open();
        return true;
    });

    disableOverlaySwipe->init(
        "settings/disable_overlay_swipe"_i18n,
        Settings::instance().disable_overlay_swipe(), [](bool value) {
            Settings::instance().set_disable_overlay_swipe(value);
        });

    mouseInputTime->init(
        "settings/overlay_time"_i18n,
        {"settings/overlay_zero_time"_i18n, "1", "2", "3", "4", "5"},
        Settings::instance().mouse_input_options().holdTime, [](int value) {
            auto options = Settings::instance().mouse_input_options();
            options.holdTime = value;
            Settings::instance().set_mouse_input_options(options);
        });

    mouseInputButtons->setText("settings/overlay_buttons"_i18n);
    setupButtonsSelectorCell(
        mouseInputButtons, Settings::instance().mouse_input_options().buttons);
    mouseInputButtons->registerClickAction([this](View* view) {
        ButtonSelectingDialog* dialog = ButtonSelectingDialog::create(
            "settings/mouse_input_setup_message"_i18n, [this](auto buttons) {
                auto options = Settings::instance().mouse_input_options();
                options.buttons = buttons;
                Settings::instance().set_mouse_input_options(options);
                setupButtonsSelectorCell(mouseInputButtons, buttons);
            });

        dialog->open();
        return true;
    });

    disconnectTime->init(
        "settings/disconnect_time"_i18n,
        {"settings/overlay_zero_time"_i18n, "1", "2", "3", "4", "5"},
        Settings::instance().disconnect_options().holdTime, [](int value) {
            auto options = Settings::instance().disconnect_options();
            options.holdTime = value;
            Settings::instance().set_disconnect_options(options);
        });

    disconnectButtons->setText("settings/overlay_buttons"_i18n);
    setupButtonsSelectorCell(
        disconnectButtons, Settings::instance().disconnect_options().buttons);
    disconnectButtons->registerClickAction([this](View*) {
        ButtonSelectingDialog* dialog = ButtonSelectingDialog::create(
            "settings/disconnect_setup_message"_i18n, [this](auto buttons) {
                auto options = Settings::instance().disconnect_options();
                options.buttons = buttons;
                Settings::instance().set_disconnect_options(options);
                setupButtonsSelectorCell(disconnectButtons, buttons);
            });

        dialog->open();
        return true;
    });

    std::vector<std::string> keyboardTypes = {
        "settings/keyboard_compact"_i18n,
        "settings/keyboard_fullsized"_i18n,
        "settings/keyboard_numpad"_i18n};
    keyboardType->setText("settings/keyboard_type"_i18n);
    keyboardType->setData(keyboardTypes);
    switch (Settings::instance().get_keyboard_type()) {
        GET_SETTINGS(keyboardType, COMPACT, 0);
        GET_SETTINGS(keyboardType, FULLSIZED, 1);
        GET_SETTINGS(keyboardType, NUMPAD, 2);
        DEFAULT;
    }
    keyboardType->getEvent()->subscribe([](int selected) {
        switch (selected) {
            SET_SETTING(0, set_keyboard_type(COMPACT));
            SET_SETTING(1, set_keyboard_type(FULLSIZED));
            SET_SETTING(2, set_keyboard_type(NUMPAD));
            DEFAULT;
        }
    });

    {
        KeyboardView::ensureLocales();
        const auto locales = KeyboardView::getLocales();
        std::vector<std::string> names;
        names.reserve(locales.size());
        for (const auto& locale : locales) {
            names.push_back(locale.name);
        }
        int selected = Settings::instance().get_keyboard_locale();
        if (selected < 0 || selected >= static_cast<int>(names.size())) {
            selected = 0;
            Settings::instance().set_keyboard_locale(0);
        }
        keyboardLocale->init("settings/keyboard_layout"_i18n, names, selected,
                             [](int index) {
                                 Settings::instance().set_keyboard_locale(index);
                             });
    }

    std::vector<std::string> keyboardFingersOptions = {
        "3", "4", "5", "hints/off"_i18n};
    keyboardFingers->setText("settings/keyboard_fingers"_i18n);
    keyboardFingers->setData(keyboardFingersOptions);
    switch (Settings::instance().get_keyboard_fingers()) {
        GET_SETTINGS(keyboardFingers, 3, 0);
        GET_SETTINGS(keyboardFingers, 4, 1);
        GET_SETTINGS(keyboardFingers, 5, 2);
        GET_SETTINGS(keyboardFingers, -1, 3);
        DEFAULT;
    }
    keyboardFingers->getEvent()->subscribe([](int selected) {
        switch (selected) {
            SET_SETTING(0, set_keyboard_fingers(3));
            SET_SETTING(1, set_keyboard_fingers(4));
            SET_SETTING(2, set_keyboard_fingers(5));
            SET_SETTING(3, set_keyboard_fingers(-1));
            DEFAULT;
        }
    });

    volumeAmplification->init(
        "settings/volume_amplification"_i18n,
        Settings::instance().get_volume_amplification(), [this](auto value) {
            Settings::instance().set_volume_amplification(value);

            if (!value && Settings::instance().get_volume() > 100)
                Settings::instance().set_volume(100);
        });

    {
        const std::vector<std::string> osOptions = {
            "settings/host_device_windows"_i18n, "settings/host_device_macos"_i18n,
            "settings/host_device_linux"_i18n};
        int selected = 0;
        switch (Settings::instance().host_device_os()) {
        case HostDeviceOs::MacOS:
            selected = 1;
            break;
        case HostDeviceOs::Linux:
            selected = 2;
            break;
        case HostDeviceOs::Windows:
        default:
            selected = 0;
            break;
        }
        hostDeviceOs->init("settings/host_device"_i18n, osOptions, selected,
                           [](int index) {
                               Settings::instance().set_host_device_os(
                                   index == 1   ? HostDeviceOs::MacOS
                                   : index == 2 ? HostDeviceOs::Linux
                                                : HostDeviceOs::Windows);
                               Settings::instance().save();
                           });
    }

    touchscreenMouseMode->init("settings/touchscreen_mouse_mode"_i18n,
                               Settings::instance().touchscreen_mouse_mode(),
                               [this](bool value) {
                                   Settings::instance().set_touchscreen_mouse_mode(value);
                                   auto pointer = artemis::input::InputSettingsStore::instance().pointer();
                                   pointer.mode = artemis::input::pointerModeFromLegacyTouchscreen(value);
                                   artemis::input::InputSettingsStore::instance().setPointer(pointer);
                               });

    swapMouseKeys->init("settings/swap_mouse_keys"_i18n,
                        Settings::instance().swap_mouse_keys(),
                        [this](bool value) {
                            Settings::instance().set_swap_mouse_keys(value);
                        });

    swapMouseScroll->init("settings/swap_mouse_scroll"_i18n,
                          Settings::instance().swap_mouse_scroll(),
                          [this](bool value) {
                              Settings::instance().set_swap_mouse_scroll(value);
                          });

    twoFingerScroll->init("settings/two_finger_scroll"_i18n,
                          artemis::input::InputSettingsStore::instance().pointer().twoFingerScroll,
                          [](bool value) {
                              auto pointer = artemis::input::InputSettingsStore::instance().pointer();
                              pointer.twoFingerScroll = value;
                              artemis::input::InputSettingsStore::instance().setPointer(pointer);
                          });

    swapMouseSticks->init("settings/swap_mouse_sticks"_i18n,
                          Settings::instance().swap_mouse_sticks(),
                          [](bool value) {
                              Settings::instance().set_swap_mouse_sticks(value);
                          });

    float mouseProgress =
        (Settings::instance().get_mouse_speed_multiplier() / 100.0f);
    mouseSpeedSlider->getProgressEvent()->subscribe([this](float value) {
        Settings::instance().set_mouse_speed_multiplier(int(value * 100));
        std::stringstream stream;
        stream << std::fixed << std::setprecision(1)
               << Settings::instance().mouse_speed_scale();
        mouseSpeedHeader->setSubtitle(stream.str() + "x");
    });
    mouseSpeedSlider->setProgress(mouseProgress);
    {
        std::stringstream stream;
        stream << std::fixed << std::setprecision(1)
               << Settings::instance().mouse_speed_scale();
        mouseSpeedHeader->setSubtitle(stream.str() + "x");
    }
    setupMouseScrollSettings(mouseScrollHeader, mouseScrollSlider);

    writeLog->init("settings/debugging_view"_i18n,
                   Settings::instance().write_log(), [](bool value) {
                       Settings::instance().set_write_log(value);
                       brls::Application::enableDebuggingView(value);
                   });

    showHostWebConfig->init(
        "settings/show_host_web_config"_i18n,
        Settings::instance().show_host_web_config(), [](bool value) {
            Settings::instance().set_show_host_web_config(value);
            Settings::instance().save();
        });

    showPerformanceTab->init(
        "settings/show_performance_tab"_i18n,
        Settings::instance().show_performance_tab(), [](bool value) {
            Settings::instance().set_show_performance_tab(value);
            Settings::instance().save();
        });
    streamStats->init("settings/stream_stats"_i18n,
                      {"hints/off"_i18n, "settings/stream_stats_compact"_i18n,
                       "settings/stream_stats_detailed"_i18n},
                      (int)Settings::instance().stream_stats_mode(),
                      [](int selected) {
                          Settings::instance().set_stream_stats_mode(
                              (StreamStatsMode)selected);
                      });
}

void SettingsTab::willAppear(bool resetState)
{
    Box::willAppear(resetState);
    mouseSpeedSlider->setProgress(Settings::instance().get_mouse_speed_multiplier() / 100.0f);
    refreshMouseScrollSettings(mouseScrollSlider);
}

void SettingsTab::updateDeadZoneItems() {
    if (Settings::instance().get_deadzone_stick_left() > 0) {
        deadzoneStickLeft->setDetailTextColor(Application::getTheme()["brls/list/listItem_value_color"]);
        deadzoneStickLeft->setDetailText(fmt::format("{}%", int(Settings::instance().get_deadzone_stick_left() * 100.f)));
    } else {
        deadzoneStickLeft->setDetailTextColor(Application::getTheme()["brls/text_disabled"]);
        deadzoneStickLeft->setDetailText("hints/off"_i18n);
    }

    if (Settings::instance().get_deadzone_stick_right() > 0) {
        deadzoneStickRight->setDetailTextColor(Application::getTheme()["brls/list/listItem_value_color"]);
        deadzoneStickRight->setDetailText(fmt::format("{}%", int(Settings::instance().get_deadzone_stick_right() * 100)));
    } else {
        deadzoneStickRight->setDetailTextColor(Application::getTheme()["brls/text_disabled"]);
        deadzoneStickRight->setDetailText("hints/off"_i18n);
    }
}

void SettingsTab::setupButtonsSelectorCell(
    brls::DetailCell* cell, std::vector<ControllerButton> buttons) {
    cell->setDetailText(getTextFromButtons(buttons));
    cell->setDetailTextColor(getColorFromButtons(buttons));
}

std::string
SettingsTab::getTextFromButtons(std::vector<ControllerButton> buttons) {
    std::string buttonsText = "";
    if (buttons.size() > 0) {
        for (int i = 0; i < buttons.size(); i++) {
            buttonsText += brls::Hint::getKeyIcon(buttons[i], true);
            if (i < buttons.size() - 1)
                buttonsText += " + ";
        }
    } else {
        buttonsText = "hints/off"_i18n;
    }
    return buttonsText;
}

NVGcolor
SettingsTab::getColorFromButtons(std::vector<brls::ControllerButton> buttons) {
    Theme theme = Application::getTheme();
    return buttons.empty() ? theme["brls/text_disabled"]
                           : theme["brls/list/listItem_value_color"];
}

SettingsTab::~SettingsTab() { Settings::instance().save(); }

brls::View* SettingsTab::create() { return new SettingsTab(); }

#ifdef __SWITCH2__
void SettingsTab::updateHwDecoding(VideoCodec selectedCodec) {
    const bool hardware = codecFormats(selectedCodec) & Switch2VideoDecoder::hardwareFormats();
    hwDecoding->setOn(hardware);
    hwDecoding->setEnabled(false);
}
#endif
