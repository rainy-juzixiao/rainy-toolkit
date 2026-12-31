#!/usr/bin/env bash
# Record the inputs Ninja used without dumping unrelated commands or flags.
set -euo pipefail
"$RAINY_CI_PKGCONF" --modversion libngtcp2 libngtcp2_crypto_ossl
"$RAINY_CI_PKGCONF" --variable=pcfiledir libngtcp2
ninja -C "$1" -t deps | awk '
    /^[^[:space:]]/ { source = /http3\/connection\.cxx\.o:/ }
    source && /\/ngtcp2\/.*\.h$/ { print "connection.cxx header:", $0; found=1 }
    END { if (!found) print "::warning::No ngtcp2 headers found for connection.cxx" }
'
ninja -C "$1" -t commands | awk '
    /ngtcp2/ {
        for (i=1; i<=NF; i++)
            if ($i ~ /(\/libngtcp2[^/ ]*\.(dylib|a)|-lngtcp2)/) print "link input:", $i;
    }
' | sort -u
