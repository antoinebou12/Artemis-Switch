#pragma once

namespace artemis::stream {

// Values of STREAM_CONFIGURATION::encryptionFlags, checked against Limelight.h
// where the session uses them.
constexpr int kEncryptNone = 0;
constexpr int kEncryptAudio = 1;
constexpr int kEncryptVideo = 2;
constexpr int kEncryptAll = -1;

// What the client opts in to. A host can still require video encryption, and
// moonlight-common-c then encrypts it whatever is returned here.
constexpr int streamEncryptionFlags(bool isSunshine, bool encryptVideo) {
    if (isSunshine)
        return encryptVideo ? kEncryptAll : kEncryptAudio;
    return encryptVideo ? kEncryptVideo : kEncryptNone;
}

} // namespace artemis::stream
