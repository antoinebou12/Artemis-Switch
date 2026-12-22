#!/usr/bin/env python3
"""Run the production certificate pinning paths against fakes.

The functions are extracted from the sources and built with stubs, so this
checks how pins and pin failures are handled, not the TLS backend itself:

* transport: http_request, load_server_status, gs_pair_cleanup and
  connect_to_addresses_sync against a fake curl
* saving: AddHostTab::connectHost, AddHostTab::pairHost, savePairedHost and
  Settings::server_cert against a fake client and UI

Based on the test of the same name in XITRIX/Moonlight-Switch#412.
"""

import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

LOGGER = r"""
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "errors.h"
#include "http.h"

namespace brls { struct Logger {
    template <typename... A> static void info(A&&...) {}
    template <typename... A> static void warning(A&&...) {}
    template <typename... A> static void error(A&&...) {}
}; }

Data::Data(size_t) {}
Data::Data(const unsigned char*, size_t) {}
Data::Data(const Data&) {}
Data& Data::operator=(const Data&) { return *this; }
Data::~Data() {}
"""

TRANSPORT = r"""
static std::string lastError;
void gs_set_error(std::string error) { lastError = error; }
std::string gs_error() { return lastError; }

typedef void CURL;
typedef long long curl_off_t;
struct curl_slist {};
enum { CURL_ERROR_SIZE = 256 };
enum CURLINFO { CURLINFO_RESPONSE_CODE };
enum CURLcode {
    CURLE_OK = 0,
    CURLE_NOT_BUILT_IN = 4,
    CURLE_OPERATION_TIMEDOUT = 28,
    CURLE_ABORTED_BY_CALLBACK = 42,
    CURLE_SSL_PINNEDPUBKEYNOTMATCH = 90,
};
enum CURLoption {
    CURLOPT_VERBOSE, CURLOPT_ERRORBUFFER, CURLOPT_WRITEDATA, CURLOPT_URL,
    CURLOPT_TIMEOUT, CURLOPT_NOPROGRESS, CURLOPT_XFERINFOFUNCTION,
    CURLOPT_XFERINFODATA, CURLOPT_CONNECTTIMEOUT_MS, CURLOPT_TIMEOUT_MS,
    CURLOPT_FAILONERROR, CURLOPT_POST, CURLOPT_POSTFIELDS,
    CURLOPT_POSTFIELDSIZE_LARGE, CURLOPT_HTTPHEADER, CURLOPT_PINNEDPUBLICKEY,
};

static CURLcode pinResult = CURLE_OK;
static CURLcode performResult = CURLE_OK;
static int performs = 0;
static std::string pinned;
static int curlFrees = 0;
static int headerLists = 0;

CURLcode curl_easy_setopt(CURL*, CURLoption option, ...) {
    if (option != CURLOPT_PINNEDPUBLICKEY)
        return CURLE_OK;
    va_list args;
    va_start(args, option);
    pinned = va_arg(args, const char*);
    va_end(args);
    return pinResult;
}
CURLcode curl_easy_perform(CURL*) { performs++; return performResult; }
CURLcode curl_easy_getinfo(CURL*, CURLINFO, long* status) {
    *status = 200;
    return CURLE_OK;
}
const char* curl_easy_strerror(CURLcode) { return "curl error"; }
static curl_slist headerList;
curl_slist* curl_slist_append(curl_slist*, const char*) {
    headerLists++;
    return &headerList;
}
void curl_slist_free_all(curl_slist*) { headerLists--; }
static int curlHandle;
CURL* makeCurl() { return &curlHandle; }
void freeCurl(CURL*) { curlFrees++; }

static void reset(CURLcode pin, CURLcode perform) {
    pinResult = pin;
    performResult = perform;
    performs = 0;
    curlFrees = 0;
    pinned.clear();
    lastError.clear();
}

#define MAX_SUPPORTED_GFE_VERSION 7
#define MIN_SUPPORTED_GFE_VERSION 3
struct SERVER_DATA {
    int httpsPort = 47984;
    int serverMajorVersion = 7;
    bool paired = false;
};
typedef SERVER_DATA* PSERVER_DATA;
static std::vector<int> serverinfoResults;
static std::vector<bool> serverinfoHttps;
static int load_serverinfo(PSERVER_DATA, bool https) {
    serverinfoHttps.push_back(https);
    int ret = serverinfoResults.front();
    serverinfoResults.erase(serverinfoResults.begin());
    return ret;
}

static int unpairs = 0;
int gs_unpair(PSERVER_DATA) { unpairs++; return GS_OK; }

static std::vector<int> initResults;
static std::vector<std::string> initCerts;
int gs_init(SERVER_DATA*, const std::string address, const std::string& cert) {
    initCerts.push_back(cert);
    int ret = initResults.front();
    initResults.erase(initResults.begin());
    gs_set_error("failed " + address);
    return ret;
}

struct RemoteRouteLease {
    bool refused() const { return false; }
};
namespace artemis::remote {
RemoteRouteLease acquireRouteFor(const std::string&) { return {}; }
std::string routeRefusalReason(const RemoteRouteLease&) { return ""; }
std::string connectAddressFor(const RemoteRouteLease&,
                              const std::string& address) { return address; }
void logConnectionAttempt(const RemoteRouteLease&, const std::string&,
                          const std::string&) {}
void logConnectionResult(const RemoteRouteLease&, const std::string&, bool,
                         const std::string&) {}
}
namespace artemis::host {
enum class HostKind { Punktfunk };
struct HostIdentity { HostKind kind; };
static int probes = 0;
HostIdentity* probePunktfunkIdentity(const std::string&) {
    probes++;
    return nullptr;
}
const char* punktfunkGameStreamRequiredError() { return "punktfunk"; }
}
"""

