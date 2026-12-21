// SPDX-License-Identifier: Apache-2.0
//
// The Windows chain verifier refuses what it must, without the network: the table in
// ChainVerifierTestSupport.hpp, against CryptoAPI's chain engine and SSL policy.
#include <core/async/IExecutor.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

#include <windows.h>

// After <windows.h>, which declares the types it uses; every core-cpp target builds with
// WIN32_LEAN_AND_MEAN, under which <windows.h> does not include it.
#include <wincrypt.h>

#include "../ChainVerifierTestSupport.hpp"
#include "WindowsChainVerifier.hpp"

TEST_CASE("the Windows chain verifier refuses what no trust store vouches for",
          "[net][tls][verifier][platform]")
{
    core::net::testing::requireVerifierRefusals([](core::async::IExecutor& blocking) {
        return core::net::detail::makeWindowsChainVerifier(blocking);
    });
}

TEST_CASE("the Windows chain verifier never follows a certificate's AIA URL",
          "[net][tls][verifier][platform]")
{
    // An intermediate fetched from a URL the server's certificate names is a request to a host the
    // server chose; an incomplete chain is refused instead, as OpenSSL refuses it elsewhere.
    CHECK((core::net::detail::chainBuildFlags() & CERT_CHAIN_DISABLE_AIA) != 0);
}

TEST_CASE("the Windows chain verifier checks an IP literal against the leaf's IP subjectAltNames",
          "[net][tls][verifier][platform]")
{
    // The verifier hands CryptoAPI's SSL policy the literal as the server name. With an unknown root
    // accepted, the name check is all that can refuse: the address the certificate carries as an
    // iPAddress verifies; another address does not, and nor does an address against a certificate
    // whose only entry is the dNSName `localhost`. An address spelled AS a dNSName is not asked here:
    // a verifier context checks the leaf's name itself before any verifier runs (TrustStore_test.cpp).
    auto const derOf = [](std::string const& pem) {
        auto anchors = core::net::trustAnchorsFromPem(pem);
        REQUIRE(anchors.has_value());
        REQUIRE(anchors->certificates.size() == 1);
        return anchors->certificates.front();
    };
    auto const byAddress = core::net::generateSelfSignedCertificate(
        { .commonName = "core-test", .subjectNames = { "127.0.0.1", "::1" } });
    auto const byName = core::net::generateSelfSignedCertificate(
        { .commonName = "core-test", .subjectNames = { "localhost" } });
    REQUIRE(byAddress.has_value());
    REQUIRE(byName.has_value());
    auto const address = derOf(byAddress->certPem);
    auto const name = derOf(byName->certPem);

    auto const matched = core::net::detail::evaluateIgnoringUnknownRoot({ address }, "127.0.0.1");
    INFO((matched ? std::string {} : matched.error().message));
    CHECK(matched.has_value());
    CHECK(core::net::detail::evaluateIgnoringUnknownRoot({ address }, "::1").has_value());
    CHECK(core::net::detail::evaluateIgnoringUnknownRoot({ name }, "localhost").has_value());

    auto const otherAddress = core::net::detail::evaluateIgnoringUnknownRoot({ address }, "127.0.0.2");
    REQUIRE_FALSE(otherAddress.has_value());
    CHECK(otherAddress.error().kind == core::net::TlsFailureKind::Certificate);
    auto const dnsOnly = core::net::detail::evaluateIgnoringUnknownRoot({ name }, "127.0.0.1");
    REQUIRE_FALSE(dnsOnly.has_value());
    CHECK(dnsOnly.error().kind == core::net::TlsFailureKind::Certificate);
}
