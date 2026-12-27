// SPDX-License-Identifier: Apache-2.0
//
// A server and a client over loopback, built without exceptions: a question, its answer to the address
// it came from, and each of the failures a loop meets as a value.

#include <core/net/IpSocketAddress.hpp>
#include <core/net/UdpSocket.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string_view>

namespace
{

using namespace std::chrono_literals;
using core::net::NetErrorCode;

/// Counts the checks that failed, and says which.
class Checks
{
  public:
    /// @param name What is checked.
    /// @param passed Whether it holds.
    void expect(std::string_view name, bool passed)
    {
        std::printf("%s - %.*s\n", passed ? "ok" : "not ok", static_cast<int>(name.size()), name.data());
        if (!passed)
            ++_failures;
    }

    /// @return The program's exit code.
    [[nodiscard]] int exitCode() const { return _failures == 0 ? 0 : 1; }

  private:
    int _failures { 0 };
};

/// @param text The characters to send.
/// @return The same storage, as bytes.
[[nodiscard]] std::span<std::byte const> bytesOf(std::string_view text)
{
    return std::as_bytes(std::span { text });
}

} // namespace

int main()
{
    auto checks = Checks {};
    auto const loopback = toEndpoint(core::net::IpSocketAddress {
        .address = core::net::Ipv4Address { .octets = { 127, 0, 0, 1 } }, .port = 0 });
    auto const server = core::net::openEndpointUdpSocket(loopback);
    auto const client = core::net::openEndpointUdpSocket(loopback);
    checks.expect("two sockets open", server.has_value() && client.has_value());
    if (!server.has_value() || !client.has_value())
        return checks.exitCode();

    auto buffer = std::array<std::byte, 1500> {};
    auto const nothing = (*server)->receive(buffer, 0ms);
    checks.expect("an empty socket answers WouldBlock",
                  !nothing.has_value() && nothing.error().code == NetErrorCode::WouldBlock);

    checks.expect("the question is sent",
                  (*client)->send(bytesOf("question"), (*server)->localEndpoint()).has_value());
    auto const question = (*server)->receive(buffer, 5s);
    checks.expect("the question arrives", question.has_value() && question->size == 8);
    checks.expect("the answer is sent",
                  question.has_value() && (*server)->send(bytesOf("yes"), question->from).has_value());
    auto const answer = (*client)->receive(buffer, 5s);
    checks.expect("the answer arrives", answer.has_value() && answer->size == 3);

    auto const taken = core::net::openEndpointUdpSocket((*server)->localEndpoint());
    checks.expect("a taken port is a value",
                  !taken.has_value() && taken.error().code == NetErrorCode::AddressInUse);
    checks.expect("a name is looked up without exceptions",
                  core::net::defaultAddressResolver().resolveClassified("127.0.0.1", 1).has_value());

    // The text-addressed socket is in the same library.
    auto const named = core::net::openUdpSocket("127.0.0.1", 0, core::net::BroadcastMode::Off);
    checks.expect("openUdpSocket opens", named.has_value());

    (*server)->close();
    auto const closed = (*server)->receive(buffer, 0ms);
    checks.expect("a closed socket answers BadHandle",
                  !closed.has_value() && closed.error().code == NetErrorCode::BadHandle);
    return checks.exitCode();
}