TRANSPORT_SCENARIOS = r"""
int main() {
    Data data;
    HTTPRequestOptions options;

    reset(CURLE_OK, CURLE_OK);
    assert(http_request("https://host", &data, HTTPRequestTimeoutLow, options)
           == GS_OK);
    assert(pinned.empty() && performs == 1);

    options.pinnedKey = "sha256//key";
    reset(CURLE_OK, CURLE_OK);
    assert(http_request("https://host", &data, HTTPRequestTimeoutLow, options)
           == GS_OK);
    assert(pinned == "sha256//key" && performs == 1);

    reset(CURLE_OK, CURLE_SSL_PINNEDPUBKEYNOTMATCH);
    assert(http_request("https://host", &data, HTTPRequestTimeoutLow, options)
           == GS_CERT_MISMATCH);

    // A backend that can't pin must not send the request unpinned
    options.contentType = "text/plain";
    reset(CURLE_NOT_BUILT_IN, CURLE_OK);
    assert(http_request("https://host", &data, HTTPRequestTimeoutLow, options)
           == GS_CERT_UNCHECKED);
    assert(performs == 0 && curlFrees == 1 && headerLists == 0);
    assert(!lastError.empty());

    options.suppressErrors = true;
    reset(CURLE_NOT_BUILT_IN, CURLE_OK);
    assert(http_request("https://host", &data, HTTPRequestTimeoutLow, options)
           == GS_CERT_UNCHECKED);
    assert(performs == 0 && lastError.empty());

    // Without a pin the option is never set, so any backend works
    reset(CURLE_NOT_BUILT_IN, CURLE_OK);
    assert(http_request("https://host", &data, HTTPRequestTimeoutLow, {})
           == GS_OK);

    // A certificate error is final, anything else falls back to HTTP
    SERVER_DATA server;
    for (int failure : {GS_CERT_MISMATCH, GS_CERT_UNCHECKED}) {
        serverinfoResults = {failure, GS_OK};
        serverinfoHttps.clear();
        assert(load_server_status(&server) == failure);
        assert(serverinfoHttps == std::vector<bool>{true});
    }
    serverinfoResults = {GS_IO_ERROR, GS_OK};
    serverinfoHttps.clear();
    assert(load_server_status(&server) == GS_OK);
    assert((serverinfoHttps == std::vector<bool>{true, false}));

    std::string address, error;
    SERVER_DATA connected;
    RemoteRouteLease lease;
    for (int failure : {GS_CERT_MISMATCH, GS_CERT_UNCHECKED}) {
        initResults = {failure, GS_IO_ERROR};
        initCerts.clear();
        artemis::host::probes = 0;
        assert(connect_to_addresses_sync({"local", "remote"}, "cert", address,
                                         connected, error, lease) == failure);
        assert(error == "failed local" && address.empty());
        assert((initCerts == std::vector<std::string>{"cert", "cert"}));
        assert(artemis::host::probes == 0);
    }

    // Failing to pair undoes a new pairing but keeps an existing one
    for (bool paired : {false, true}) {
        const int expected = paired ? 0 : 1;
        server.paired = paired;
        unpairs = 0;
        assert(gs_pair_cleanup(GS_PAIR_WRONG_PIN, &server, nullptr, {}) ==
               GS_PAIR_WRONG_PIN);
        assert(unpairs == expected && server.paired == paired);

        CancellationToken cancelled;
        assert(cancelled.cancel());
        unpairs = 0;
        assert(gs_pair_cleanup(GS_OK, &server, nullptr, cancelled) ==
               GS_CANCELLED);
        assert(unpairs == expected && server.paired == paired);

        unpairs = 0;
        assert(gs_pair_cleanup(GS_OK, &server, nullptr, {}) == GS_OK);
        assert(unpairs == 0);
    }
}
"""

