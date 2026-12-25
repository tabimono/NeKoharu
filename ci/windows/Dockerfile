# What `scripts/windows` needs over the Linux image: Microsoft's headers and libraries (taking its licence), and the C libraries
# behind `src/native` for Windows in /opt/win, whose `bin` goes into the installer. After a change raise the number in that script.
FROM localhost/tsurugi-blood:13
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends python3-minimal llvm nsis zstd && rm -rf /var/lib/apt/lists/*
COPY windows/clang.cfg /usr/lib/llvm-19/bin/x86_64-pc-windows-msvc.cfg
RUN set -e; curl -fsSL https://github.com/Jake-Shadle/xwin/releases/download/0.10.0/xwin-0.10.0-x86_64-unknown-linux-musl.tar.gz -o /tmp/x.tgz; \
    echo "d870eb4b2f390878af6da1ccd3cf321d22fcb72720984853b4be732ae597fc88  /tmp/x.tgz" | sha256sum -c --quiet; tar xzf /tmp/x.tgz -C /tmp; \
    /tmp/xwin-*/xwin --accept-license --arch x86_64 --cache-dir /tmp/xw splat --output /opt/xwin >/dev/null 2>&1; rm -rf /tmp/x*
COPY windows/conda.lock /tmp/conda.lock
RUN set -e; mkdir -p /tmp/c /opt/win; cd /tmp/c; grep ^http /tmp/conda.lock | while IFS='#' read -r at sum; do \
      f=$(basename "$at"); curl -fsSL "$at" -o "$f"; echo "${sum#sha256:}  $f" | sha256sum -c --quiet; mkdir one; \
      case $f in *.conda) unzip -q "$f" -d one; zstd -dcq one/pkg-*.tar.zst | tar xf - -C one;; *) tar xf "$f" -C one;; esac; \
      [ ! -d one/Library ] || cp -r one/Library/. /opt/win; mkdir -p /opt/win/bin; find one -maxdepth 1 -name '*.dll' ! -name 'api-ms-*' ! -name 'ucrtbase.dll' -exec cp {} /opt/win/bin \; ; rm -r one "$f"; done; rm -r /tmp/c
RUN set -e; get() { curl -fsSL "$1" -o "$2"; echo "$3  $2" | sha256sum -c --quiet; }; cd /tmp; \
    get https://github.com/unicode-org/icu/releases/download/release-76-1/icu4c-76_1-Win64-MSVC2022.zip icu.zip bedba77dd1feca09e9ae9922109a285c0ecf46d09c80b65eae6eae63a4e155dc; \
    unzip -q icu.zip -d icu; cp -r icu/include/unicode /opt/win/include; cp icu/lib64/icu*.lib /opt/win/lib; cp icu/bin64/icudt76.dll icu/bin64/icuin76.dll icu/bin64/icuuc76.dll /opt/win/bin; \
    get https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-windows-x86_64-msvc-release.zip wgpu.zip 7e67d7445c42aeb85e30f88930fd8d7d83ee769e3390aeb1ada75ebf3cf78132; \
    unzip -q wgpu.zip -d wgpu; cp -r wgpu/include/webgpu /opt/win/include; cp wgpu/lib/wgpu_native.dll /opt/win/bin; cp wgpu/lib/wgpu_native.dll.lib /opt/win/lib/wgpu_native.lib; \
    get https://github.com/bblanchon/pdfium-binaries/releases/download/chromium%2F8230/pdfium-win-x64.tgz pdfium.tgz 87e9e231c61305fb571cd18e2fa19f9d95a2f3604bd2214a82153da9bfaebdfa; \
    mkdir pdfium; tar xf pdfium.tgz -C pdfium; cp -r pdfium/include /opt/win/include/pdfium; cp pdfium/bin/pdfium.dll /opt/win/bin; cp pdfium/lib/pdfium.dll.lib /opt/win/lib/pdfium.lib; \
    cp -r /usr/local/include/llama /opt/win/include; rm -r icu* wgpu* pdfium*
# The same versions the Linux image builds.
COPY jinja.cc /tmp/jinja.cc
RUN printf '#!/bin/sh\nset -e; curl -fsSL "$1" -o /tmp/got; echo "$3  /tmp/got" | sha256sum -c --quiet; mkdir "$2"; tar xf /tmp/got -C "$2" --strip-components=1; rm /tmp/got\n' > /usr/local/bin/untar; \
    printf '#!/bin/sh\nn=$1; shift; exec clang++ --target=x86_64-pc-windows-msvc -fms-runtime-lib=dll -fuse-ld=lld -O2 -w -shared "$@" -o /opt/win/bin/$n.dll -Wl,/implib:/opt/win/lib/$n.lib\n' > /usr/local/bin/dll; chmod +x /usr/local/bin/untar /usr/local/bin/dll
RUN set -e; cd /tmp; untar https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz hb e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb; mkdir -p /opt/win/include/harfbuzz; cp hb/src/hb.h hb/src/hb-*.h /opt/win/include/harfbuzz; \
    sed -i 's/INVALID = NAN;/INVALID = __builtin_nanf("");/' hb/src/hb-ot-layout-common.hh; `# UCRT computes NAN, which is no constant` \
    dll harfbuzz -std=c++17 -fno-exceptions -fno-rtti -DHB_DLL_EXPORT -DHB_HAS_FREETYPE -DHB_HAS_RASTER -DHAVE_PNG -I/opt/win/include/freetype2 hb/src/harfbuzz-world.cc -lfreetype -llibpng16
