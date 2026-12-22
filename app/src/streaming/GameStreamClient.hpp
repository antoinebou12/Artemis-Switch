#include "Data.hpp"
#include "Singleton.hpp"
#include "Settings.hpp"
#include "client.h"
#include "errors.h"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#pragma once

#include "remote_access/RemoteRouteLease.hpp"

template <typename T> struct GSResult {
  public:
    static GSResult success(T value) { return result(value, "", true); }

    static GSResult failure(std::string error, int code = GS_FAILED) {
        GSResult failed = result(T(), error, false);
        failed._code = code;
        return failed;
    }

    [[nodiscard]] bool isSuccess() const { return _isSuccess; }

    T value() const { return _value; }

    [[nodiscard]] std::string error() const { return _error; }

    [[nodiscard]] int code() const { return _code; }

  private:
    static GSResult result(T value, const std::string& error, bool isSuccess) {
        GSResult result;
        result._value = value;
        result._error = error;
        result._isSuccess = isSuccess;
        return result;
    }

    T _value;
    std::string _error;
    int _code = GS_OK;
    bool _isSuccess = false;
};

template <class T>
using ServerCallback = const std::function<void(GSResult<T>)>;

//struct Host;

struct AppInfo {
    std::string name;
    int app_id;
    std::string app_uuid;
    int server_order = 0;
    bool input_only = false;
};

inline constexpr const char* ApolloRemoteInputUuid =
    "8CB5C136-DA67-4F99-B4A1-F9CD35005CF4";

using AppInfoList = std::vector<AppInfo>;

class GameStreamClient : public Singleton<GameStreamClient> {
  public:
    SERVER_DATA server_data(const std::string& address) {
        return m_server_data[address];
    }
    SERVER_DATA server_data(const Host& host) {
        return server_data(active_address(host));
    }

    [[nodiscard]] std::string active_address(const Host& host) const;

    GameStreamClient();

    void start();
    void stop();

    static std::vector<std::string> host_addresses_for_find();
    static std::string external_address_for_mdns(const std::string& address = "");

    static bool can_find_host();
    static void find_hosts(ServerCallback<std::vector<Host>>& callback);
    static void cancel_find_hosts();

    static bool can_wake_up_host(const Host& host);
    static void wake_up_host(const Host& host, ServerCallback<bool>& callback);

    void connect(const std::string& address,
                 ServerCallback<SERVER_DATA>& callback);
    void connect(const Host& host, ServerCallback<SERVER_DATA>& callback);
    void pair(const std::string& address, const std::string& pin,
              ServerCallback<bool>& callback,
              const CancellationToken& cancellation = {});
    void pair(const Host& host, const std::string& pin,
              ServerCallback<bool>& callback,
              const CancellationToken& cancellation = {});
    void applist(const std::string& address,
                 ServerCallback<AppInfoList>& callback);
    void applist(const Host& host, ServerCallback<AppInfoList>& callback);
    void app_boxart(const std::string& address, int app_id,
                    ServerCallback<Data>& callback);
    void app_boxart(const Host& host, int app_id,
                    ServerCallback<Data>& callback);
    void start(const std::string& address, STREAM_CONFIGURATION config,
               int app_id, ServerCallback<STREAM_CONFIGURATION>& callback,
               const APOLLO_LAUNCH_OPTIONS& apolloOptions = {});
    void start(const Host& host, STREAM_CONFIGURATION config,
               int app_id, ServerCallback<STREAM_CONFIGURATION>& callback,
               const APOLLO_LAUNCH_OPTIONS& apolloOptions = {});
    void quit(const std::string& address, ServerCallback<bool>& callback);
    void quit(const Host& host, ServerCallback<bool>& callback);

    // Synchronous /cancel for process exit — async quit can be killed by
    // ThreadPool::shutdown before the HTTP request finishes.
    bool quitNow(const std::string& address);

  private:
    template <typename T, typename Worker>
    void with_cached_server_data(const std::string& address,
                                 const std::string& missingError,
                                 ServerCallback<T>& callback,
                                 Worker&& worker) {
        if (m_server_data.count(address) == 0) {
            callback(GSResult<T>::failure(missingError));
            return;
        }

        brls::async([this, address, callback,
                     worker = std::forward<Worker>(worker)]() mutable {
            worker(address, callback);
        });
    }

    void cache_server_data(const std::string& address, const SERVER_DATA& data);
    void connect_to_addresses(const std::vector<std::string>& addresses,
                              const std::string& activeKey,
                              const std::string& serverCert,
                              ServerCallback<SERVER_DATA>& callback);
    bool prepare_remote_route_for_stream(const std::string& address);
    void release_cancelled_pairing_connection(const std::string& address);

    std::map<std::string, SERVER_DATA> m_server_data;
    std::map<std::string, std::string> m_active_addresses;

    // Live tunnel routes, keyed the same way as m_active_addresses. A NetBird
    // session runs entirely through a local proxy, and pairing, the app list,
    // launch and the stream all use it -- so the lease has to live as long as
    // the connection does, not just the initial handshake.
    std::map<std::string, RemoteRouteLease> m_active_routes;
    STREAM_CONFIGURATION m_config;
};