SAVING = r"""
#include "HostEndpoints.hpp"
#include "UsableMac.hpp"

std::string operator""_i18n(const char* key, size_t) { return key; }

struct App { std::string name; int app_id; };
"""

SAVING_FAKES = r"""
struct Settings {
    static Settings& instance() { static Settings settings; return settings; }
    std::string server_cert(const Host& host) const;
    std::vector<Host> hosts() const { return m_hosts; }
    void add_host(const Host& host) { added.push_back(host); }
    std::vector<Host> m_hosts;
    std::vector<Host> added;
};

namespace brls {
using Time = int64_t;
Time getCPUTimeUsec() { return 0; }
struct Label {
    std::string getFullText() { return "text"; }
    void setText(const std::string&) {}
};
struct RepeatingTimer {
    void setCallback(const std::function<void()>&) {}
    void start(int) {}
    void stop() {}
};
struct Dialog {
    void open() {}
    void close(const std::function<void()>& done) { done(); }
    void dismiss(const std::function<void()>& done) { done(); }
    Label* getView(const char*) { static Label label; return &label; }
};
}
using brls::Dialog;

static std::function<void()> cancelDialog;
Dialog* createLoadingDialog(const std::string&,
                            const std::function<void()>& cancel = nullptr) {
    static Dialog dialog;
    cancelDialog = cancel;
    return &dialog;
}
static std::vector<std::string> errors;
void showAlert(const std::string&, const std::function<void()>& cb) { cb(); }
void showError(const std::string& error, const std::function<void()>& cb) {
    errors.push_back(error);
    cb();
}
static std::string nextPin = "1234";
std::string random_pin() { return nextPin; }
std::string pin_expires_text(brls::Time) { return ""; }

struct MainTabs {
    static MainTabs* getInstanse() { static MainTabs tabs; return &tabs; }
    void refillTabs() { refills++; }
    int refills = 0;
};

struct SERVER_DATA {
    std::string hostname = "pc", mac = "11:22:33:44:55:66", serverCert;
    bool paired = false;
};
template <typename T> struct GSResult {
    T data{};
    std::string message;
    bool isSuccess() const { return message.empty(); }
    const T& value() const { return data; }
    std::string error() const { return message; }
};

// The host presents hostCert; a pin that differs is refused
static std::string hostCert, provenCert, pairError;
static bool hostPaired, cancelPairing;
struct GameStreamClient {
    static GameStreamClient& instance() {
        static GameStreamClient client;
        return client;
    }
    void connect(const Host& host,
                 const std::function<void(GSResult<SERVER_DATA>)>& callback) {
        pins.push_back(host.serverCert);
        GSResult<SERVER_DATA> result;
        result.data.paired = hostPaired;
        if (!host.serverCert.empty() && host.serverCert != hostCert)
            result.message = "host/cert_changed";
        callback(result);
    }
    void pair(const Host&, const std::string&,
              const std::function<void(GSResult<bool>)>& callback,
              const CancellationToken&) {
        pairs++;
        if (cancelPairing)
            cancelDialog();
        callback({true, cancelPairing ? "cancelled" : pairError});
    }
    SERVER_DATA server_data(const Host&) {
        SERVER_DATA data;
        data.serverCert = provenCert;
        return data;
    }
    std::vector<std::string> pins;
    int pairs = 0;
};

static int searches = 0;
struct AddHostTab {
    void connectHost(const Host& host);
    static void pairHost(const Host& host,
                         const std::function<void(bool)>& finished);
    static void pauseSearching() {}
    static void startSearching() { searches++; }
    std::shared_ptr<std::atomic<std::uint64_t>> probeGeneration =
        std::make_shared<std::atomic<std::uint64_t>>(0);
};
"""

