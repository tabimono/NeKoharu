# Everything `scripts/blood` needs: Clang, the C libraries behind `src/native` and `vendor/ui`, and what `scripts/appimage` packs with.
# After a change raise the number of the image in scripts/blood.
FROM --platform=linux/amd64 docker.io/library/debian:trixie-slim
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      clang lld libc6-dev libclang-rt-19-dev git ca-certificates curl unzip xz-utils pkg-config file patchelf squashfs-tools \
      libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev libxcb1-dev libxcb-randr0-dev \
      libfreetype-dev libfontconfig-dev libicu-dev libsqlite3-dev libpng-dev libssl-dev libnghttp2-dev make libarchive-dev \
      libdav1d-dev librav1e-dev libjxl-dev libjpeg62-turbo-dev libwebp-dev liblcms2-dev libdbus-1-dev zlib1g-dev \
      libvulkan1 mesa-vulkan-drivers fonts-dejavu-core \
    && rm -rf /var/lib/apt/lists/*
COPY jinja.cc /tmp/jinja.cc
RUN set -e; get() { curl -fsSL "$1" -o "$2"; echo "$3  $2" | sha256sum -c --quiet; }; \
    get https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-linux-x86_64-release.zip /tmp/wgpu.zip 95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a; \
    unzip -q /tmp/wgpu.zip 'include/*' lib/libwgpu_native.so -d /usr/local; rm /tmp/wgpu.zip; \
    get https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz /tmp/hb.tar.xz e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb; \
    tar xf /tmp/hb.tar.xz -C /tmp; cd /tmp/harfbuzz-15.2.0/src; mkdir -p /usr/include/harfbuzz; cp hb.h hb-*.h /usr/include/harfbuzz; \
    clang++ -std=c++17 -O2 -fPIC -shared -fno-exceptions -fno-rtti -DHAVE_PTHREAD -DHAVE_UNISTD_H -DHAVE_SYS_MMAN_H -DHAVE_MMAP -DHB_HAS_FREETYPE -DHB_HAS_RASTER -DHAVE_PNG -I/usr/include/freetype2 harfbuzz-world.cc -lfreetype -lpng -Wl,-soname,libharfbuzz.so.0 -o /usr/local/lib/libharfbuzz.so.0; \
    ln -s libharfbuzz.so.0 /usr/local/lib/libharfbuzz.so; rm -r /tmp/hb.tar.xz /tmp/harfbuzz-15.2.0; \
    get https://github.com/curl/curl/releases/download/curl-8_24_0/curl-8.24.0.tar.xz /tmp/curl.tar.xz fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174; \
    tar xf /tmp/curl.tar.xz -C /tmp; cd /tmp/curl-8.24.0; \
    CC=clang ./configure --silent --prefix=/usr/local --disable-static --with-openssl --with-nghttp2 --without-libpsl --without-brotli --without-zstd --without-libidn2 \
      --disable-ldap --disable-rtsp --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smb --disable-smtp --disable-gopher --disable-mqtt --disable-ftp --disable-file --disable-ntlm --disable-manual --disable-docs; \
    make -s -j4 -C lib; make -s -C lib install; make -s -C include install; rm -r /tmp/curl.tar.xz /tmp/curl-8.24.0; \
    get https://github.com/ggml-org/llama.cpp/archive/refs/tags/b13569.tar.gz /tmp/llama.tar.gz 82e8dcabda1972297b291c44cd76b2e014a634a9ff732e122eb0bdb226502f2c; \
    mkdir /tmp/llama; tar xf /tmp/llama.tar.gz -C /tmp/llama --strip-components=1; cd /tmp/llama/common; \
    mkdir -p /usr/local/include/llama; cp ../include/llama.h ../ggml/include/*.h ../tools/mtmd/mtmd.h ../tools/mtmd/mtmd-helper.h /usr/local/include/llama; \
    clang++ -std=c++17 -O2 -fPIC -shared -fvisibility=hidden -fvisibility-inlines-hidden -DNDEBUG -I. -I../vendor -I../ggml/include /tmp/jinja.cc jinja/lexer.cpp jinja/parser.cpp jinja/runtime.cpp jinja/string.cpp jinja/value.cpp json.cpp unicode.cpp -Wl,-soname,libkhjinja.so -o /usr/local/lib/libkhjinja.so; \
    rm -r /tmp/llama.tar.gz /tmp/llama /tmp/jinja.cc; ldconfig
RUN set -e; get() { curl -fsSL "$1" -o "$2"; echo "$3  $2" | sha256sum -c --quiet; }; \
    get https://github.com/AOMediaCodec/libavif/archive/refs/tags/v1.4.2.tar.gz /tmp/avif.tar.gz 2b645287340ba5a631d268b551dc2d72bd73ac33335962dd36dcdb6d8366921d; \
    tar xf /tmp/avif.tar.gz -C /tmp; cd /tmp/libavif-1.4.2; rm src/codec_aom.c src/codec_avm.c src/codec_libgav1.c src/codec_svt.c; cp -r include/avif /usr/local/include; \
    clang -std=c99 -D_GNU_SOURCE -O2 -fPIC -shared -DAVIF_CODEC_DAV1D=1 -DAVIF_CODEC_RAV1E=1 -Iinclude -I/usr/include/rav1e -Ithird_party/libyuv/include src/*.c third_party/libyuv/source/*.c -ldav1d -lrav1e -lm -Wl,-soname,libavif.so.16 -o /usr/local/lib/libavif.so.16; ln -s libavif.so.16 /usr/local/lib/libavif.so; rm -r /tmp/avif.tar.gz /tmp/libavif-1.4.2; \
    get https://github.com/bblanchon/pdfium-binaries/releases/download/chromium%2F8230/pdfium-linux-x64.tgz /tmp/pdfium.tgz c6574db9540041abed514ec5ab51a764a281b9c36bee764b81397ac39ead63a8; \
    mkdir -p /usr/local/include/pdfium; tar xf /tmp/pdfium.tgz -C /usr/local/include/pdfium --strip-components=1 include; tar xf /tmp/pdfium.tgz -C /usr/local lib/libpdfium.so; rm /tmp/pdfium.tgz; ldconfig
RUN set -e; get() { curl -fsSL "$1" -o "$2"; echo "$3  $2" | sha256sum -c --quiet; }; \
    get https://github.com/lexbor/lexbor/archive/refs/tags/v3.0.0.tar.gz /tmp/lexbor.tar.gz eafaa79ef9871f0bbb1978eda8677d184f7ecdcaa203d7cd25b3f86e32c014c2; \
    tar xf /tmp/lexbor.tar.gz -C /tmp; cd /tmp/lexbor-3.0.0/source; mkdir /tmp/lexbor; \
    find lexbor -path lexbor/ports -prune -o -name '*.h' -print | tar cf - -T - | tar xf - -C /usr/local/include; \
    for own in core css dom html ns punycode selectors style tag unicode; do find lexbor/$own -name '*.c'; done > /tmp/lexbor/all; find lexbor/ports/posix -name '*.c' >> /tmp/lexbor/all; \
    n=0; while read -r c; do n=$((n+1)); echo "$c /tmp/lexbor/$n.o"; done < /tmp/lexbor/all | xargs -P4 -n2 sh -c 'clang -std=c99 -D_GNU_SOURCE -O2 -fPIC -fvisibility=hidden -I. -DLEXBOR_STATIC -c "$0" -o "$1"'; \
    ar rcs /usr/local/lib/liblexbor.a /tmp/lexbor/*.o; rm -r /tmp/lexbor /tmp/lexbor.tar.gz /tmp/lexbor-3.0.0
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends libxcb-shape0-dev && rm -rf /var/lib/apt/lists/*
