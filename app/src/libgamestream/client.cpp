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

#include "Settings.hpp"
#include "client.h"
#include "CryptoManager.hpp"
#include "errors.h"
#include "http.h"
#include "../features/host/HostAddressParse.hpp"

namespace {

// True when this session is running through the in-app VPN's local proxy.
//
// The proxy terminates on loopback and bridges to the peer over lwIP/WireGuard,
// which changes three things: TLS to the host does not complete through the
// relay, round trips are far slower than on a LAN, and the address the host
// reports for itself is meaningless to us.
bool is_proxied_session(PSERVER_DATA server) {
    return server != nullptr && server->serverInfo.address != nullptr &&
           strcmp(server->serverInfo.address, "127.0.0.1") == 0;
}

// Replaces the host in an RTSP URL with loopback, preserving the scheme
// (rtsp://, rtspenc://, rtspru://) and any explicit port.
std::string rewrite_rtsp_host_to_loopback(const std::string& url) {
    const auto schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos) {
        return url;
    }

    const auto hostStart = schemeEnd + 3;
    // The host part ends at the port, the path, or the end of the string.
    auto hostEnd = url.find_first_of(":/", hostStart);
    if (hostEnd == std::string::npos) {
        hostEnd = url.size();
    }

    return url.substr(0, hostStart) + "127.0.0.1" + url.substr(hostEnd);
}

} // namespace
#include "../features/stream/FrameRateOptions.hpp"
#include "../host/GameStreamHostCapabilities.hpp"
#include "../host/HostIdentityProbe.hpp"
#include <Limelight.h>
#include <borealis/core/logger.hpp>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sstream>

#define CHANNEL_COUNT_STEREO 2
#define CHANNEL_COUNT_51_SURROUND 6

#define CHANNEL_MASK_STEREO 0x3
#define CHANNEL_MASK_51_SURROUND 0xFC

static std::string unique_id = "0123456789ABCDEF";

int extractVersionQuadFromString(const char* string, int* quad) {
    const char* nextNumber = string;
    for (int i = 0; i < 4; i++) {
        // Parse the next component
        quad[i] = (int)strtol(nextNumber, (char**)&nextNumber, 10);

        // Skip the dot if we still have version components left.
        //
        // We continue looping even when we're at the end of the
        // input string to ensure all subsequent version components
        // are zeroed.
        if (*nextNumber != 0) {
            nextNumber++;
        }
    }

    return 0;
}

bool _SERVER_DATA::isSunshine() const {
    int AppVersionQuad[4];
    extractVersionQuadFromString(serverInfoAppVersion.c_str(), AppVersionQuad);
    return AppVersionQuad[3] < 0;
}

bool _SERVER_DATA::isApollo() const {
    // True for the whole Apollo family so that Apollo-gated launch options and
    // UI keep working on forks such as Vibepollo.
    return artemis::host::isApolloFamily(
        artemis::host::detectServerCapabilities(*this).kind);
}

bool _SERVER_DATA::isVibepollo() const {
    return artemis::host::detectServerCapabilities(*this).kind ==
           artemis::host::HostKind::Vibepollo;
}

bool _SERVER_DATA::isVibeshine() const {
    return artemis::host::detectServerCapabilities(*this).kind ==
           artemis::host::HostKind::Vibeshine;
}

bool _SERVER_DATA::isPunktfunk() const {
    return artemis::host::detectServerCapabilities(*this).kind ==
           artemis::host::HostKind::Punktfunk;
}

bool _SERVER_DATA::supportsExtendedLaunchOptions() const {
    return artemis::host::detectServerCapabilities(*this)
        .extendedLaunchOptions;
}

bool _SERVER_DATA::supportsPreciseRefreshRate() const {
    return artemis::host::detectServerCapabilities(*this).preciseRefreshRate;
}

static HTTPRequestOptions pinned_options(PSERVER_DATA server) {
    HTTPRequestOptions options;
    options.pinnedKey = server->pinnedKey;
    return options;
}