SAVING_SCENARIOS = r"""
static void reset(const std::vector<Host>& saved, bool paired) {
    Settings::instance() = {};
    Settings::instance().m_hosts = saved;
    GameStreamClient::instance() = {};
    errors.clear();
    nextPin = "1234";
    hostCert = provenCert = "cert";
    pairError.clear();
    hostPaired = paired;
    cancelPairing = false;
    searches = 0;
}

int main() {
    using Pins = std::vector<std::string>;
    auto& client = GameStreamClient::instance();
    auto& settings = Settings::instance();
    AddHostTab tab;

    Host saved;
    saved.address = "192.168.1.2";
    saved.hostname = "pc";
    saved.mac = "11:22:33:44:55:66";
    saved.serverCert = "cert";
    Host found;
    found.address = saved.address;
    Host moved;
    moved.address = "10.0.0.2";

    // New host: pairs and is saved with the certificate it proved
    reset({}, false);
    tab.connectHost(found);
    assert(client.pairs == 1 && settings.added.size() == 1);
    assert(settings.added[0].serverCert == "cert" && searches == 1);

    // Already paired, nothing saved: pairs again instead of saving it unpinned
    reset({}, true);
    tab.connectHost(found);
    assert(client.pairs == 1 && settings.added.size() == 1);
    assert(settings.added[0].serverCert == "cert");

    // Already paired and saved: connects with the pin and keeps it
    reset({saved}, true);
    tab.connectHost(found);
    assert(client.pins == Pins{"cert"} && client.pairs == 0);
    assert(settings.added.size() == 1);
    assert(settings.added[0].serverCert == "cert");

    // Saved before certificates were: pairs to get one
    Host legacy = saved;
    legacy.serverCert.clear();
    reset({legacy}, true);
    tab.connectHost(found);
    assert(client.pairs == 1 && settings.added.size() == 1);
    assert(settings.added[0].serverCert == "cert");

    // A saved host at a new address has to prove the saved certificate
    reset({saved}, true);
    tab.connectHost(moved);
    assert((client.pins == Pins{"", "cert"}) && client.pairs == 0);
    assert(settings.added.size() == 1);
    assert(settings.added[0].serverCert == "cert");
    assert(settings.added[0].address == moved.address);

    // ...so another PC claiming its MAC is refused, as is a changed one
    for (const Host& host : {found, moved}) {
        reset({saved}, true);
        hostCert = "other";
        tab.connectHost(host);
        assert(client.pins.back() == "cert" && client.pairs == 0);
        assert(settings.added.empty());
        assert(errors == Pins{"host/cert_changed"} && searches == 1);
    }

    // Nothing is saved, and the caller hears once, when pairing fails...
    int calls = 0;
    const auto refused = [&calls](bool paired) { assert(!paired); calls++; };
    reset({}, true);
    pairError = "wrong pin";
    AddHostTab::pairHost(found, refused);
    assert(calls == 1 && settings.added.empty() && errors.size() == 1);

    // ...is cancelled...
    reset({}, true);
    cancelPairing = true;
    AddHostTab::pairHost(found, refused);
    assert(calls == 2 && settings.added.empty() && errors.empty());

    // ...has no PIN...
    reset({}, true);
    nextPin.clear();
    AddHostTab::pairHost(found, refused);
    assert(calls == 3 && settings.added.empty() && client.pairs == 0);

    // ...or leaves no certificate, even over an older saved one
    reset({saved}, true);
    provenCert.clear();
    AddHostTab::pairHost(saved, refused);
    assert(calls == 4 && settings.added.empty() && errors.size() == 1);

    // Pairing a changed host again replaces its certificate
    reset({saved}, true);
    hostCert = provenCert = "new";
    AddHostTab::pairHost(saved, [&calls](bool paired) {
        assert(paired);
        calls++;
    });
    assert(calls == 5 && settings.added.size() == 1);
    assert(settings.added[0].serverCert == "new");
}
"""


