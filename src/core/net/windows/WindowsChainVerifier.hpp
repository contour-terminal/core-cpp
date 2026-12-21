// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// The Windows chain verifier: `CertGetCertificateChain` and the SSL chain policy, which honour the
/// Disallowed store and Automatic Root Update, and never fetch an intermediate a certificate's
/// Authority Information Access names. Private to `core::net_tls`.

#include <core/async/IExecutor.hpp>
#include <core/net/Tls.hpp>

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace core::net::detail
{

/// @return The flags every chain is built with: `CERT_CHAIN_DISABLE_AIA`, so the engine fetches no
///         intermediate from a URL the server's certificate names.
[[nodiscard]] std::uint32_t chainBuildFlags() noexcept;

/// Evaluates @p chain for @p serverName as a verification does -- the chain built for server
/// authentication, the SSL policy -- but with the policy told to accept a root no store holds
/// (`SECURITY_FLAG_IGNORE_UNKNOWN_CA`), so the name check decides. For the case that proves an IP
/// literal is checked against the leaf's IP subjectAltNames without installing a root. Blocking.
/// @param chain The presented chain, leaf first.
/// @param serverName The name it is checked for: a DNS name, or an IP literal without brackets.
/// @return Nothing when the name matches; otherwise the certificate failure.
[[nodiscard]] std::expected<void, TlsFailure> evaluateIgnoringUnknownRoot(
    std::vector<DerCertificate> const& chain, std::string const& serverName);

/// Builds the verifier `CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL)` decides for.
/// @param blocking Where the evaluation runs. Must outlive it.
/// @return The verifier.
[[nodiscard]] std::shared_ptr<IChainVerifier> makeWindowsChainVerifier(async::IExecutor& blocking);

} // namespace core::net::detail