static int load_serverinfo(PSERVER_DATA server, bool https) {
    int ret = GS_INVALID;
    char url[4096];
    std::string pairedText;
    std::string currentGameText;
    std::string stateText;
    std::string httpsPortText;
    std::string optionalText;

    // Modern GFE versions don't allow serverinfo to be fetched over HTTPS
    // if the client is not already paired. Since we can't pair without
    // knowing the server version, we make another request over HTTP if the
    // HTTPS request fails. We can't just use HTTP for everything because it
    // doesn't accurately tell us if we're paired.

    // HTTPS must be tried through the relay too: only the HTTPS serverinfo
    // reports PairStatus=1. Answering from HTTP alone made a paired tunnel host
    // look unpaired, so every connect re-ran pairing, and a failed re-pair
    // unpaired the client again. load_server_status() falls back to HTTP when
    // the HTTPS request fails (unpaired client).
    const bool proxied = is_proxied_session(server);
    const bool useHttps = https;

    snprintf(url, sizeof(url), "%s://%s:%d/serverinfo?uniqueid=%s",
             useHttps ? "https" : "http", server->serverInfo.address,
             useHttps ? server->httpsPort : server->httpPort,
             unique_id.c_str());

    Data data;

    // The tunnel adds roughly 100-300 ms per round trip; the short timeout is
    // tuned for a LAN and expires before a relayed request can finish.
    ret = http_request(url, &data,
                       proxied ? HTTPRequestTimeoutLong : HTTPRequestTimeoutLow,
                       pinned_options(server));
    if (ret == GS_CERT_MISMATCH || ret == GS_CERT_UNCHECKED) {
        goto cleanup;
    } else if (ret != GS_OK) {
        ret = GS_IO_ERROR;
        goto cleanup;
    }
    ret = GS_INVALID;

    if (xml_status(data) == GS_ERROR) {
        ret = GS_ERROR;
        goto cleanup;
    }

    if (xml_search(data, "currentgame", &currentGameText) != GS_OK) {
        goto cleanup;
    }

    if (xml_search(data, "PairStatus", &pairedText) != GS_OK)
        goto cleanup;

    if (xml_search(data, "appversion", &server->serverInfoAppVersion) !=
        GS_OK) {
        goto cleanup;
    }

    if (xml_search(data, "state", &stateText) != GS_OK)
        goto cleanup;

    if (xml_search(data, "ServerCodecModeSupport",
                   &server->serverInfo.serverCodecModeSupport) != GS_OK)
        goto cleanup;

    if (xml_search(data, "gputype", &server->gpuType) != GS_OK)
        goto cleanup;

    if (xml_search(data, "GsVersion", &server->gsVersion) != GS_OK)
        goto cleanup;

    if (xml_search(data, "hostname", &server->hostname) != GS_OK)
        goto cleanup;

    if (xml_search(data, "GfeVersion", &server->serverInfoGfeVersion) != GS_OK)
        goto cleanup;

    if (xml_search(data, "HttpsPort", &httpsPortText) != GS_OK)
        goto cleanup;

    if (xml_search(data, "mac", &server->mac) != GS_OK)
        goto cleanup;

    // Apollo extensions are optional. Their absence is the authoritative
    // Sunshine fallback and must never make standard server-info fail.
    xml_search(data, "currentgameuuid", &server->currentGameUuid);
    if (xml_search(data, "VirtualDisplayCapable", &optionalText) == GS_OK)
        server->virtualDisplayCapable = optionalText == "true" || optionalText == "1";
    optionalText.clear();
    if (xml_search(data, "VirtualDisplayDriverReady", &optionalText) == GS_OK)
        server->virtualDisplayDriverReady = optionalText == "true" || optionalText == "1";
    optionalText.clear();
    if (xml_search(data, "Permission", &optionalText) == GS_OK && !optionalText.empty()) {
        try {
            server->permission = static_cast<uint32_t>(std::stoul(optionalText, nullptr, 0));
            server->hasApolloPermissionField = true;
        } catch (...) {
            server->permission = 0;
            server->hasApolloPermissionField = false;
        }
    }
    xml_search_all(data, "ServerCommand", &server->serverCommands);

    // These fields are present on all version of GFE that this client
    // supports
    if (currentGameText.empty() || pairedText.empty() ||
        server->serverInfoAppVersion.empty() || stateText.empty()) {
        goto cleanup;
    }

    server->paired = pairedText == "1";
    server->currentGame =
        currentGameText.empty() ? 0 : atoi(currentGameText.c_str());
    server->supports4K = server->serverInfo.serverCodecModeSupport != 0;
    server->serverMajorVersion = atoi(server->serverInfoAppVersion.c_str());
    server->httpsPort = atoi(httpsPortText.c_str());
    if (!server->httpsPort)
        server->httpsPort = 47984;

    if (stateText == "_SERVER_BUSY") {
        // After GFE 2.8, current game remains set even after streaming
        // has ended. We emulate the old behavior by forcing it to zero
        // if streaming is not active.
        server->currentGame = 0;
    }
    ret = GS_OK;

cleanup:
    return ret;
}

