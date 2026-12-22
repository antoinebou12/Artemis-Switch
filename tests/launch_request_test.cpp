#include "LaunchRequest.hpp"

#include <cassert>
#include <string>

using namespace artemis::gamestream;

int main() {
    LaunchRequest request;
    request.uniqueId = "0123";
    request.appId = 42;
    request.width = 1280;
    request.height = 720;
    request.fps = 60;
    request.sops = true;
    request.riKeyHex = "ABCD";
    request.surroundAudioInfo = (0x3 << 16) + 2;
    request.gamepadMask = 1;
    request.extraQuery = "&corever=1";

    const std::string query =
        "?uniqueid=0123&appid=42&mode=1280x720x60&additionalStates=1&sops=1"
        "&rikey=ABCD&rikeyid=0&localAudioPlayMode=0&surroundAudioInfo=196610"
        "&remoteControllersBitmap=1&gcmap=1&corever=1";

    assert(launchRequestPath(request) == "launch" + query);
    request.resume = true;
    assert(launchRequestPath(request) == "resume" + query);

    assert(std::string(launchResultNode(false)) == "gamesession");
    assert(std::string(launchResultNode(true)) == "resume");
    return 0;
}
