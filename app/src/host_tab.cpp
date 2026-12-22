//
//  host_tab.cpp
//  Moonlight
//
//  Created by XITRIX on 26.05.2021.
//

#include "host_tab.hpp"
#include "GameStreamClient.hpp"
#include "add_host_tab.hpp"
#include "app_list_view.hpp"
#include "helper.hpp"
#include "main_tabs_view.hpp"
#include "streaming/HostProfileKey.hpp"
#include "streaming/HostStreamProfileUi.hpp"
#include "streaming/ProfileEditorDialog.hpp"
#include "streaming/StreamConfigProfileStore.hpp"

using namespace brls::literals;

namespace {
std::string host_subtitle(const Host& host) {
    const auto addresses = host.connection_addresses();
    if (addresses.empty()) {
        return "";
    }
    if (addresses.size() == 1) {
        return addresses.front();
    }
    return addresses.front() + " · +" + std::to_string(addresses.size() - 1);
}
} // namespace

HostTab::HostTab(const Host& host) : host(host) {
    this->inflateFromXMLRes("xml/tabs/host.xml");

    pair->setText("host/pair_again"_i18n);
    pair->setVisibility(brls::Visibility::GONE);
    pair->registerClickAction([this](View* view) {
        askToPairAgain(state == CERT_CHANGED ? "host/cert_changed"_i18n
                                             : "host/unverified"_i18n);
        return true;
    });

    remove->setText("common/remove"_i18n);
    remove->title->setTextColor(RGB(229, 57, 53));

    reloadHost();

    registerAction("host/rename"_i18n, ControllerButton::BUTTON_START,
                   [this](View* view) {
                       std::string title = this->host.hostname;
                       Application::getPlatform()->getImeManager()->openForText(
                           [this](const std::string& text) {
                               this->host.hostname = text;
                               Settings::instance().add_host(this->host);
                               MainTabs::getInstanse()->refillTabs();
                           },
                           "host/rename_title"_i18n, "", 60, title, 0);

                       return true;
                   });

    registerAction("host/new_profile"_i18n, ControllerButton::BUTTON_RB,
                   [this](View*) {
                       if (state != AVAILABLE)
                           return true;
                       createProfileForHost();
                       return true;
                   });

    registerAction("host/edit_profile"_i18n, ControllerButton::BUTTON_Y,
                   [this](View*) {
                       if (state != AVAILABLE)
                           return true;
                       quickEditProfile();
                       return true;
                   });

    registerAction("host/delete_profile"_i18n, ControllerButton::BUTTON_X,
                   [this](View*) {
                       if (state != AVAILABLE)
                           return true;
                       quickDeleteProfile();
                       return true;
                   });

    connect->registerClickAction([this](View* view) {
        switch (state) {
            case AVAILABLE:
                this->present(new AppListView(this->host));
                break;
            case UNAVAILABLE:
                if (!GameStreamClient::can_wake_up_host(this->host)) {
                    reloadHost();
                } else {
                    const auto wakeRequestId = ++this->wakeRequestGeneration;
                    this->canceledWakeRequestGeneration = 0;

                    Dialog* loader =
                        createLoadingDialog("host/wake_up_message"_i18n,
                                            [this, wakeRequestId] {
                                                if (this->wakeRequestGeneration ==
                                                    wakeRequestId) {
                                                    this->canceledWakeRequestGeneration =
                                                        wakeRequestId;
                                                }
                                            });
                    loader->open();

                    ASYNC_RETAIN
                    GameStreamClient::wake_up_host(
                        this->host,
                        [ASYNC_TOKEN, loader, wakeRequestId](
                            const GSResult<bool>& result) {
                            ASYNC_RELEASE

                            if (wakeRequestId != this->wakeRequestGeneration) {
                                return;
                            }

                            if (this->canceledWakeRequestGeneration ==
                                wakeRequestId) {
                                return;
                            }

                            loader->close([this, result, wakeRequestId] {
                                if (wakeRequestId != this->wakeRequestGeneration) {
                                    return;
                                }

                                if (result.isSuccess() ||
                                    result.code() == GS_CERT_MISMATCH) {
                                    reloadHost();
                                } else {
                                    showError("host/wake_up_error"_i18n);
                                }
                            });
                        });
                }
                break;
            case CERT_CHANGED:
                askToPairAgain("host/cert_changed"_i18n);
                break;
            case FETCHING:
                break;
        }
        return true;
    });

    remove->registerClickAction([host](View* view) {
        auto* dialog = new Dialog("host/remove_message"_i18n);
        dialog->addButton("common/cancel"_i18n, [] {});
        dialog->addButton("common/remove"_i18n, [host] {
            Settings::instance().remove_host(host);
            MainTabs::getInstanse()->refillTabs();
        });
        dialog->open();

        return true;
    });
}

void HostTab::createProfileForHost() {
    const auto key = artemis::streaming::host_profile_key(host);
    brls::sync([key] {
        artemis::streaming::openProfileEditor({}, key, [] {});
    });
}