static int load_server_status(PSERVER_DATA server) {
    int ret = GS_INVALID;
    int i;

    /* Fetch the HTTPS port if we don't have one yet */
    if (!server->httpsPort) {
        ret = load_serverinfo(server, false);
        if (ret != GS_OK)
            return ret;
    }

    // Modern GFE versions don't allow serverinfo to be fetched over HTTPS if the client
    // is not already paired. Since we can't pair without knowing the server version, we
    // make another request over HTTP if the HTTPS request fails. We can't just use HTTP
    // for everything because it doesn't accurately tell us if we're paired.
    ret = GS_INVALID;
    for (i = 0; i < 2 && ret != GS_OK && ret != GS_CERT_MISMATCH &&
                ret != GS_CERT_UNCHECKED; i++) {
        ret = load_serverinfo(server, i == 0);
    }

    if (ret == GS_OK) {
        if (server->serverMajorVersion > MAX_SUPPORTED_GFE_VERSION) {
            gs_set_error(
                "Ensure you're running the latest version of "
                "Moonlight-Switch or downgrade GeForce Experience and try again");
            ret = GS_UNSUPPORTED_VERSION;
        } else if (server->serverMajorVersion < MIN_SUPPORTED_GFE_VERSION) {
            gs_set_error(
                "Moonlight-Switch requires a newer version of GeForce "
                "Experience. Please upgrade GFE on your PC and try again.");
            ret = GS_UNSUPPORTED_VERSION;
        }
    }

    return ret;
}

static std::string _gs_error = "";

void gs_set_error(std::string error) { _gs_error = error; }

std::string gs_error() {
    if (_gs_error.empty()) {
        return "Unknown error...";
    }
    return _gs_error;
}

int gs_unpair(PSERVER_DATA server) {
    int ret = GS_OK;
    char url[4096];

    Data data;

    snprintf(url, sizeof(url), "http://%s:%u/unpair?uniqueid=%s",
             server->serverInfo.address,
             server->httpPort,
             unique_id.c_str());
    ret = http_request(url, &data, HTTPRequestTimeoutLow);
    return ret;
}

static int gs_pair_validate(Data& data, std::string* result) {
    *result = "";

    int ret = GS_OK;
    if ((ret = xml_status(data) != GS_OK)) {
        return ret;
    } else if ((ret = xml_search(data, "paired", result)) != GS_OK) {
        return ret;
    }

    //    if (strcmp(*result, "1") != 0) {
    //        gs_error = "Pairing failed";
    //        ret = GS_FAILED;
    //    }

    return ret;
}

static int gs_pair_cleanup(int ret, PSERVER_DATA server, std::string* result,
                           const CancellationToken& cancellation) {
    const bool cancelled = cancellation.isCancellationRequested();
    // A host that was already paired keeps that pairing when pairing it again
    // fails, so a wrong PIN doesn't cost the user a working host.
    if ((ret != GS_OK || cancelled) && !server->paired) {
        gs_unpair(server);
    }
    if (cancelled) {
        gs_set_error("Pairing cancelled");
        return GS_CANCELLED;
    }
    return ret;
}

static int gs_pair_request(const char* url, Data* data,
                           const CancellationToken& cancellation,
                           HTTPRequestTimeout timeout = HTTPRequestTimeoutLong,
                           const std::string& pinnedKey = "") {
    if (cancellation.isCancellationRequested()) {
        gs_set_error("Pairing cancelled");
        return GS_CANCELLED;
    }
    HTTPRequestOptions options;
    options.cancellation = cancellation;
    options.pinnedKey = pinnedKey;
    const int result = http_request(url, data, timeout, options);
    if (cancellation.isCancellationRequested()) {
        gs_set_error("Pairing cancelled");
        return GS_CANCELLED;
    }
    return result;
}