def method(source, signature):
    """The definition starting at signature, up to its closing brace."""
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def transport_test():
    http = read("app/src/libgamestream/http.cpp")
    client = read("app/src/libgamestream/client.cpp")
    streaming = read("app/src/streaming/GameStreamClient.cpp")
    request = "int http_request(const std::string& url, Data* data,\n"
    # Skip the overload without options, it only forwards to this one
    options = http.index("const HTTPRequestOptions& options")
    return "\n".join(
        [
            LOGGER,
            TRANSPORT,
            method(http, "struct HTTP_DATA {") + ";",
            method(http, "static int _cancel_curl("),
            method(http[http.rindex(request, 0, options) :], request),
            method(client, "static int load_server_status("),
            method(client, "static int gs_pair_cleanup("),
            method(streaming, "int connect_to_addresses_sync("),
            TRANSPORT_SCENARIOS,
        ]
    )


def saving_test():
    header = read("app/src/utils/Settings.hpp")
    settings = read("app/src/utils/Settings.cpp")
    add_host = read("app/src/add_host_tab.cpp")
    return "\n".join(
        [
            LOGGER,
            SAVING,
            method(header, "struct Host {") + ";",
            method(header, "inline bool hosts_match("),
            SAVING_FAKES,
            method(settings, "const Host* find_host("),
            method(settings, "std::string Settings::server_cert("),
            method(add_host, "bool savePairedHost("),
            method(add_host, "void AddHostTab::connectHost("),
            method(add_host, "void AddHostTab::pairHost("),
            SAVING_SCENARIOS,
        ]
    )


def build_and_run(cxx, folder, name, code):
    source = folder / f"{name}.cpp"
    source.write_text(code, encoding="utf-8")
    binary = folder / f"{name}.exe"
    includes = ["libgamestream", "crypto", "host", "utils"]
    command = [cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror"]
    command += ["-Wno-unused-function", "-Wno-unused-parameter"]
    for include in includes:
        command += ["-I", str(ROOT / "app/src" / include)]
    subprocess.run([*command, str(source), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)


def main():
    cxx = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("CXX")
    cxx = cxx or shutil.which("c++") or shutil.which("g++")
    if not cxx:
        raise SystemExit("A host C++ compiler is required for pinning tests")
    tests = {"transport": transport_test(), "saving": saving_test()}
    with tempfile.TemporaryDirectory(prefix="artemis-pinning-") as name:
        with ThreadPoolExecutor() as pool:
            jobs = [
                pool.submit(build_and_run, cxx, Path(name), test, code)
                for test, code in tests.items()
            ]
            for job in jobs:
                job.result()
    print("Pinning: no unpinned request, HTTP fallback or unpinned save")


if __name__ == "__main__":
    main()