RUN set -e; cd /tmp; untar https://github.com/ggml-org/llama.cpp/archive/refs/tags/b13569.tar.gz llama 82e8dcabda1972297b291c44cd76b2e014a634a9ff732e122eb0bdb226502f2c; cd llama/common; \
    dll khjinja -std=c++17 -DNDEBUG -D_CRT_SECURE_NO_WARNINGS -I. -I../vendor -I../ggml/include /tmp/jinja.cc jinja/lexer.cpp jinja/parser.cpp jinja/runtime.cpp jinja/string.cpp jinja/value.cpp json.cpp unicode.cpp -Wl,/export:kh_jinja_render
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends cmake ninja-build && rm -rf /var/lib/apt/lists/*
RUN set -e; cd /tmp; untar https://github.com/nghttp2/nghttp2/releases/download/v1.64.0/nghttp2-1.64.0.tar.xz h2 88bb94c9e4fd1c499967f83dece36a78122af7d5fb40da2019c56b9ccc6eb9dd; \
    cp -r h2/lib/includes/nghttp2 /opt/win/include; cd h2/lib; clang --target=x86_64-pc-windows-msvc -fms-runtime-lib=dll -O2 -w -DNGHTTP2_STATICLIB -Dssize_t=ptrdiff_t -Iincludes -c *.c; llvm-lib /out:/opt/win/lib/nghttp2.lib *.o; cd /tmp; \
    untar https://github.com/curl/curl/releases/download/curl-8_24_0/curl-8.24.0.tar.xz curl fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174; \
    cmake -G Ninja -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=AMD64 -DCMAKE_C_COMPILER=clang -DCMAKE_C_COMPILER_TARGET=x86_64-pc-windows-msvc -DCMAKE_LINKER_TYPE=LLD -DCMAKE_RC_COMPILER=llvm-rc -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_FIND_ROOT_PATH=/opt/win -DCMAKE_INSTALL_PREFIX=/opt/win -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -S curl -B curl/b -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_EXAMPLES=OFF -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF \
      -DENABLE_CURL_MANUAL=OFF -DCURL_USE_SCHANNEL=ON -DUSE_NGHTTP2=ON -DCMAKE_C_FLAGS=-DNGHTTP2_STATICLIB -DCURL_USE_LIBPSL=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_LIBIDN2=OFF -DCURL_USE_LIBSSH2=OFF \
      $(for own in LDAP LDAPS RTSP DICT TELNET TFTP POP3 IMAP SMB SMTP GOPHER MQTT FTP FILE IPFS; do echo -DCURL_DISABLE_$own=ON; done); \
    cmake --build curl/b --target install; cp /opt/win/lib/libcurl_imp.lib /opt/win/lib/libcurl.lib; rm -r h2 curl
RUN set -e; cd /tmp; untar https://github.com/AOMediaCodec/libavif/archive/refs/tags/v1.4.2.tar.gz avif 2b645287340ba5a631d268b551dc2d72bd73ac33335962dd36dcdb6d8366921d; \
    rm avif/src/codec_aom.c avif/src/codec_avm.c avif/src/codec_libgav1.c avif/src/codec_svt.c; cp -r avif/include/avif /opt/win/include; \
    dll avif -x c -std=c99 -DAVIF_DLL -DAVIF_BUILDING_SHARED_LIBS -DAVIF_CODEC_DAV1D=1 -DAVIF_CODEC_RAV1E=1 -Iavif/include -I/opt/win/include/rav1e -Iavif/third_party/libyuv/include avif/src/*.c avif/third_party/libyuv/source/*.c -x none -ldav1d -lrav1e.dll
RUN set -e; cd /tmp; untar https://github.com/lexbor/lexbor/archive/refs/tags/v3.0.0.tar.gz lexbor eafaa79ef9871f0bbb1978eda8677d184f7ecdcaa203d7cd25b3f86e32c014c2; \
    cd lexbor/source; find lexbor -path lexbor/ports -prune -o -name '*.h' -print | tar cf - -T - | tar xf - -C /opt/win/include; mkdir /tmp/lo; \
    for own in core css dom html ns punycode selectors style tag unicode ports/windows_nt; do find lexbor/$own -name '*.c'; done | awk '{print $0" /tmp/lo/"NR".obj"}' | xargs -P6 -n2 sh -c 'clang --target=x86_64-pc-windows-msvc -fms-runtime-lib=dll -O2 -w -std=c99 -I. -DLEXBOR_STATIC -c "$0" -o "$1"'; \
    llvm-lib /out:/opt/win/lib/lexbor.lib /tmp/lo/*.obj; rm -rf /tmp/*
RUN for own in llama freetype2 harfbuzz pdfium; do echo "-isystem /opt/win/include/$own"; done >> /usr/lib/llvm-19/bin/x86_64-pc-windows-msvc.cfg