int gs_pair(PSERVER_DATA server, const char* pin,
            const CancellationToken& cancellation) {
    int ret = GS_OK;
    Data data;
    std::string result;
    char url[4096];

    if (server->currentGame != 0) {
        gs_set_error(
            "The computer is currently in a game. You must close the game "
            "before pairing");
        return GS_WRONG_STATE;
    }

    brls::Logger::info("Client: Pairing with generation {} server",
                       server->serverMajorVersion);
    brls::Logger::info("Client: Start pairing stage #1");

    Data salt = CryptoManager::random_bytes(16);
    if (salt.size() != 16) {
        gs_set_error("Failed to generate random data");
        return GS_FAILED;
    }
    Data salted_pin = salt.append(Data(pin, strlen(pin)));
//    brls::Logger::info("Client: PIN: {}, salt {}", pin, salt.hex().bytes());

    snprintf(url, sizeof(url),
             "http://%s:%u/"
             "pair?uniqueid=%s&devicename=roth&updateState=1&phrase="
             "getservercert&salt=%s&clientcert=%s",
             server->serverInfo.address, 
             server->httpPort,
             unique_id.c_str(), salt.hex().bytes(),
             CryptoManager::cert_data().hex().bytes());

    if ((ret = gs_pair_request(url, &data, cancellation,
                               HTTPRequestTimeoutPairing)) != GS_OK) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if ((ret = gs_pair_validate(data, &result) != GS_OK)) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if ((ret = xml_search(data, "plaincert", &result)) != GS_OK) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    // GFE sends an empty certificate while another client is pairing
    if (result.empty()) {
        gs_set_error("Another device is already pairing with the host");
        ret = GS_PAIR_IN_PROGRESS;
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    brls::Logger::info("Client: Start pairing stage #2");

    Data plainCert = Data((char*)result.c_str(), result.size());
    Data serverCert = plainCert.hex_to_bytes();
    std::string pinnedKey = CryptoManager::public_key_pin(serverCert);
    if (pinnedKey.empty()) {
        gs_set_error("The host sent an invalid certificate");
        return gs_pair_cleanup(GS_FAILED, server, &result, cancellation);
    }
    Data aesKey;

    // Gen 7 servers use SHA256 to get the key
    int hashLength;
    if (server->serverMajorVersion >= 7) {
        aesKey = CryptoManager::create_AES_key_from_salt_SHA256(salted_pin);
        hashLength = 32;
    } else {
        aesKey = CryptoManager::create_AES_key_from_salt_SHA1(salted_pin);
        hashLength = 20;
    }

    Data randomChallenge = CryptoManager::random_bytes(16);
    if (randomChallenge.size() != 16) {
        gs_set_error("Failed to generate random data");
        return gs_pair_cleanup(GS_FAILED, server, &result, cancellation);
    }
    Data encryptedChallenge =
        CryptoManager::aes_encrypt(randomChallenge, aesKey);

    snprintf(
        url, sizeof(url),
        "http://%s:%u/"
        "pair?uniqueid=%s&devicename=roth&updateState=1&clientchallenge=%s",
        server->serverInfo.address, 
        server->httpPort,
        unique_id.c_str(),
        encryptedChallenge.hex().bytes());

    if ((ret = gs_pair_request(url, &data, cancellation)) != GS_OK) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if ((ret = gs_pair_validate(data, &result) != GS_OK)) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if (xml_search(data, "challengeresponse", &result) != GS_OK) {
        ret = GS_INVALID;
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    brls::Logger::info("Client: Start pairing stage #3");

    Data encServerChallengeResp =
        Data((char*)result.c_str(), result.size()).hex_to_bytes();
    Data decServerChallengeResp =
        CryptoManager::aes_decrypt(encServerChallengeResp, aesKey);
    Data serverResponse = decServerChallengeResp.subdata(0, hashLength);
    Data serverChallenge = decServerChallengeResp.subdata(hashLength, 16);

    Data clientSecret = CryptoManager::random_bytes(16);
    if (clientSecret.size() != 16) {
        gs_set_error("Failed to generate random data");
        return gs_pair_cleanup(GS_FAILED, server, &result, cancellation);
    }
    Data challengeRespHashInput =
        serverChallenge
            .append(CryptoManager::signature(CryptoManager::cert_data()))
            .append(clientSecret);

    Data challengeRespHash;

    if (server->serverMajorVersion >= 7) {
        challengeRespHash =
            CryptoManager::SHA256_hash_data(challengeRespHashInput);
    } else {
        challengeRespHash =
            CryptoManager::SHA1_hash_data(challengeRespHashInput);
    }
    Data challengeRespEncrypted =
        CryptoManager::aes_encrypt(challengeRespHash, aesKey);

    snprintf(
        url, sizeof(url),
        "http://%s:%u/"
        "pair?uniqueid=%s&devicename=roth&updateState=1&serverchallengeresp=%s",
        server->serverInfo.address,
        server->httpPort,
        unique_id.c_str(),
        challengeRespEncrypted.hex().bytes());

    if ((ret = gs_pair_request(url, &data, cancellation)) != GS_OK) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if ((ret = gs_pair_validate(data, &result) != GS_OK)) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if (xml_search(data, "pairingsecret", &result) != GS_OK) {
        ret = GS_INVALID;
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    brls::Logger::info("Client: Start pairing stage #4");

    Data serverSecretResp =
        Data((char*)result.c_str(), result.size()).hex_to_bytes();
    Data serverSecret = serverSecretResp.subdata(0, 16);
    Data serverSignature = serverSecretResp.subdata(16, 256);

    if (!CryptoManager::verify_signature(serverSecret, serverSignature,
                                         plainCert.hex_to_bytes())) {
        gs_set_error("MITM attack detected");
        ret = GS_FAILED;
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    Data serverChallengeRespHashInput =
        randomChallenge
            .append(CryptoManager::signature(plainCert.hex_to_bytes()))
            .append(serverSecret);
    Data serverChallengeRespHash;

    if (server->serverMajorVersion >= 7) {
        serverChallengeRespHash =
            CryptoManager::SHA256_hash_data(serverChallengeRespHashInput);
    } else {
        serverChallengeRespHash =
            CryptoManager::SHA1_hash_data(serverChallengeRespHashInput);
    }

    if (serverChallengeRespHash.size() != serverResponse.size() ||
        memcmp(serverChallengeRespHash.bytes(), serverResponse.bytes(),
               serverResponse.size()) != 0) {
        gs_set_error("Incorrect PIN");
        ret = GS_PAIR_WRONG_PIN;
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    Data clientPairingSecret = clientSecret.append(
        CryptoManager::sign_data(clientSecret, CryptoManager::key_data()));

    snprintf(
        url, sizeof(url),
        "http://%s:%u/"
        "pair?uniqueid=%s&devicename=roth&updateState=1&clientpairingsecret=%s",
        server->serverInfo.address, 
        server->httpPort,
        unique_id.c_str(),
        clientPairingSecret.hex().bytes());
    if ((ret = gs_pair_request(url, &data, cancellation)) != GS_OK) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if ((ret = gs_pair_validate(data, &result) != GS_OK)) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    brls::Logger::info("Client: Start pairing stage #5");

    snprintf(
        url, sizeof(url),
        "https://%s:%u/"
        "pair?uniqueid=%s&devicename=roth&updateState=1&phrase=pairchallenge",
        server->serverInfo.address, server->httpsPort, unique_id.c_str());
    if ((ret = gs_pair_request(url, &data, cancellation,
                               HTTPRequestTimeoutLong, pinnedKey)) != GS_OK) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    if ((ret = gs_pair_validate(data, &result) != GS_OK)) {
        return gs_pair_cleanup(ret, server, &result, cancellation);
    }

    // The cleanup still needs to know whether the host was paired before this
    if ((ret = gs_pair_cleanup(ret, server, &result, cancellation)) != GS_OK) {
        return ret;
    }

    server->paired = true;
    server->serverCert = std::string((char*)serverCert.bytes(), serverCert.size());
    server->pinnedKey = pinnedKey;
    return GS_OK;
}

int gs_applist(PSERVER_DATA server, PAPP_LIST* list) {
    int ret = GS_OK;
    char url[4096];
    Data data;

    snprintf(url, sizeof(url), "https://%s:%u/applist?uniqueid=%s",
             server->serverInfo.address, server->httpsPort, unique_id.c_str());

    if (http_request(url, &data, HTTPRequestTimeoutMedium,
                     pinned_options(server)) != GS_OK)
        ret = GS_IO_ERROR;
    else if (xml_status(data) == GS_ERROR)
        ret = GS_ERROR;
    else if (xml_applist(data, list) != GS_OK)
        ret = GS_INVALID;
    return ret;
}

int gs_app_boxart(PSERVER_DATA server, int app_id, Data* out) {
    int ret = GS_OK;
    char url[4096];
    Data data;

    snprintf(
        url, sizeof(url),
        "https://%s:%u/appasset?uniqueid=%s&appid=%d&AssetType=2&AssetIdx=0",
        server->serverInfo.address, server->httpsPort, unique_id.c_str(), app_id);

    if (http_request(url, &data, HTTPRequestTimeoutMedium,
                     pinned_options(server)) != GS_OK) {
        ret = GS_IO_ERROR;
    } else {
        *out = data;
    }
    return ret;
}

int gs_start_app(PSERVER_DATA server, STREAM_CONFIGURATION* config, int appId,
                 bool sops, bool localaudio, int gamepad_mask,
                 const APOLLO_LAUNCH_OPTIONS* apolloOptions) {
    int ret = GS_OK;
    std::string result;

    if (config->height >= 2160 && !server->supports4K) {
        gs_set_error("4K not supported");
        return GS_NOT_SUPPORTED_4K;
    }

    Data rand = CryptoManager::random_bytes(16);
    if (rand.size() != 16) {
        gs_set_error("Failed to generate random data");
        return GS_FAILED;
    }
    memcpy(config->remoteInputAesKey, rand.bytes(), 16);

    char url[4096];
    int rikeyid = 0;

    Data data;

    std::string apolloQuery;
    if (apolloOptions && server->supportsExtendedLaunchOptions()) {
        if (apolloOptions->virtualDisplay) {
            if (!server->virtualDisplayCapable) {
                gs_set_error("Virtual display launch control is not supported by this host");
                return GS_NOT_SUPPORTED_4K;
            }
            if (!server->virtualDisplayDriverReady) {
                gs_set_error("The host virtual display driver is not ready; install or enable it on the host");
                return GS_WRONG_STATE;
            }
            apolloQuery += "&virtualDisplay=1";
        }
        if (!apolloOptions->appUuid.empty())
            apolloQuery += "&appuuid=" + apolloOptions->appUuid;
        if (apolloOptions->width > 0 && apolloOptions->height > 0)
            apolloQuery += "&resolution=" + std::to_string(apolloOptions->width) +
                           "x" + std::to_string(apolloOptions->height);
        if (apolloOptions->refreshRate > 0)
            apolloQuery += "&refreshRate=" + std::to_string(apolloOptions->refreshRate);
        int scaleFactor = apolloOptions->scaleFactor;
        if (scaleFactor <= 0)
            scaleFactor = 100;
        apolloQuery += "&scaleFactor=" + std::to_string(scaleFactor);
    }

    if (server->currentGame == 0) {
        int channelCounnt =
            config->audioConfiguration == AUDIO_CONFIGURATION_STEREO
                ? CHANNEL_COUNT_STEREO
                : CHANNEL_COUNT_51_SURROUND;
        int mask = config->audioConfiguration == AUDIO_CONFIGURATION_STEREO
                       ? CHANNEL_MASK_STEREO
                       : CHANNEL_MASK_51_SURROUND;
        const bool preciseRefreshHost = server->supportsPreciseRefreshRate();
        int fps = artemis::stream::launchModeFpsValue(
            config->fps, config->clientRefreshRateX100, preciseRefreshHost);
        // GFE SOPS path: keep integer fps <= 60. Apollo millihertz modes skip this.
        if (!preciseRefreshHost && sops && config->fps > 60)
            fps = 60;
        snprintf(url, sizeof(url),
                 "https://%s:%u/"
                 "launch?uniqueid=%s&appid=%d&mode=%dx%dx%d&additionalStates=1&"
                 "sops=%d&rikey=%s&rikeyid=%d&localAudioPlayMode=%d&"
                 "surroundAudioInfo=%d&remoteControllersBitmap=%d&gcmap=%d%s",
                 server->serverInfo.address, server->httpsPort, unique_id.c_str(), appId,
                 config->width, config->height, fps, sops, rand.hex().bytes(),
                 rikeyid, localaudio, (mask << 16) + channelCounnt,
                 gamepad_mask, gamepad_mask,
                 (std::string(LiGetLaunchUrlQueryParameters()) + apolloQuery).c_str());
    } else {
        snprintf(url, sizeof(url),
                 "https://%s:%u/resume?uniqueid=%s&rikey=%s&rikeyid=%d%s",
                 server->serverInfo.address, server->httpsPort, unique_id.c_str(),
                 rand.hex().bytes(), rikeyid,
                 (std::string(LiGetLaunchUrlQueryParameters()) + apolloQuery).c_str());
    }

    if ((ret = http_request(url, &data, HTTPRequestTimeoutLong,
                            pinned_options(server))) == GS_OK) {
        server->currentGame = appId;
    } else {
        goto exit;
    }

    if ((ret = xml_status(data) != GS_OK)) {
        goto exit;
    } else if ((ret = xml_search(data, "gamesession", &result)) != GS_OK) {
        goto exit;
    }

    if (result == "0") {
        ret = GS_FAILED;
        goto exit;
    }

    if (xml_search(data, "sessionUrl0", &result) == GS_OK) {
        // The host reports its own address here. On a proxied session that
        // address is not routable from the Switch, and moonlight-common-c
        // prefers this URL over the one it would build itself -- so without
        // rewriting it the RTSP handshake bypasses the proxy and the stream
        // dies right after pairing.
        if (is_proxied_session(server)) {
            result = rewrite_rtsp_host_to_loopback(result);
        }
        const std::string::size_type size = result.size();
        server->serverInfo.rtspSessionUrl = new char[size + 1];
        memcpy((void *) server->serverInfo.rtspSessionUrl, result.c_str(), size + 1);
    } else {
        brls::Logger::error("sessionUrl0 not found");
    }

exit:
    return ret;
}

int gs_quit_app(PSERVER_DATA server) {
    int ret = GS_OK;
    char url[4096];
    std::string result;
    Data data;

    snprintf(url, sizeof(url), "https://%s:%u/cancel?uniqueid=%s",
             server->serverInfo.address, server->httpsPort, unique_id.c_str());
    if ((ret = http_request(url, &data, HTTPRequestTimeoutMedium,
                            pinned_options(server))) != GS_OK)
        goto exit;

    if ((ret = xml_status(data) != GS_OK)) {
        goto exit;
    } else if ((ret = xml_search(data, "cancel", &result)) != GS_OK) {
        goto exit;
    }

    if (result == "0") {
        ret = GS_FAILED;
        goto exit;
    }

exit:
    return ret;
}

namespace {
constexpr uint32_t ApolloPermissionClipboardSet = 0x00010000;
constexpr uint32_t ApolloPermissionClipboardRead = 0x00020000;
constexpr size_t ApolloClipboardLimit = 64 * 1024;
}

int gs_clipboard_get(PSERVER_DATA server, std::string* text, long* httpStatus) {
    if (!server || !text ||
        !artemis::host::detectServerCapabilities(*server).clipboardSync) {
        gs_set_error("Clipboard is unsupported by this host");
        return GS_NOT_SUPPORTED_4K;
    }
    if (server->hasApolloPermissionField &&
        (server->permission & ApolloPermissionClipboardRead) == 0) {
        gs_set_error("Apollo denied clipboard read permission");
        return GS_WRONG_STATE;
    }
    char url[4096];
    snprintf(url, sizeof(url), "https://%s:%u/actions/clipboard?type=text",
             server->serverInfo.address, server->httpsPort);
    Data data;
    HTTPRequestOptions options = pinned_options(server);
    options.maxResponseBytes = ApolloClipboardLimit;
    options.sensitive = true;
    HTTPResponseInfo response;
    const int result = http_request(url, &data, HTTPRequestTimeoutMedium,
                                    options, &response);
    if (httpStatus) *httpStatus = response.status;
    if (result != GS_OK) return result;
    *text = std::string(reinterpret_cast<const char*>(data.bytes()), data.size());
    return GS_OK;
}

int gs_clipboard_set(PSERVER_DATA server, const std::string& text,
                     long* httpStatus) {
    if (!server ||
        !artemis::host::detectServerCapabilities(*server).clipboardSync) {
        gs_set_error("Clipboard is unsupported by this host");
        return GS_NOT_SUPPORTED_4K;
    }
    if (text.size() > ApolloClipboardLimit) {
        gs_set_error("Clipboard text exceeds the 64 KiB limit");
        return GS_INVALID;
    }
    if (server->hasApolloPermissionField &&
        (server->permission & ApolloPermissionClipboardSet) == 0) {
        gs_set_error("Apollo denied clipboard upload permission");
        return GS_WRONG_STATE;
    }
    char url[4096];
    snprintf(url, sizeof(url), "https://%s:%u/actions/clipboard?type=text",
             server->serverInfo.address, server->httpsPort);
    Data data;
    HTTPRequestOptions options = pinned_options(server);
    options.method = HTTPMethod::Post;
    options.body = text;
    options.contentType = "text/plain; charset=utf-8";
    options.maxResponseBytes = 4096;
    options.sensitive = true;
    HTTPResponseInfo response;
    const int result = http_request(url, &data, HTTPRequestTimeoutMedium,
                                    options, &response);
    if (httpStatus) *httpStatus = response.status;
    return result;
}

int gs_init(PSERVER_DATA server, const std::string address,
            const std::string& serverCert) {
    const auto parsed = artemis::host::parse_host_address(address);
    unsigned short httpPort = 47989; // Default HTTP port
    if (parsed.port.has_value()) {
        httpPort = *parsed.port;
    }

    if (parsed.host.empty()) {
        gs_set_error("Address is Empty");
        return GS_FAILED;
    }
    
    if (!CryptoManager::load_cert_key_pair()) {
        brls::Logger::info("Client: No certs, generate new...");

        if (!CryptoManager::generate_new_cert_key_pair()) {
            brls::Logger::info("Client: Failed to generate certs...");
            return GS_FAILED;
        }
    }

    http_init(Settings::instance().key_dir());

    LiInitializeServerInformation(&server->serverInfo);
    server->address = parsed.host;
    server->serverInfo.address = server->address.c_str();
    server->httpPort = httpPort;
    server->httpsPort = 0; /* Populated by load_server_status() */
    server->serverCert = serverCert;
    server->pinnedKey.clear();
    if (!serverCert.empty()) {
        server->pinnedKey = CryptoManager::public_key_pin(
            Data((char*)serverCert.c_str(), serverCert.size()));
        if (server->pinnedKey.empty()) {
            gs_set_error("The host's certificate changed, pair it again");
            return GS_CERT_MISMATCH;
        }
    }

    int result = load_server_status(server);
    if (result == GS_OK) {
        artemis::host::HostMetadata metadata;
        metadata.appVersion = server->serverInfoAppVersion;
        metadata.gfeVersion = server->serverInfoGfeVersion;
        metadata.gsVersion = server->gsVersion;
        const auto metadataCapabilities =
            artemis::host::HostCapabilityPolicy::detect(metadata);
        server->hostIdentity = artemis::host::HostCapabilityPolicy::identityFor(
            metadataCapabilities.kind);

        if (metadataCapabilities.kind == artemis::host::HostKind::Sunshine) {
            if (auto probed = artemis::host::probeHostIdentity(
                    server->address, server->virtualDisplayCapable)) {
                server->hostIdentity = *probed;
            } else if (server->hasApolloPermissionField ||
                       !server->serverCommands.empty()) {
                server->hostIdentity =
                    artemis::host::HostCapabilityPolicy::identityFor(
                        artemis::host::HostKind::Apollo);
            }
        }
    }
    server->serverInfo.serverInfoAppVersion =
        server->serverInfoAppVersion.c_str();
    server->serverInfo.serverInfoGfeVersion =
        server->serverInfoGfeVersion.c_str();
    return result;
}
