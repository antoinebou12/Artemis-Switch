#!/usr/bin/env python3
"""Run moonlight-common-c's encryption negotiation against each host mode.

The host decides what it supports and requires; the menu setting decides what
the client opts in to. Every combination has to end in an agreed stream.
"""

import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

FIXTURE = r"""
#include "StreamEncryption.hpp"
#include <cassert>
#include <cstdint>
#define SS_ENC_CONTROL_V2 0x01
#define SS_ENC_VIDEO 0x02
#define SS_ENC_AUDIO 0x04
#define ENCFLG_AUDIO 0x00000001
#define ENCFLG_VIDEO 0x00000002
static struct {int encryptionFlags;} StreamConfig;
static uint32_t EncryptionFeaturesSupported,EncryptionFeaturesRequested,EncryptionFeaturesEnabled;
static void Limelog(const char*,...){}
static void negotiate(){
"""

SCENARIOS = r"""
}
enum Host {Never,Opportunistic,Mandatory};
// What Sunshine and Apollo announce for each encryption mode (src/rtsp.cpp).
static uint32_t stream(Host host,bool menu){
    EncryptionFeaturesSupported=SS_ENC_CONTROL_V2|SS_ENC_AUDIO;
    EncryptionFeaturesRequested=SS_ENC_CONTROL_V2;
    EncryptionFeaturesEnabled=0;
    if(host!=Never)EncryptionFeaturesSupported|=SS_ENC_VIDEO;
    if(host==Mandatory)EncryptionFeaturesRequested|=SS_ENC_VIDEO|SS_ENC_AUDIO;
    StreamConfig.encryptionFlags=artemis::stream::streamEncryptionFlags(true,menu);
    negotiate();
    // Never ask for something the host did not offer.
    assert(!(EncryptionFeaturesEnabled&~EncryptionFeaturesSupported));
    // The host refuses the stream unless everything it requires is on.
    assert((EncryptionFeaturesEnabled&EncryptionFeaturesRequested)==EncryptionFeaturesRequested);
    assert(EncryptionFeaturesEnabled&SS_ENC_AUDIO);
    return EncryptionFeaturesEnabled&SS_ENC_VIDEO;
}
int main(){
    assert(!stream(Never,true));
    assert(!stream(Never,false));
    assert(stream(Opportunistic,true));
    assert(!stream(Opportunistic,false));
    assert(stream(Mandatory,true));
    assert(stream(Mandatory,false));
}
"""


def main():
    cxx = shutil.which("c++") or shutil.which("g++")
    if not cxx:
        raise SystemExit("A host C++ compiler is required for the encryption test")
    source = (ROOT / "extern/moonlight-common-c/src/SdpGenerator.c").read_text()
    start = source.index("if (EncryptionFeaturesSupported & SS_ENC_CONTROL_V2)")
    end = source.index("snprintf(", start)
    with tempfile.TemporaryDirectory(prefix="moonlight-encryption-") as directory:
        path = Path(directory) / "encryption.cpp"
        path.write_text(FIXTURE + source[start:end] + SCENARIOS)
        binary = path.with_suffix("")
        include = "-I" + str(ROOT / "app/src/features/stream")
        subprocess.run(
            [
                cxx,
                "-std=c++20",
                "-Wall",
                "-Wextra",
                "-Werror",
                include,
                str(path),
                "-o",
                str(binary),
            ],
            check=True,
        )
        subprocess.run([str(binary)], check=True)
    print("Encryption on, off, unsupported and required by the host all negotiate")


if __name__ == "__main__":
    main()