void HostTab::quickEditProfile() {
    const auto key = artemis::streaming::host_profile_key(host);
    const auto selected =
        artemis::streaming::StreamConfigProfileStore::instance().selectedForHost(
            key);
    brls::sync([key, selected] {
        if (selected.empty()) {
            artemis::streaming::openProfileEditor({}, key, [] {});
        } else {
            artemis::streaming::openProfileEditor(selected, key, [] {});
        }
    });
}

void HostTab::quickDeleteProfile() {
    const auto key = artemis::streaming::host_profile_key(host);
    const auto selected =
        artemis::streaming::StreamConfigProfileStore::instance().selectedForHost(
            key);
    if (selected.empty()) {
        showError("host/manage_profile_none"_i18n);
        return;
    }
    brls::sync([key, selected] {
        auto* confirm = new brls::Dialog("host/delete_profile_message"_i18n);
        confirm->addButton("common/cancel"_i18n, [] {});
        confirm->addButton("common/remove"_i18n, [key, selected] {
            auto& store = artemis::streaming::StreamConfigProfileStore::instance();
            store.remove(selected);
            store.clearSelectedForHost(key);
        });
        confirm->open();
    });
}

void HostTab::reloadHost() {
    state = FETCHING;
    header->setTitle("host/status"_i18n + ": " + "host/fetching"_i18n);
    header->setSubtitle(host_subtitle(host));
    connect->setText("host/wait"_i18n);
    // Don't leave the focus on a hidden row after pairing again failed
    if (pair->isFocused())
        Application::giveFocus(connect);
    pair->setVisibility(brls::Visibility::GONE);
    setActionAvailable(ControllerButton::BUTTON_RB, false);
    setActionAvailable(ControllerButton::BUTTON_Y, false);
    setActionAvailable(ControllerButton::BUTTON_X, false);

    ASYNC_RETAIN
    GameStreamClient::instance().connect(
        host, [ASYNC_TOKEN](const GSResult<SERVER_DATA>& result) {
            ASYNC_RELEASE

            if (result.isSuccess()) {
                const auto connectedAddress =
                    GameStreamClient::instance().active_address(this->host);
                header->setTitle("host/status"_i18n + ": " + "host/ready"_i18n);
                header->setSubtitle(connectedAddress.empty()
                                        ? host_subtitle(this->host)
                                        : connectedAddress);
                connect->setText("host/connect"_i18n);
                state = AVAILABLE;
                setActionAvailable(ControllerButton::BUTTON_RB, true);
                setActionAvailable(ControllerButton::BUTTON_Y, true);
                setActionAvailable(ControllerButton::BUTTON_X, true);

                // Paired before certificates were saved, so not pinned
                if (this->host.serverCert.empty() && result.value().paired)
                    pair->setVisibility(brls::Visibility::VISIBLE);
            } else if (result.code() == GS_CERT_MISMATCH) {
                header->setTitle("host/status"_i18n + ": " +
                                 "host/unable"_i18n);
                connect->setText("host/connect"_i18n);
                pair->setVisibility(brls::Visibility::VISIBLE);
                state = CERT_CHANGED;
            } else {
                header->setTitle("host/status"_i18n + ": " +
                                 "host/unable"_i18n);
                connect->setText(GameStreamClient::can_wake_up_host(this->host)
                                     ? "host/wake_up"_i18n
                                     : "host/retry"_i18n);
                state = UNAVAILABLE;
                setActionAvailable(ControllerButton::BUTTON_RB, false);
                setActionAvailable(ControllerButton::BUTTON_Y, false);
                setActionAvailable(ControllerButton::BUTTON_X, false);
            }
        });
}

void HostTab::askToPairAgain(const std::string& message) {
    auto* dialog = new Dialog(message);
    dialog->addButton("common/cancel"_i18n, [] {});
    dialog->addButton("host/pair_again"_i18n, [this] { pairAgain(); });
    dialog->open();
}

void HostTab::pairAgain() {
    Dialog* loader = createLoadingDialog("add_host/try_connect"_i18n);
    loader->open();

    // The saved certificate is what is being replaced, so don't pin to it.
    // It stays saved until the host has proved the new one.
    Host unpinned = host;
    unpinned.serverCert.clear();

    ASYNC_RETAIN
    GameStreamClient::instance().connect(
        unpinned, [ASYNC_TOKEN, loader](const GSResult<SERVER_DATA>& result) {
            ASYNC_RELEASE

            loader->close([this, result] {
                if (!result.isSuccess()) {
                    showError(result.error());
                    return;
                }

                // Saving the host rebuilds the tabs, which deletes this one
                ASYNC_RETAIN
                AddHostTab::pairHost(host, [ASYNC_TOKEN](bool paired) {
                    ASYNC_RELEASE
                    if (!paired) {
                        reloadHost();
                    }
                });
            });
        });
}
