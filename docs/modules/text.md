# text

IDNA domain names to ASCII under named profiles. Namespace `core::text`, directory `src/core/text/`,
target `core::text`. It depends on [base](base.md) and on [libunicode](https://github.com/contour-terminal/libunicode)
(not on `core::tui`), and is built with `CORE_CPP_WITH_TEXT` (on when core-cpp is the top-level project,
off for a consumer until it asks), natively only.

| Header | What it has |
|---|---|
| `<core/text/DomainName.hpp>` | `toAsciiDomainName()` (UTS #46 ToASCII), `DomainNameOptions`, the named `DomainNameProfiles` and `domainNameProfile()`, `DomainNameError` |

## Where the Unicode comes from

core-cpp carries no Unicode data and no Unicode algorithm of its own. UTS #46 is libunicode's
(`libunicode/idna.h`): the IDNA mapping table, NFC, Punycode (RFC 3492), the validity criteria, CheckBidi
(RFC 5893) and CheckJoiners (RFC 5892, appendix A), Nontransitional Processing only. libunicode generates
its tables at configure time from the Unicode Character Database and `IdnaMappingTable.txt` it downloads
from www.unicode.org, and its own suite runs every row of `IdnaTestV2.txt`.

## The profiles

`toAsciiDomainName(utf8Name, options)` runs libunicode's ToASCII with the UTS #46 flags of `options`,
then the two checks core-cpp adds beside it: the URL Standard's forbidden domain code points, and the DNS
length with the root label of a trailing dot accepted or refused. The flags are a row of options, never
hard-wired, and three rows have names (`DomainNameProfiles`):

| Profile | Flags | For |
|---|---|---|
| `whatwg` | CheckBidi, CheckJoiners; the forbidden domain code points refused | the URL Standard's domain to ASCII with beStrict false, as the `url` crate (and so wasmtime) does |
| `wasi` | `whatwg`, plus the DNS length: at most 253 bytes without a trailing dot, labels 1 to 63 | WASI name lookup: `_dmarc.x` and `r3---sn-abc.googlevideo.com` pass, as they do in wasmtime |
| `conformance` | every UTS #46 check: CheckHyphens, UseSTD3ASCIIRules, VerifyDnsLength with the root label of a trailing dot counted as an empty label | the flags `IdnaTestV2.txt` is written for; not for names a program resolves |

The forbidden domain code points are the C0 controls, space, `#`, `%`, `/`, `:`, `<`, `>`, `?`, `@`,
`[`, `\`, `]`, `^`, `|` and DEL, NUL included. UTS #46 without UseSTD3ASCIIRules lets them through
(U+0000 to U+002C are valid, and U+FF0F maps to `/`), so `whatwg` and `wasi` refuse them in the result
as `DomainNameError::ForbiddenCodePoint`, as the URL Standard does.

```cpp
auto const ascii = core::text::toAsciiDomainName("bücher.example", core::text::domainNameProfile("wasi"));
// ascii == "xn--bcher-kva.example"
```

The input is bounded: one longer than `DomainNameOptions::maxInputBytes` (4 096 by default) is refused
with `DomainNameError::TooLong` before anything is allocated, and libunicode caps each label, so
Punycode's quadratic cost stays bounded. The input must be UTF-8; an ill-formed sequence is
`DomainNameError::InvalidUtf8`. A name of which nothing is left after mapping (U+00AD or U+FE0F alone)
is `DomainNameError::Empty`, never an empty success.
