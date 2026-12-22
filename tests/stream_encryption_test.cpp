#include "StreamEncryption.hpp"

#include <cassert>

using namespace artemis::stream;

int main() {
    // On: everything the host supports, as before the setting existed.
    assert(streamEncryptionFlags(true, true) == kEncryptAll);
    assert(streamEncryptionFlags(false, true) == kEncryptVideo);

    // Off: only video changes, audio stays encrypted.
    assert(streamEncryptionFlags(true, false) == kEncryptAudio);
    assert((streamEncryptionFlags(true, false) & kEncryptVideo) == 0);
    assert(streamEncryptionFlags(false, false) == kEncryptNone);

    return 0;
}
