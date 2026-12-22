/*
 * This file is part of Moonlight Embedded.
 *
 * Copyright (C) 2015-2017 Iwan Timmer
 *
 * Moonlight is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * Moonlight is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Moonlight; if not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include "Data.hpp"
#include "CancellationToken.hpp"
#include "xml.h"
#include "../host/HostCapabilities.hpp"
#include <Limelight.h>
#include <stdbool.h>
#include <cstdint>
#include <vector>

#define MIN_SUPPORTED_GFE_VERSION 3
#define MAX_SUPPORTED_GFE_VERSION 7

typedef struct _SERVER_DATA {
    std::string address;
    std::string serverInfoAppVersion;
    std::string serverInfoGfeVersion;
    std::string mac;
    std::string gpuType;
    bool paired;
    bool supports4K;
    int currentGame;
    std::string currentGameUuid;
    int serverMajorVersion;
    std::string gsVersion;
    std::string hostname;
    SERVER_INFORMATION serverInfo;
    unsigned short httpPort;
    unsigned short httpsPort;
    bool virtualDisplayCapable = false;
    bool virtualDisplayDriverReady = false;
    uint32_t permission = 0;
    bool hasApolloPermissionField = false;
    std::vector<std::string> serverCommands;
    artemis::host::HostIdentity hostIdentity;
    bool isApollo() const;
    bool isVibepollo() const;
    bool isVibeshine() const;
    bool isPunktfunk() const;
    bool supportsExtendedLaunchOptions() const;
    bool supportsPreciseRefreshRate() const;
    bool isSunshine() const;
    std::string serverCert;
    std::string pinnedKey;
} SERVER_DATA, *PSERVER_DATA;

void gs_set_error(std::string error);
std::string gs_error();

int gs_init(PSERVER_DATA server, const std::string address,
            const std::string& serverCert = "");
int gs_app_boxart(PSERVER_DATA server, int app_id, Data* out);
struct APOLLO_LAUNCH_OPTIONS {
    bool virtualDisplay = false;
    std::string appUuid;
    int width = 0;
    int height = 0;
    int refreshRate = 0;
    // Apollo scaled resolution percent (50/75/100/125/150). 100 = native.
    int scaleFactor = 100;
};

int gs_start_app(PSERVER_DATA server, PSTREAM_CONFIGURATION config, int appId,
                 bool sops, bool localaudio, int gamepad_mask,
                 const APOLLO_LAUNCH_OPTIONS* apolloOptions = nullptr);
int gs_applist(PSERVER_DATA server, PAPP_LIST* app_list);
int gs_unpair(PSERVER_DATA server);
int gs_pair(PSERVER_DATA server, const char* pin,
            const CancellationToken& cancellation = {});
int gs_quit_app(PSERVER_DATA server);
int gs_clipboard_get(PSERVER_DATA server, std::string* text, long* httpStatus = nullptr);
int gs_clipboard_set(PSERVER_DATA server, const std::string& text,
                     long* httpStatus = nullptr);
