// SPDX-License-Identifier: Apache-2.0
//
// The macOS chain verifier refuses what it must, without the network: the table in
// ChainVerifierTestSupport.hpp, against Security.framework's trust evaluation.
#include <core/async/IExecutor.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>

#include "../ChainVerifierTestSupport.hpp"
#include "DarwinChainVerifier.hpp"

TEST_CASE("the macOS chain verifier refuses what no trust store vouches for",
          "[net][tls][verifier][platform]")
{
    core::net::testing::requireVerifierRefusals([](core::async::IExecutor& blocking) {
        return core::net::detail::makeDarwinChainVerifier(blocking);
    });
}

TEST_CASE("the macOS chain verifier never follows a certificate's AIA URL", "[net][tls][verifier][platform]")
{
    // An intermediate fetched from a URL the server's certificate names is a request to a host the
    // server chose; an incomplete chain is refused instead, as OpenSSL refuses it elsewhere.
    auto const allowed =
        core::net::detail::networkFetchAllowed({ core::net::testing::untrustedLocalhost() }, "localhost");
    REQUIRE(allowed.has_value());
    CHECK_FALSE(*allowed);
}

TEST_CASE("the macOS chain verifier checks an IP literal against the leaf's IP subjectAltNames",
          "[net][tls][verifier][platform]")
{
    // The verifier hands Security.framework the literal as the SSL policy's host name. Trusted by an
    // anchor of the case's own, the name check is all that can refuse: the address the certificate
    // carries as an iPAddress verifies; another address, and an address written only as a dNSName,
    // do not.
    auto const derOf = [](std::string const& pem) {
        auto anchors = core::net::trustAnchorsFromPem(pem);
        REQUIRE(anchors.has_value());
        REQUIRE(anchors->certificates.size() == 1);
        return anchors->certificates.front();
    };
    auto const byAddress =
        core::net::generateSelfSignedCertificate({ .commonName = "core-test",
                                                   .subjectNames = { "127.0.0.1", "::1" },
                                                   .validity = std::chrono::days { 365 } });
    auto const byName = core::net::generateSelfSignedCertificate({ .commonName = "core-test",
                                                                   .subjectNames = { "localhost" },
                                                                   .validity = std::chrono::days { 365 } });
    // "127.0.0.1" as a dNSName: text, not an address.
    auto const byText = core::net::generateSelfSignedCertificate(
        { .commonName = "core-test",
          .subjectNames = { "127.0.0.1" },
          .subjectNameEntries = core::net::SubjectNameEntries::DnsOnly,
          .validity = std::chrono::days { 365 } });
    REQUIRE(byAddress.has_value());
    REQUIRE(byName.has_value());
    REQUIRE(byText.has_value());
    auto const address = derOf(byAddress->certPem);
    auto const name = derOf(byName->certPem);
    auto const text = derOf(byText->certPem);

    CHECK(core::net::detail::evaluateAgainstAnchor({ address }, "127.0.0.1", address).has_value());
    CHECK(core::net::detail::evaluateAgainstAnchor({ address }, "::1", address).has_value());
    auto const probe = core::net::detail::evaluateAgainstAnchor({ name }, "localhost", name);
    INFO((probe ? std::string {} : probe.error().message));
    CHECK(probe.has_value());

    auto const otherAddress = core::net::detail::evaluateAgainstAnchor({ address }, "127.0.0.2", address);
    REQUIRE_FALSE(otherAddress.has_value());
    CHECK(otherAddress.error().kind == core::net::TlsFailureKind::Certificate);
    auto const dnsOnly = core::net::detail::evaluateAgainstAnchor({ text }, "127.0.0.1", text);
    REQUIRE_FALSE(dnsOnly.has_value());
    CHECK(dnsOnly.error().kind == core::net::TlsFailureKind::Certificate);
}
