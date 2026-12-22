#include "../app/src/host/HostEndpoints.hpp"

#include <cassert>
#include <string>
#include <vector>

int main() {
    {
        const auto addresses = ordered_connection_addresses(
            {}, "192.168.1.10", "100.64.1.2");
        assert(addresses.size() == 2);
        assert(addresses[0] == "192.168.1.10");
        assert(addresses[1] == "100.64.1.2");
    }

    {
        std::vector<HostEndpoint> endpoints = {
            {"Tailscale", "100.64.1.2", 1},
            {"LAN", "192.168.1.10", 0},
            {"Public", "203.0.113.5", 2},
        };
        const auto addresses =
            ordered_connection_addresses(endpoints, "", "");
        assert(addresses.size() == 3);
        assert(addresses[0] == "192.168.1.10");
        assert(addresses[1] == "100.64.1.2");
        assert(addresses[2] == "203.0.113.5");
    }

    {
        std::vector<HostEndpoint> endpoints;
        std::string address = "192.168.1.10";
        std::string remote;
        add_host_endpoint(endpoints, address, remote, "Tailscale",
                          "100.64.1.2");
        assert(endpoints.size() == 2);
        assert(address == "192.168.1.10");
        assert(remote == "100.64.1.2");
    }

    // Re-adding a discovered host must not lose the address the user typed.
    // Settings::merge_host() writes the discovered pair to the legacy fields
    // first, then adds each address as an endpoint.
    for (const std::string typed : {"100.64.1.2", "pc.tailnet.ts.net"}) {
        std::vector<HostEndpoint> endpoints = {{"Remote", typed, 0}};
        std::string address = "192.168.1.10";
        std::string remote = "203.0.113.5";
        for (const std::string found : {"192.168.1.10", "203.0.113.5"})
            add_host_endpoint(endpoints, address, remote, "Local", found);
        const auto addresses =
            ordered_connection_addresses(endpoints, address, remote);
        assert(addresses.size() == 3);
        assert(addresses[0] == typed);
        assert(address == typed);
    }

    return 0;
}
