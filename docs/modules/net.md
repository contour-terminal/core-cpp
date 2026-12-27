# net

The event loop and its backends, sockets, timers, TLS and an HTTP server. Namespace `core::net`,
directory `src/core/net/`. Four targets:

| Target | Kind | What it has | Builds |
|---|---|---|---|
| `core::net_types` | header-only | `NetError`, `NetErrorCode`, `IoResult` | everywhere, Emscripten included |
| `core::net_datagram` | static | the datagram sockets that need no event loop, and the addresses: `IEndpointDatagramSocket`, `IDatagramSocket`, `UdpSocket.hpp`, `SharedPortDatagram.hpp`, `SocketAddress.hpp`, `IpSocketAddress.hpp`, `testing/InMemoryDatagram.hpp`. Links `core::base` and `core::platform_winsock` alone, and builds [without exceptions](#datagrams-without-exceptions) | natively; under WebAssembly the addresses alone |
| `core::net` | static | everything else below; links `core::net_datagram` | Linux, macOS, the BSDs, Windows; under single-threaded WebAssembly, the `IoBackend` contract, the host-driven backend, the event loop and its timers |
| `core::net_tls` | static | the TLS socket and its session, the trust stores and the platform chain verifiers, OpenSSH public keys and SSHSIG verification, the ssh-agent client. Links OpenSSL, and Security.framework and CoreFoundation on macOS or `crypt32` on Windows, all PRIVATE | with `CORE_CPP_WITH_TLS`, natively |

!!! note "Status"
    contour's `src/net` at `6777ff05`, merged with fastcached's async and networking layer
    (`src/FastCache/{Async,Net}` at `0708dd54`) by Phase B of the
    [implementation plan](https://github.com/contour-terminal/core-cpp/blob/master/docs/superpowers/plans/2026-09-18-core-cpp.md),
    and complete for v0.1.0: the merged error vocabulary (B2); `IoBackend`, which replaced
    `EventSource` -- a backend dispatches readiness to the callbacks a caller registers, instead of
    reporting tokens for the caller to route (B3); `EventLoop`, `PlatformLoop` and
    `testing::TestLoop` (B4); one timer mechanism (B5); one frame-free, stop-aware socket contract
    (B6); the completion port, the Windows default since B7b, with the sockets, listener and
    `ConnectEx` dial that issue operations on it (B7); the dial and resolution seam (B8); datagrams
    and the blocking transports (B9); the HTTP server over the merged sockets (B10); and one TLS
    layer (B11). The rules the merge carries, and the fastcached issue behind each, are in
    [Coroutines and lifetimes](../design/coroutines-and-lifetimes.md).

    Under Emscripten `core::net_types` builds, and so does the WebAssembly subset of `core::net`:
    `IoBackend`, `IHostScheduler`, `HostDrivenBackend`, the test doubles, the event loop and its
    timers. The sockets do not. A loop there has no thread to block and no descriptor to poll, so
    it is PUMPED by the host and neither `run()` nor `blockOn()` may be called on it; both assert.
    `tests/wasm/HostDrivenTimer_smoke.cpp` is that path run under node.

## What it has

| Header | What it has |
|---|---|
| `<core/net/NetError.hpp>` | `NetErrorCode` and its `toString()`, the predicate `isDeadlineExpiry()`, `NetError` (a category, the OS error number and a context string) and `makeNetError()` |
| `<core/net/IoResult.hpp>` | `IoResult`, `std::expected<std::size_t, NetError>`: what every byte transfer returns |
| `<core/net/EventLoop.hpp>` | `EventLoop`: the single-threaded driver that resumes coroutines on descriptor readiness and timers; `run()`, `runOnce()`, `runUntilIdle()`, `blockOn()`, `spawn()`, `post()`, `submit()`, `schedule()`, `cancelPending()` (the thread-safe members), `stop()`, `requestStop()`, `delay()`, `sleepUntil()`, `addTimer()`/`cancelTimer()` and `TimerId`, `waitReadable()`, `waitWritable()`, `notifyHandleClosing()`; `pollUntil()` |
| `<core/net/SleepUntil.hpp>` | `sleepUntil(EventLoop*, tp)`, the free form for a caller whose loop may be null — a null loop or a deadline already gone resolves inline, without suspending; and `nextWakeStep()`, the arithmetic of a bounded wait, which core-cpp itself no longer needs |
| `<core/net/InterruptibleSleep.hpp>` | `interruptibleSleepUntil()` and `WakeReason`: sleep to a deadline or until a stop token is stopped, whichever comes first. It parks ONCE and the stop callback wakes it; the wait does not poll |
| `<core/net/DeadlineTimer.hpp>` | `DeadlineTimer`: a deadline as an object, disarmed by `disarm()` or by destruction, for a timeout that has to tear an operation down rather than merely stop waiting for it. No coroutine frame, no allocation and no poll interval — an armed timer is what bounds the loop's next wait |
| `<core/net/IoBackend.hpp>` | `IoBackend`, the injected blocking wait the loop drives and the readiness dispatcher behind it: `ReadinessHandler` (a handle, an owner and the callbacks a backend invokes), `Interest`, `HandleKind`, `Readiness`, `selectReadinessCallback()`, `BackendKind`, `WaitResult`; and the factories `makeDefaultBackend()`, `makeBackend(BackendKind)` and `preferredBackendKind()`. Every backend's own header is private, so the factories are how a program gets one: poll(2) on POSIX, epoll on Linux, kqueue on macOS and the BSDs, and on Windows an I/O completion port, which `preferredBackendKind()` answers since Task B7b and which is Windows' only backend since 0.5.0: the `WSAEventSelect` + `WaitForMultipleObjects` one it replaced was removed ([core-cpp#6](https://github.com/contour-terminal/core-cpp/issues/6)). `completionPort()` answers non-null on a completion-based backend and `nullptr` on every other, which is how a socket factory knows whether to hand out a socket that issues overlapped operations or one that parks on readiness; `EventLoop::completionPort()` asks it for them. `HandleKind::Completion` is a park on an overlapped operation an owner issued, which is how a completion reaches the loop's turn |
| `<core/net/IHostScheduler.hpp>` | `IHostScheduler::callAfter()`, the one thing a host event loop has to lend core-cpp's, and `HostCallback` |
| `<core/net/HostDrivenBackend.hpp>` | `HostDrivenBackend`: the backend for a loop that is PUMPED rather than one that blocks. It has no readiness (`attach` and `setInterest` answer `Unsupported`), its `wait()` never blocks, `wake()` and `armWakeAt()` ask the host for a pump and coalesce, and `isHostDriven()` is true. Portable, and the browser is only one of its hosts |
| `<core/net/ISocket.hpp>`, `<core/net/IListener.hpp>` | the transport interfaces. `read`, `readWithFd`, `write`, `writeVectored`, `waitReadable`, `handshakeIfNeeded`, `cancelRead`, `shutdownWrite`, `setReceiveDeadline`, `tlsSession` (null but for a TLS socket, forwarded by every decorator), `localEndpoint`, `remoteEndpoint`, `option`/`setOption` (a `SocketOption`; `Unsupported` where a transport has none), `close`; `accept`, `boundPort`, `localEndpoint`, `option`/`setOption`, `close` and `closeToken` -- a listener's `close()` is the base class's, fires the token (as its destructor does) and runs the implementation's `doClose()`. Every operation is a frame-free, stop-aware awaitable, not a `Task` |
| `<core/net/IoAwaitable.hpp>` | `ResultAwaitable<R>` and its byte-count alias `IoAwaitable`: what a socket operation resolves through, and why it allocates nothing. `core::async::asTask` is the escape hatch for a caller that must store one |
| `<core/net/SocketContract.hpp>` | `core::net::contract` — the socket contract's tripwires: `claimReadSlot` and `claimWriteSlot`, which end the process in every build, and the Debug assertions `requireReadBuffer` and `assertTeardownIsSerialisedWithDispatch`; public so a transport outside this library gets them too |
| `<core/net/Sockets.hpp>` | `listen()`, `connect()`, `listenUnix()`, `connectUnix()`, `adoptFd()`, `appendReadChunk()` |
| `<core/net/ListenBacklog.hpp>` | `ListenBacklogDialect`, `ListenBacklogSpellings` (one row per dialect) and the pure `listenArgumentForDepth()`: how a depth is spelled for each platform's `::listen`. `ListenOptions::queueDepth` and `listenArgumentOf()` in `<core/net/Sockets.hpp>` use them. See [Listen backlog](#listen-backlog) |
| `<core/net/SocketAddress.hpp>` | `ResolvedEndpoint`, the platform's own socket address bytes; `IAddressResolver` with `resolve()` (a failure in words) and `resolveClassified()` (a `NetError`; its default classifies every failure as `AddressError`), `SystemAddressResolver` (`getaddrinfo`, classified through `resolverErrorTable()`: a name that does not exist is `NameNotFound`, a resolver that cannot answer now `ResolverTemporaryFailure`), `defaultAddressResolver()`, `formatPeerAddress()` |
| `<core/net/IAsyncAddressResolver.hpp>` | `IAsyncAddressResolver` (a coroutine `resolve(host, port, loop)` answering a `ResolveResult`) and `InlineAddressResolver`, which calls the blocking resolver inline and never suspends |
| `<core/net/ThreadedAddressResolver.hpp>` | `ThreadedAddressResolver`, which resolves on a pool of its own (`ThreadedResolverOptions`), and `defaultAsyncResolver()` |
| `<core/net/ExecutorAddressResolver.hpp>` | `ExecutorAddressResolver(blocking, inner, ExecutorResolverOptions)`, which owns no thread: every lookup runs on the injected executor, a literal never reaches it, a lookup past `maxInFlight` is `ResourceExhausted` at once, a stop hands the waiter back (`OperationCancelled`) and leaves the lookup its slot until the blocking call returns, and a lookup the executor drops unrun answers `Cancelled`. A stopped `ThreadPoolExecutor` runs what is submitted inline, so stop resolving before stopping its pool |
| `<core/net/IpSocketAddress.hpp>` | `IpSocketAddress` (an `Ipv4Address` or `Ipv6Address`, the port, and IPv6's flow label and scope, all in host order), `AddressFamily`, and the only code that knows the layouts: `toEndpoint()` and `toIpSocketAddress()` (`Unsupported` for any other family) |
| `<core/net/AsyncBufferedReader.hpp>` | `readLine()`, `readUntil()`, `readExactly()` over an `ISocket`, each buffered byte scanned once |
| `<core/net/WriteQueue.hpp>` | the single writer per connection: whole frames in order, bounded by bytes, with superseding by tag |
| `<core/net/SplitSocket.hpp>` | one duplex `ISocket` from two simplex halves |
| `<core/net/WithTimeout.hpp>` | `withTimeout()`: a task raced against a timer on the loop's clock |
| `<core/net/HttpServer.hpp>` | a minimal HTTP/1.1 server: `serve()`, `readRequest()`, `writeResponse()`; `Content-Length` bodies only, every response closes, and a refusal closes lingering (`HttpLimits::linger`). A failed accept is answered by `AcceptErrorPolicy` and reported through `AcceptLoopReporting` |
| `<core/net/AcceptLoop.hpp>` | `acceptLoop()`: the accept loop `serve()` and `core::http::serveHttp()` share -- every failed accept answered by `AcceptErrorPolicy` and reported through `AcceptLoopReporting`, each connection's flow awaited or spawned (`ConnectionFlow`) |
| `<core/net/AcceptPolicy.hpp>` | `AcceptErrorPolicy`, `AcceptErrorTable`, `acceptDispositionOf()`, `describeAcceptFailure()`, `describeAcceptLoopEnded()`: what an accept loop does about a failed accept (see [Accept loops](#accept-loops)) |
| `<core/net/AcceptLoopHealth.hpp>` | `AcceptLoopHealth`: the accept loops of a process that gave up while they were meant to be serving, for a liveness probe |
| `<core/net/LingeringClose.hpp>` | `closeLingering()`: half-close, drain the peer within `LingerBounds` (time, bytes, reads), then close, so a reply written over a request left unread is not destroyed by the reset a bare close sends |
| `<core/net/IDatagramSocket.hpp>`, `<core/net/UdpSocket.hpp>` | `IDatagramSocket` (`send`, a bounded `receive`, `close`, `boundAddress`), `DatagramAddress`, `ReceivedDatagram`, `DatagramWait`; `openUdpSocket()` with `BroadcastMode` and `PortSharing`, answering WHY a bind failed. Blocking, on a thread of its own: a datagram socket is not an `ISocket` |
| `<core/net/IEndpointDatagramSocket.hpp>` | `IEndpointDatagramSocket` (`send` to a `ResolvedEndpoint`, `receive` into the caller's buffer with a timeout that may be zero, `localEndpoint`, `close`), `DatagramArrival`; `openEndpointUdpSocket()` in `UdpSocket.hpp`. For a program with a loop of its own that sends and receives many datagrams a second: neither call looks a name up or allocates, `send` never waits, and every failure is a `NetError` |
| `<core/net/IAsyncDatagramSocket.hpp>` | `IAsyncDatagramSocket` (`bind`, `connect` with a remote or `std::nullopt`, coroutine `receive(maxBytes)` and `send(payload, to)`, and `tryReceive(buffer)` and `trySend(payload, to)`, which neither suspend nor allocate, `localEndpoint`, `remoteEndpoint`, `option`/`setOption` for the buffer sizes and the hop limit, `close`), `AsyncDatagram`; `openAsyncDatagramSocket(loop, family)`. A UDP socket on an `EventLoop`: readiness on POSIX, the completion port on Windows. A datagram longer than `maxBytes` is `MessageTooLarge` and dropped, never cut short; a state that forbids a call answers `BadHandle` with systemCode 0 |
| `<core/net/ITcpSocket.hpp>`, `<core/net/SocketOption.hpp>` | `ITcpSocket` (`bind`, then `connect` or `listen`; `localEndpoint`, `option`/`setOption`) and `openTcpSocket(loop, family)`; `SocketOption`, `OptionScale`, `SocketOptionRow` and `socketOptionTable()`, the per-platform option rows every socket reads and writes through |
| `<core/net/StandardStreams.hpp>` | `IInputStream` (coroutine `read(maxBytes)` answering a `StreamRead` with `InputEnd`), `IOutputStream` (coroutine `write(bytes)`), `StandardStreamHandles`, `processStandardHandles()`, `StreamKind` and `classifyStreamHandle()`, and `openStandardStreams(loop, blocking, handles, maxReadChunk)`. A POSIX pipe, socket or terminal input waits on the loop and reads only once a zero-timeout `poll` confirms it; a regular file, `/dev/null`, every Windows handle, and an input whose registration the backend refuses read on the blocking executor, where a stop ends the wait and the bytes the worker read are the next read's. Output always goes through the executor, in order. No descriptor's `O_NONBLOCK` is touched: it is shared with the parent. One read and one write in flight; a second answers `BadHandle` with systemCode 0 |
| `<core/net/SharedPortDatagram.hpp>` | `answerFromOwnAddress()` and `openSharedPortUdpSocket()`: hear the segment on a shared port, send and be answered from an address only this node holds |
| `<core/net/BlockingSocket.hpp>`, `<core/net/BlockingConnector.hpp>` | the transports for threads that may block: `BlockingSocket`, whose every awaitable is already settled, and `BlockingConnector`, an `IConnector` that dials on the calling thread within its budget and arms `BlockingConnectorOptions::ioTimeout` before handing the socket over. Driven by `core::async::syncRun`; never on a loop thread |
| `<core/net/TcpClient.hpp>` | the one TCP client: `connectTcp()`, `sendAll()`, `receiveExactly()` |
| `<core/net/HealthProbe.hpp>` | `probeHttpStatus()`, which returns the status an HTTP endpoint answered, and `httpHealthProbe()`, which is whether it was 200 |
| `<core/net/testing/InMemorySocket.hpp>` | the deterministic fake: `InMemoryPipe`, `InMemorySocket`, `InMemorySocketPair`, `InMemoryListener` -- no descriptor, no loop, completed inline, and pinned to a real socket in every closed state by `SocketClosedStates_test.cpp`. Not `testing/InMemoryTransport.hpp`, whose `makeSocketPair()` is a pair of REAL sockets |
| `<core/net/testing/InMemoryDatagram.hpp>`, `<core/net/testing/DatagramPayload.hpp>` | `DatagramBus`, a network segment in one process with scripted loss, and the text-to-payload helpers |
| `<core/net/testing/InMemoryAsyncDatagram.hpp>` | `InMemoryAsyncDatagramNetwork`: `IAsyncDatagramSocket`s that exchange datagrams in memory, behind the real socket's state machine, so every refusal is the real one's. Options are `Unsupported`; loss is a full inbox, a datagram to nobody, or one a connected receiver does not accept |
| `<core/net/testing/FailingListener.hpp>` | `FailingListener`, an `IListener` decorator whose first accepts answer scripted `NetError`s and then accept from the listener it decorates, owned or not; `repeatedFailures()` |
| `<core/net/testing/ScriptedAddressResolver.hpp>` | `ScriptedAddressResolver`, an `IAddressResolver` that answers scripted names, fails in words (`failWith`) or with a classified error (`failWithCode`), and holds lookups between `hold()` and `release()`; it owns no thread |
| `<core/net/testing/StrictTlsPeer.hpp>` (`core::net_tls`) | `StrictTlsPeer` (`client()`, `server()`), one TLS endpoint over the far end of a socket pair, pumped by hand, with `StrictTlsPeerOptions` (the highest version, ALPN, an alert to refuse or warn with) and what it saw (`receivedServerName()`, `negotiatedProtocol()`); `certificateMatchesHost()`, `certificateMatchesIp()`, `expiredCopyOf()` |
| `<core/net/testing/SocketDecorator.hpp>`, `<core/net/testing/ParkingReadableSocket.hpp>` | `SocketDecorator`, which forwards every verb so a double overrides only the one it stages; `ParkingReadableSocket` and `ParkingWritableSocket`, which park until the test decides and count how each parked operation ended |
| `<core/net/TerminationRequests.hpp>` | `ITerminationRequests::waitForRequest()`, a coroutine answering the next `TerminationRequest` (`Interrupt`, `Terminate`, `ConsoleClose`) the process received, and `makeTerminationRequests(loop)`, which answers `TerminationSetupError::AlreadyHandled` while anything else holds SIGINT or SIGTERM (a second one, or a `platform::SignalHandler` holding SIGINT, both through `platform::SignalClaim`). POSIX: a `sigaction` handler (`SA_RESTART`) writes one byte per request into a self-pipe the loop watches, so a signal delivered to any thread, one created before the factory included, is received; a `signalfd` would miss one sent to a thread that does not block it. Windows: `SetConsoleCtrlHandler` -- Ctrl-C and Ctrl-Break are `Interrupt`; close, log-off and shutdown are `ConsoleClose`, whose handler holds the process until `acknowledge()` or destruction, for at most `ConsoleCloseGrace`, after which the system ends it -- and a `platform::Wakeup` the loop waits on. Requests made while nothing waits are kept, oldest first; destruction, on the loop's thread, restores the previous dispositions and ends a parked wait with `OperationCancelled`. A forked child inherits the POSIX handler and pipe until it `exec`s |
| `<core/net/Diagnostics.hpp>` | `setDiagnosticSink()`: where a failure nobody can be handed goes (a wait that fails mid-sweep); discarded by default |
| `<core/net/ITlsContext.hpp>` (`core::net`) | `ITlsContext`, the seam a TLS implementation plugs in behind -- `wrap()`, and `wrapClient(inner, executor, TlsPeer)`, which binds one client connection to the host it was dialled for and whose default refuses a name (`Unsupported`) rather than drop it -- and `wrapTls(socket, context, loop)`, which hands a socket back unchanged for a null context -- so an accept path compiles identically in a build without TLS |
| `<core/net/Tls.hpp>` (`core::net_tls`) | a TLS `ISocket` over any other, driven through memory BIOs on the same loop, with an eager `handshakeIfNeeded()`, a `waitReadable()` that tells `close_notify` from data and a `shutdownWrite()` that sends `close_notify` before the FIN; `makeTlsServerContext()` and `makeTlsServerContextFromFiles()` (a chain and its key), `makeSelfSignedServerContext(SelfSignedOptions)`, `makeTlsClientContext()` (a pinned CA and a host name, or trust on first use), `makeTlsClientContext(TrustSource, TlsClientOptions)` (a verifying client that fails closed: SNI and a host check for a DNS `TlsPeer`, an IP-SAN check and no SNI for an address literal; an empty name is refused, since the chain alone says nothing about who the peer is; no option disables it). `TrustSource` is `TrustAnchors`, which OpenSSL checks during the handshake, or an `IChainVerifier`, asked after the handshake and before any application byte moves, once the leaf's name has passed the same RFC 9525 check, the socket staying unestablished (and its `ITlsSession` answering as unfinished) until it answers, `trustAnchorsFromPem()`, `generateSelfSignedCertificate(SelfSignedOptions)`, `certificateFingerprint()`, `constantTimeEquals()`; `TlsOptions` (a minimum protocol version, and the ALPN names a server selects from or a client offers), `TlsClientOptions`, `tlsSessionOf()`, which is `ISocket::tlsSession()`, and `sshStyleFingerprint()`, a SHA-256 as `SHA256:<unpadded base64>` |
| `<core/net/TrustStore.hpp>` (`core::net_tls`) | where a verifying client's trust comes from, failing closed: `ITrustStore::load()`, `makePemTrustStore()`, `makeFileTrustStore(files, environment, home, blocking)` (`SSL_CERT_FILE`, then `SSL_CERT_DIR` as one hashed directory, then the first existing `trustBundleLocations()` row -- the Linux bundles, `/etc/ssl/cert.pem`, the hashed `/etc/ssl/certs`, and FreeBSD's `/usr/local/share/certs/ca-root-nss.crt` last, as FreeBSD's OpenSSL orders them; a named but missing file, an empty store, an unreadable file, a malformed bundle, a bundle over `MaxTrustBundleBytes` or a directory over `MaxTrustDirectoryBytes` (16 MiB each) is an error; files read through `async::offload`), `TrustBundleLocation`/`TrustBundleKind`, and `makeSystemTlsClientContext()`: the platform verifier on macOS (`SecTrustEvaluateWithError`) and Windows (`CertGetCertificateChain` + `CERT_CHAIN_POLICY_SSL`), the file store elsewhere, chosen by one CMake-selected `SystemTrust.cpp`. An incomplete chain is refused on every system: no verifier fetches a missing intermediate from the AIA URL a server's certificate names (OpenSSL never does; Windows builds chains with `CERT_CHAIN_DISABLE_AIA`, macOS evaluates with `SecTrustSetNetworkFetchAllowed(false)`), so a server must send its intermediates. Both platform verifiers check an IP-literal peer against the leaf's iPAddress subjectAltNames, as OpenSSL does (`DarwinChainVerifier_test.cpp`, `WindowsChainVerifier_test.cpp`) |
| `<core/net/ITlsSession.hpp>` (`core::net`) | `ITlsSession`: what a finished handshake answers -- `channelBinding()` (RFC 9266, TLS 1.3 only), `peerCertificateDigest()` (the raw SHA-256, empty without a peer certificate) `negotiatedVersion()` (empty before the handshake), `negotiatedProtocol()` (ALPN) and `failure()`, the first TLS failure as a `TlsFailure` (`Certificate`, `AlertReceived` with the alert byte, or `Protocol`) -- and `TlsVersion` |
| `<core/net/SshKeys.hpp>` (`core::net_tls`) | OpenSSH public keys and SSHSIG verification: `SshPublicKey`, `parseSshPublicKey()`, `parseSshPublicKeyBlob()`, `parseAuthorizedKeysLine()`, `sshFingerprintOf()`, `verifySshSignature()`, `sshsigSignedData()`, `assembleSshsig()`; `ssh-ed25519`, `ecdsa-sha2-nistp256` and their `sk-` forms |
| `<core/net/SshAgent.hpp>` (`core::net_tls`) | the ssh-agent client: `ISshAgent` (`identities()`, `sign()`), `makeSshAgent()` and its `SshAgentError`; one connection per request |
| `<core/net/SshAgentEndpoint.hpp>` | `defaultSshAgentEndpoint()`: `SSH_AUTH_SOCK` on POSIX, the OpenSSH named pipe on Windows. In `core::net`, so every build has it |
| `<core/net/testing/SoftwareSecurityKey.hpp>` (`core::net_tls`) | `SoftwareSecurityKey`, a FIDO authenticator in software that signs as PROTOCOL.u2f says, for testing `sk-` key verification without a device |

## The error vocabulary

`NetErrorCode` is the union of the two vocabularies this module was merged from, contour's
`net::NetErrorCode` and fastcached's `FastCache::NetErrorCode`, so a caller of either lineage still
has a code for every failure it used to distinguish. `toString(NetErrorCode)` is a `constexpr`
switch with no `default`, which is what makes a compiler name it when a code is added.

| Code | `toString()` | What it says |
|---|---|---|
| `Ok` | `ok` | No failure. It is not stored in an error result; it is what a `NetErrorCode` variable holds before anything has failed |
| `Eof` | `end of stream` | The peer finished sending — it closed its write side, which is not the same as being gone |
| `Cancelled` | `cancelled` | The resource cancelled the operation (`close()`, `cancelRead()`, a closed listener). A cancel from the flow's own stop token throws `core::async::OperationCancelled` instead, but for an `IAsyncDatagramSocket`, which answers `Cancelled` for both |
| `Timeout` | `timed out` | A deadline elapsed. On Winsock this is also how an armed poll or `SO_RCVTIMEO` reports its expiry |
| `WouldBlock` | `would block` | The operation would block. On POSIX this is also how an armed poll or `SO_RCVTIMEO` reports its expiry |
| `BadHandle` | `bad handle` | The socket, descriptor or handle is closed or invalid |
| `ConnReset` | `connection reset` | The peer reset the connection mid-flight |
| `ConnRefused` | `connection refused` | The peer actively refused a connect |
| `AddressInUse` | `address in use` | A bind found the endpoint taken |
| `AddressNotAvail` | `address not available` | A bind found the address not available locally |
| `AddressError` | `address error` | Address resolution or parsing failed; for a lookup, a permanent resolver failure (`EAI_FAIL`) and any failure nothing classified further |
| `HostUnreach` | `host unreachable` | The network reports the destination as unreachable |
| `PermissionDenied` | `permission denied` | The OS refused the operation — a low-numbered port without privileges, a firewall's `EACCES` |
| `Unsupported` | `unsupported` | The operation is not supported on this platform or transport |
| `MessageTooLarge` | `message too large` | A framed unit (line, PDU, datagram) exceeded its configured bound |
| `SystemError` | `system error` | An OS error nothing classified further; read `NetError::systemCode`. It may be permanent |
| `ResourceExhausted` | `resource exhausted` | The process or the system ran out of descriptors, buffer space or memory (`EMFILE`, `ENFILE`, `ENOBUFS`, `ENOMEM`, `ENOSR`, `WSAEMFILE`, `WSAENOBUFS`, `WSA_NOT_ENOUGH_MEMORY`). Transient: the same call can succeed once something is released. After `SystemError`, so no earlier code was renumbered when it was added in 0.6.0 |
| `NameNotFound` | `name not found` | A name lookup answered that the name does not exist, or has no address (`EAI_NONAME`, `WSAHOST_NOT_FOUND`). Asking again gives the same answer |
| `ResolverTemporaryFailure` | `resolver temporarily unavailable` | The resolver could not answer now, a name server not reachable or not responding (`EAI_AGAIN`, `WSATRY_AGAIN`). Asking again later may succeed. A permanent resolver failure stays `AddressError` |
| `Last` | `unknown error` | Not a code: the number of codes above it, so a table or a test covers every one without restating the list. Never constructed, never returned |

A new code goes **above** `Last`, never below. One appended after it still satisfies the
`default`-less switch and still leaves `Last` looking like a count, while every check that walks
`[0, Last)` misses it; `NetError_test.cpp`'s "No code hides above Last" is what refuses that.

Every socket, the datagram and blocking transports and the dial classify a platform error through
ONE table per platform (`detail::classifySocketError`, `posix/SocketErrors.cpp` and
`windows/SocketErrors.cpp`), so a code a caller branches on -- `ConnRefused`, `HostUnreach`,
`AddressNotAvail`, `PermissionDenied`, `Timeout` -- means the same thing whichever transport
reported it. `EPIPE` is deliberately `SystemError`, not `ConnReset`: it is a write after this end's
own half-close, and a caller counts a reset apart from a goodbye.

`isDeadlineExpiry(code)` answers "did this operation run out of time", and it is `Timeout` **or**
`WouldBlock`, because a deadline armed with `SO_RCVTIMEO`/`SO_SNDTIMEO` or a poll timeout expires as
`EAGAIN` on POSIX and as `WSAETIMEDOUT` on Winsock. Both operands are load-bearing at every caller;
the header says what narrowing it to `Timeout` costs
([fastcached#824](https://github.com/LASTRADA-Software/fastcached/issues/824)).

`NetError::toString()` renders words, not an enumerator's position:
`connection reset (recv) [errno 104]`. The context and the `[errno …]` are each omitted when empty
or zero, so `makeNetError(NetErrorCode::Eof)` renders as `end of stream`.

The test doubles are public, in `testing/` and namespace `core::net::testing`, and compiled into
`core::net`: `ScriptedBackend` (readiness scripted against a `HandlerId`, and recorded timeouts,
with no descriptors), `NullBackend` (accepts registrations, reports nothing, never blocks),
`ManualHostScheduler` (a host that does nothing until a case tells it to, which is what makes
`HostDrivenBackend` testable on every platform rather than only in a browser),
`makeSocketPair()` (a connected pair over a socketpair, or a loopback TCP pair on Windows),
`BackendMatrix` (every `BackendKind` `makeBackend` can build, for tests that run one scenario on
each), and
`CoroTestSupport.hpp` (`sleepFor`, `allOf`, `anyOf`, `waitUntil`). contour's `testing/TempDir.hpp`
was not imported: [`core::testing::ScopedTempDir`](testing.md) does the same.

The module's own directory holds only platform-independent code. What one platform needs is
private, and CMake's per-platform source lists choose it: `posix/` (`poll(2)`, the listeners,
`PosixSocket`, the accept loop), `linux/` (epoll), `bsd/` (kqueue, for Apple and the BSDs) and
`windows/` (`IocpBackend` and its wait-completion-packet probe, `IocpSocket`, `IocpListener` and
the `ConnectEx` dial over it, which carry AF_UNIX too; the loopback pair). No file there guards
itself with an `#ifdef` of its platform. contour's `PollEventSource.cpp` was split along its
`#ifdef` into `posix/PollBackend.cpp` and a Windows half, the WFMO backend, which 0.5.0 removed
with its readiness sockets; `makeSocketPair()` is split into `testing/posix/` and
`testing/windows/`. A Windows socket factory refuses a loop whose backend lends no completion port
with `NetErrorCode::Unsupported`. A unix socket path is UTF-8 on every platform: Windows' AF_UNIX
reads `sun_path` as UTF-8, so `listenUnix()` makes the parent directory, and the listener probes,
reclaims and deletes its socket file, by that name through the wide API. A path that is not UTF-8
names no file there, and `listenUnix()` answers it with `NetErrorCode::AddressError` before it
makes anything.
`DefaultBackend.cpp` sits in each of those and in `emscripten/` (the browser's own host, over
`emscripten_async_call`), and the `CMakeLists.txt` names exactly one of the five, because that is
what "no `#ifdef` chooses a backend" means: the platform is asked once, where the source lists are. One exception remains: `BackendParity_test.cpp` keeps three POSIX-only cases (a
closed descriptor's registration, descriptor exhaustion, a muted registration whose peer hangs up)
under `#ifndef _WIN32`. `detail/` has the rest that is private: the ready batch every backend
dispatches through, the wakeup channel every blocking one is woken by, the timeout conversion, the
chunking arithmetic of the Windows wait, `PeerAddress.hpp` (which includes `<winsock2.h>`), and two
helpers.

## Listen backlog

**Ask for a depth, and the platform spells it.** `ListenOptions { .queueDepth = 4096 }` asks every
platform for an accept queue 4096 connections deep:

| Platform | `::listen` is given | What the kernel does with it |
|---|---|---|
| Linux | `4096` | lowers it to `net.core.somaxconn` (4096 by default since Linux 5.4) |
| macOS, FreeBSD | `4096` | lowers it to `kern.ipc.somaxconn` (128 by default on macOS) |
| Windows | `-4096`, which is `SOMAXCONN_HINT(4096)` | clamps the hint to [200, 65535] |

A plain backlog on Windows is not a depth Windows promises: fastcached measured a 300-connect
loopback burst overflowing a backlog of 128 (the slowest connect took 1,036 ms, its SYN
retransmitted) and still overflowing `SOMAXCONN`, where `SOMAXCONN_HINT(4096)` held 600 at once
under 25 ms ([core-cpp#74](https://github.com/contour-terminal/core-cpp/issues/74)). A depth is an
`int`, and is bounded before it is spelled: zero or less asks for the platform's lowest (1 on POSIX,
200 on Windows), and Windows' stops at 65535. The rows that do it are `ListenBacklogSpellings`,
which the tests hold on every host, Windows' included.

**Unset, `backlog` is passed as it is**, on every platform, as it always was: the default stays
128, `.backlog = 1` still asks for 1, and a caller that spelled the hint by hand (`-4096` on
Windows) keeps exactly the argument it had -- which `.queueDepth = 4096` now gives it without the
platform check. When `queueDepth` is set, `backlog` is ignored. `listenArgumentOf(options, dialect)`
is the argument a listener passes, so a test that checks what a configuration asks for should assert
on it, not on `.backlog`, which a set `queueDepth` makes meaningless.

`ITcpSocket::listen(depth)` takes a depth and spells it the same way, so on Windows it asks with
`SOMAXCONN_HINT` and gets at least 200. `listenUnix()` passes its backlog as it is: `SOMAXCONN_HINT`
is documented for Winsock's TCP provider, and nothing says Windows' AF_UNIX provider reads a negative
backlog as a hint rather than refusing it.

## Accept loops

**A failed accept is almost never a failed listener**, and a loop that ends on one leaves its port
open, accepting handshakes into a backlog nobody drains. `AcceptErrorPolicy`
(`<core/net/AcceptPolicy.hpp>`) is the one answer to *what does a loop do about this failed accept*,
from a table with a row for every `NetErrorCode` (`AcceptErrorTable`, in enumerator order, so a new
code fails the build until its row is decided):

| Disposition | Codes | What the loop does |
|---|---|---|
| `Closed` | `Cancelled` | ends, quietly (`AcceptAction::Stop`): the owner closed the listener |
| `Dead` | `BadHandle` | ends, and says so (`AcceptAction::GiveUp`): accepting again would fail the same way forever |
| `PollTick` | `Timeout`, `WouldBlock` | accepts again and says nothing, yielding for `FirstBackoff` after `FailuresBeforeYield` in a row |
| `PeerFailed` | `Eof`, `ConnReset`, `ConnRefused`, `HostUnreach`, `PermissionDenied`, `Unsupported`, `MessageTooLarge` | accepts again with a rate-limited warning, yielding the same way |
| `Exhausted` | `ResourceExhausted` | backs off, 10 ms doubling to 1 s, and accepts again, for as long as it lasts |
| `Unclassified` | `SystemError`, and the codes an accept never answers | backs off the same way for as long as it lasts, and after `UnclassifiedBeforeDegraded` in a row with no accept and no failed connection between them reports the loop **degraded**, once; the next accept or failed connection reports it **recovered** |

Only the first two end a loop. An unclassified error is never one of them, because what nobody
classified may well pass, and ending the loop on it would make a transient condition permanent.

The policy is pure: the loop hands it the code and the instant and does the waiting, the reporting
and the accepting itself. `serve()` is such a loop:

- its backoff races `IListener::closeToken()`, so a close ends it at once rather than when the
  backoff runs out, and it asks the token before every accept, so it never calls into a listener its
  owner has destroyed;
- a listener it finds dead it closes, so the port refuses rather than queues, and then reports;
- a loop that stops -- closed or cancelled -- while degraded reports `Stopped`, which clears it;
- `AcceptLoopReporting::onEvent` receives every report, and when it is empty each report's line goes
  to `reportDiagnostic()`, so a degraded or dead loop is never silent by default.

`AcceptLoopHealth` (`<core/net/AcceptLoopHealth.hpp>`) records which loops are degraded or gave up,
for a liveness probe to answer from (`record` takes `serve`'s reports whole; `Recovered` and
`Stopped` clear a degraded entry).

A refused registration of the listening descriptor reaches the loop as the refusal's own code: on
POSIX the registration is made again at every accept, so a refusal for want of kernel memory or
descriptors is `ResourceExhausted` and backed off on, never a dead listener -- and never a close:
one that classifies as `Cancelled` is `SystemError`.
`testing::FailingListener` (`<core/net/testing/FailingListener.hpp>`) scripts the failed accepts a
consumer's own loop is tested against.

## Invariants

From contour's `src/net/README.md` at `6777ff05`, as far as they hold here:

- **Backends dispatch, the loop resumes.** A backend's `wait()` invokes the callbacks on the
  `ReadinessHandler`s it holds, and those callbacks only ENQUEUE; every coroutine is resumed by
  the loop, on the loop's thread, after the wait has returned. Resuming from inside a backend's
  walk over its own ready list lets the resumed frame free the object whose entry the walk has not
  reached yet, so `EventLoop::drainReadyQueue()` asserts that no dispatch is in flight.
- **At most one callback per registration per wait,** for the same reason, and a registration
  detached during a dispatch is withdrawn from the batch rather than called later in it. Level
  triggering reports whatever was skipped on the next wait.
- **`IoBackend` is the extension point.** A new backend implements the wait and the dispatch; the
  loop keeps the timers and the ready queue. Every backend behaves the same, and
  `BackendParity_test.cpp` runs one scenario on each to keep it so.
- **A registration that fails fails the awaitable; it never parks.** `waitReadable()` on a
  descriptor the backend refused answers the refusal (`std::expected<void, NetError>`) rather than suspending on an
  interest nothing can resume. `setInterest()` is what reports a kernel's refusal — `attach()`
  only says that the handler and the backend are usable together, because kqueue has no
  "register with no filters" operation and so cannot answer more than that.
- **Readiness is level-triggered.** The sockets and the accept loop assume a descriptor that
  stays ready is reported again.
- **A socket registers once, not once per operation.** `PosixSocket` parks with
  `RegistrationLifetime::UntilClosed`: the loop registers its descriptor the first time it is parked
  on and keeps that registration until `close()` announces the close, so a parked read changes the
  kernel's registration only when it is not already armed for reading -- which, for a connection
  that reads again after every reply, is never. `PerPark`, the default, registers and removes the
  handle with each park, for a caller that cannot promise to announce its close.
- **Time is the injected `core::platform::IClock`,** which the loop refreshes before it computes
  a wait's timeout and after the wait returns, so a `CachedClock` serves each turn the instant its
  wait ended at. (contour's loop did not refresh; its clock had no `refresh()`.)
- **A descriptor is announced before it closes** (`EventLoop::notifyHandleClosing()`), because
  epoll and kqueue cannot report a closed one. A socket's `close()` resumes a flow parked on it on
  its normal path; its destructor resumes it with `OperationCancelled`, so the flow never reads the
  dead socket.
- **Errors are `std::expected`.** That includes a backend or a loop the system has no descriptors for
  (`makeDefaultBackend()`, `PlatformLoop::create()`). The one exception is
  `core::async::OperationCancelled`, for a cancelled flow; a datagram socket does not throw that either
  and answers a stop as `NetErrorCode::Cancelled`. The wakeup channel belongs to the backend, because
  `IoBackend::wake()` is the one member of the interface another thread may call, and it is what
  `EventLoop::post()` uses to break a wait in flight.
- **No OpenSSL type crosses a header**, and `core-cpp.openssl-seam` refuses one that does -- a
  forward-declared struct tag included -- as well as an OpenSSL include outside `Tls.cpp`,
  `SshKeys.cpp` and the two test doubles (the strict TLS peer and the software security key). `core::net_tls` links OpenSSL PRIVATE.
- **A TLS connection closes in the order a strict peer requires.** `shutdownWrite()` writes and
  flushes `close_notify`, then half-closes the transport; a FIN with no alert before it is what a
  truncation looks like, and OpenSSL 3 reading from a socket reports it as an error. `close()` is
  synchronous and sends no alert, so a caller that wants an orderly end awaits `shutdownWrite()`
  first. It reads the same way: a transport EOF before `close_notify` is
  `NetErrorCode::ConnReset` ("peer closed without close_notify"), never the zero-byte read that
  would pass a truncated stream off as a complete one.
- **A loop that does not own its thread is pumped, not blocked.** `HostDrivenBackend` has no wait:
  it asks its `IHostScheduler` for a pump and returns, and the host is what waits. Several
  requests before the host gets a turn become ONE pump, or a burst of `post()`s would queue a
  browser timer each; a request EARLIER than the one already out is scheduled beside it, because a
  host's timer cannot be retracted and a spurious pump costs an empty turn where a missed one is a
  hang. For the same reason a pump can arrive after its loop and its backend are destroyed, so what
  the host is handed is a ticket that outlives the backend, not the backend's address: a late pump
  finds the backend gone, runs nothing and frees its ticket. A host must therefore deliver every
  request it accepts exactly once.

## Limits

**Give network-bound blocking work an executor of its own.** A resolver's lookup and a platform chain
verifier's evaluation block a thread for as long as a name server or the trust evaluation takes, and
a stop ends only the wait for them, never the call. On a blocking executor shared with the file
system, a slow DNS server or a stalled evaluation holds threads file reads queue behind. Hand
`ExecutorAddressResolver` and the verifiers a dedicated, bounded `ThreadPoolExecutor`; their in-flight
caps (`ExecutorResolverOptions::maxInFlight`, `TlsClientOptions::maxVerificationsInFlight`) bound what
can queue there.

These are contour's, carried as they are:

- `connect()`, `connectUnix()` and `readUntil()` are coroutines that take a `std::string_view`.
  A `Task` starts when it is awaited, so the string must live until then: awaiting the call in
  the same expression is safe, storing the task and awaiting it after the string is gone is not.
  Phase B's dialler takes a `std::string`.
- `IoBackend::wait()` takes a `SteadyDuration`, but every backend's native wait but kqueue's
  takes milliseconds, so a timer still fires no more precisely than that. A positive duration
  under a millisecond rounds UP to one rather than truncating to zero, which would turn the wait
  into a poll and spin the loop.

## A datagram server on a loop

One flow receives for all peers, and each peer's flow waits on a queue of its own:

```cpp
core::async::Task<void> receiveFlow(core::net::IAsyncDatagramSocket* socket, Peers* peers)
{
    auto buffer = std::array<std::byte, 1500> {};
    while (auto const first = co_await socket->receive(buffer.size()))
    {
        peers->deliver(first->payload, first->from);
        while (auto const next = socket->tryReceive(buffer)) // what else has arrived, with no task each
            peers->deliver(std::span { buffer }.first(next->size), next->from);
    }
    // Cancelled: the flow was stopped or the socket closed. A server that must survive anything else
    // looks at the code, and goes on after MessageTooLarge.
}
```

- **Any flow may send with `trySend()`**, also while the receive is parked and while another flow's
  `send()` is. `send()` itself is one at a time.
- **An even beat is `sleepUntil()` with absolute times:** `next += period; co_await loop->sleepUntil(next);`.
  `delay(period)` would add each turn's own work to the period.
- **A stop** makes `receive()` answer `NetErrorCode::Cancelled`, at once in every further call, while
  `sleepUntil()` and `AsyncQueue::pop()` unwind the flow with `OperationCancelled`. A loop that goes on
  after every error would spin on it.

## Datagrams without exceptions

`core::net_datagram` is for a program that is compiled with `-fno-exceptions`, as the modules of some
engines are. Nothing in its link closure throws, catches or asks for RTTI: `core::net_types`,
`core::base` and `core::platform_winsock` (Winsock's start-up; empty elsewhere).

```cpp
auto const local = core::net::IpSocketAddress { .address = core::net::Ipv4Address {}, .port = 7777 };
auto const socket = core::net::openEndpointUdpSocket(toEndpoint(local)); // std::expected, as everything here
auto buffer = std::array<std::byte, 1500> {};
// Once per frame: everything that has arrived, and then on with the frame.
while (auto const arrival = (*socket)->receive(buffer, 0ms))
    handle(std::span { buffer }.first(arrival->size), arrival->from); // answer with (*socket)->send(bytes, from)
```

- **What a receive answers.** `WouldBlock` when nothing was there and the timeout was zero, `Timeout` when
  nothing came in time, `Cancelled` when `close()` was called meanwhile, `BadHandle` after it, and
  `MessageTooLarge` for a datagram longer than the buffer, which is dropped whole.
- **Resolve a name once.** `IAddressResolver::resolveClassified()` gives the endpoints; it blocks, so not on
  a thread that has a frame to finish. The endpoints say TCP as their protocol, which the socket ignores.
- **`IDatagramSocket` is in the same library.** It takes a host as text, looks it up on every send, and
  waits at least a millisecond in `receive`: made for a few datagrams a minute.
- **The coroutine side is not in it.** `core::async::Task` rethrows what its body threw and
  `EventLoop` unwinds a stopped flow with `OperationCancelled`, so `core::net` needs exceptions.

`tests/consumer-net-datagram` is that consumer. It builds the closure with `-fno-exceptions -fno-rtti
-Werror`, holds it to the four targets above, and CI's `consumer-smoke (net-datagram)` runs it with clang
and GCC.

## Tests

| Test | Binary | Labels | What |
|---|---|---|---|
| `core-cpp.net_types` | `core-cpp-net_types-test` | `core-cpp`, `net` | `NetError_test.cpp`; runs under Emscripten too |
| `core-cpp.net_datagram` | `core-cpp-net_datagram-test` | `core-cpp`, `net`, `loopback` | the datagram sockets, the addresses and the error tables, linked without `core::net` |
| `core-cpp.net_datagram_alloc` | `core-cpp-net_datagram_alloc-test` | `core-cpp`, `net`, `loopback` | a send and a receive through endpoints allocate nothing; not under a sanitizer |
| `core-cpp.net_backend` | `core-cpp-net_backend-test` | `core-cpp`, `net` | the backend contract that needs no kernel (`selectReadinessCallback`, the ready batch, the timeout conversion) and the host-driven backend over `ManualHostScheduler`; runs under Emscripten too |
| `core-cpp.net` | `core-cpp-net-test` | `core-cpp`, `net`, `loopback` | the event loop, the backends' parity, sockets, AF_UNIX and descriptor passing (POSIX), the buffered reader, the write queue, the HTTP server |
| `core-cpp.net_tls` | `core-cpp-net_tls-test` | `core-cpp`, `net`, `loopback` | `Tls_test.cpp`, `TlsContext_test.cpp` and `TlsSocket_test.cpp`, with `CORE_CPP_WITH_TLS`; the last two hold the TLS socket against `testing::StrictTlsPeer`, OpenSSL driven by hand, which reads a FIN with no `close_notify` as the truncation it is |
| `core-cpp.openssl-seam`, `core-cpp.openssl-seam-selftest` | (a `cmake -P` scan) | `core-cpp`, `hygiene`, `tree-level` | no OpenSSL type in any header and no OpenSSL include outside the permitted units, in every build whether or not TLS is on |

Nearly every case of the last two moves bytes over a socket, a socketpair or, on Windows, the
loopback TCP pair behind `SystemPipe` and `makeSocketPair()`, hence `loopback` on the binaries.
`core-cpp.net_tls` runs wherever `CORE_CPP_WITH_TLS` is on: every Linux, macOS and BSD preset
(and so CI's Linux, macOS and sanitizer jobs and the nightly FreeBSD build) and `cl-release-tls`
on Windows.

See [Threading](../design/threading.md) and
[Coroutines and lifetimes](../design/coroutines-and-lifetimes.md). The rules that govern this
module are in
[`.agent/rules/async-and-net.md`](https://github.com/contour-terminal/core-cpp/blob/master/.agent/rules/async-and-net.md).

Depends on [async](async.md) and [platform](platform.md), and links `Threads::Threads` PUBLIC,
because its headers use `std::mutex`. `core::net_tls` also links OpenSSL, from the system, as a
private dependency.
