#!/usr/bin/env bash
# Standalone release-matched ingress experiment; no router or system config.
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
work="$(mktemp -d)"
trap 'sudo rm -rf -- "$work"' EXIT
prefix="$work/prefix"
mkdir -p "$prefix" "$work/config" "$work/delta" "$work/override" "$work/docroot"
git merge-base --is-ancestor 35c9543293e2bd028c979664d9f889d96fbff8b8 HEAD
test "$(git rev-parse 35c9543293e2bd028c979664d9f889d96fbff8b8^{tree})" = 58de7a95cef47fbdf462126e2bf5476fa66c1ee8
git rev-parse HEAD HEAD^{tree}
fetch_pin() {
    git init -q "$work/$1"
    git -C "$work/$1" fetch --no-tags --depth=1 "https://github.com/openwrt/$1.git" "$2"
    git -C "$work/$1" checkout --detach FETCH_HEAD
    test "$(git -C "$work/$1" rev-parse HEAD)" = "$2"
}
fetch_pin libubox 7dd127841e82eb1cfb61185da37dde7b9bd9ba6d
fetch_pin ubus 24864e7840b3a02a9ef76284a373f6b2f00b8a9b
fetch_pin uci 66127cd76c5d0bd46d5a90302cc6110f53a4e2f8
fetch_pin rpcd d99f703e4035d03fbcfbada3cb697db346c2b984
fetch_pin uhttpd 373145f72c884c36a2b16f7f47e74ffae06bd754
fetch_pin ustream-ssl 99f1c0db5a729f615bc5114b3b52fd8ac8083f34
curl --fail --silent --show-error --location --retry 2 https://s3.amazonaws.com/json-c_releases/releases/json-c-0.18-nodoc.tar.gz -o "$work/json-c.tar.gz"
echo "602cdefc1d2aab8318fc0814b7ce7d59e72514d4276ca3eff92f35f86cf1c160  $work/json-c.tar.gz" | sha256sum -c -
mkdir "$work/json-c"
tar xzf "$work/json-c.tar.gz" --strip-components=1 -C "$work/json-c"
build() {
    local n="$1"; shift
    cmake -S "$work/$n" -B "$work/$n-build" -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_INSTALL_RPATH="$prefix/lib" \
        -DCMAKE_C_FLAGS="-I$prefix/include" -DCMAKE_LIBRARY_PATH="$prefix/lib" "$@"
    cmake --build "$work/$n-build" -j2
    cmake --install "$work/$n-build"
}
build json-c -DDISABLE_EXTRA_LIBS=TRUE -DBUILD_TESTING=OFF
export LD_LIBRARY_PATH="$prefix/lib"
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
build libubox -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF -DABIVERSION=20260213
build ubus -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF -DABIVERSION=20251202
# Relocate only compile-time filesystem defaults in the disposable UCI
# header. No host /etc/config, /tmp/.uci or /var/run/uci access.
python3 - "$work" <<'PY'
import pathlib,sys
p=pathlib.Path(sys.argv[1])
h=p/"uci/uci.h"
s=h.read_text()
for a,b in [('/etc/config','config'),('/tmp/.uci','delta'),('/var/run/uci','override')]:
    old='"'+a+'"'
    assert s.count(old)==1
    s=s.replace(old,'"'+str(p/b)+'"')
h.write_text(s)
PY
git -C "$work/uci" diff -- uci.h
build uci -DBUILD_LUA=OFF -DABIVERSION=20250120
# This pinned uhttpd's client.c references TLS members even with TLS
# support disabled. Compile the normal TLS layout using the exact release
# header; the library is dynamically loaded only for a TLS listener.
# This experiment opens HTTP loopback only, never calls uh_tls_init.
install -m644 "$work/ustream-ssl/ustream-ssl.h" "$prefix/include/libubox/ustream-ssl.h"
build uhttpd -DTLS_SUPPORT=ON -DLUA_SUPPORT=OFF -DUCODE_SUPPORT=OFF -DUBUS_SUPPORT=ON
# Exact rpcd session implementation; no UCI/rc/plugin registration or persistence.
mkdir -p "$prefix/share/rpcd/acl.d"
cp "$work/rpcd/unauthenticated.json" "$prefix/share/rpcd/acl.d/"
cc -std=gnu99 -O1 -g -Wall -Werror -I"$prefix/include" -I"$work/rpcd/include" \
    -DINSTALL_PREFIX=\""$prefix"\" -DHAVE_SHADOW \
    "$repo/tests/observer_rpcd_session_fixture.c" "$work/rpcd/session.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -luci -lblobmsg_json -ljson-c -lcrypt \
    -o "$work/observer-rpcd-session"
flags=(-std=gnu99 -O1 -g -Wall -Werror -fno-pie -no-pie -fno-omit-frame-pointer
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$prefix/include")
for fixture in http_fixture wire_acl; do
    cc "${flags[@]}" "$repo/tests/observer_$fixture.c" "$repo/observer/wire.c" \
        "$repo/observer/snapshot.c" "$repo/observer/normalize.c" \
        -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -ljson-c \
        -o "$work/observer-$fixture"
done
ldd "$prefix/lib/uhttpd_ubus.so"
ldd "$prefix/bin/uhttpd"
ldd "$work/observer-rpcd-session"
sudo env LD_LIBRARY_PATH="$prefix/lib" python3 "$repo/ci/w6x-observer/http-lab.py" "$work"
