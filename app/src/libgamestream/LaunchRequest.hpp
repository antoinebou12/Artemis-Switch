#pragma once

#include <string>

namespace artemis::gamestream {

struct LaunchRequest {
    bool resume = false;
    std::string uniqueId;
    int appId = 0;
    int width = 0;
    int height = 0;
    int fps = 0;
    bool sops = false;
    std::string riKeyHex;
    int riKeyId = 0;
    bool localAudio = false;
    int surroundAudioInfo = 0;
    int gamepadMask = 0;
    // Appended verbatim; starts with '&' when not empty.
    std::string extraQuery;
};

// Path and query of the request that starts or resumes a stream.
//
// Both verbs carry the same configuration: a host may recreate its display when
// a disconnected session is resumed, and it needs the mode to do so. Idea from
// Moonlight-Switch PR #398 by hpeng526.
inline std::string launchRequestPath(const LaunchRequest& r) {
    const std::string mask = std::to_string(r.gamepadMask);
    return std::string(r.resume ? "resume" : "launch") +
           "?uniqueid=" + r.uniqueId + "&appid=" + std::to_string(r.appId) +
           "&mode=" + std::to_string(r.width) + "x" +
           std::to_string(r.height) + "x" + std::to_string(r.fps) +
           "&additionalStates=1&sops=" + (r.sops ? "1" : "0") +
           "&rikey=" + r.riKeyHex + "&rikeyid=" + std::to_string(r.riKeyId) +
           "&localAudioPlayMode=" + (r.localAudio ? "1" : "0") +
           "&surroundAudioInfo=" + std::to_string(r.surroundAudioInfo) +
           "&remoteControllersBitmap=" + mask + "&gcmap=" + mask +
           r.extraQuery;
}

// XML element in which the host reports whether the request was accepted. The
// two verbs answer in different elements.
inline const char* launchResultNode(bool resume) {
    return resume ? "resume" : "gamesession";
}

} // namespace artemis::gamestream
