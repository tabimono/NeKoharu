# Everything `scripts/blood` needs: Clang, the C libraries behind `src/native` and `vendor/ui`, and what `scripts/appimage` packs with.
# After a change raise the number of the image in scripts/blood.
FROM --platform=linux/amd64 docker.io/library/debian:trixie-slim
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      clang lld libc6-dev libclang-rt-19-dev git ca-certificates curl unzip xz-utils pkg-config file patchelf squashfs-tools \
      libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev libxcb1-dev libxcb-randr0-dev \
      libfreetype-dev libfontconfig-dev libicu-dev libsqlite3-dev libpng-dev libssl-dev libnghttp2-dev make libarchive-dev \
      libvulkan1 mesa-vulkan-drivers fonts-dejavu-core \
    && rm -rf /var/lib/apt/lists/*
RUN set -e; get() { curl -fsSL "$1" -o "$2"; echo "$3  $2" | sha256sum -c --quiet; }; \
    get https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-linux-x86_64-release.zip /tmp/wgpu.zip 95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a; \
    unzip -q /tmp/wgpu.zip 'include/*' lib/libwgpu_native.so -d /usr/local; rm /tmp/wgpu.zip; \
    get https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz /tmp/hb.tar.xz e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb; \
    tar xf /tmp/hb.tar.xz -C /tmp; cd /tmp/harfbuzz-15.2.0/src; mkdir -p /usr/include/harfbuzz; cp hb.h hb-*.h /usr/include/harfbuzz; \
    clang++ -std=c++17 -O2 -fPIC -shared -fno-exceptions -fno-rtti -DHAVE_PTHREAD -DHB_HAS_FREETYPE -DHB_HAS_RASTER -DHAVE_PNG -I/usr/include/freetype2 harfbuzz-world.cc -lfreetype -lpng -Wl,-soname,libharfbuzz.so.0 -o /usr/local/lib/libharfbuzz.so.0; \
    ln -s libharfbuzz.so.0 /usr/local/lib/libharfbuzz.so; rm -r /tmp/hb.tar.xz /tmp/harfbuzz-15.2.0; \
    get https://github.com/curl/curl/releases/download/curl-8_24_0/curl-8.24.0.tar.xz /tmp/curl.tar.xz fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174; \
    tar xf /tmp/curl.tar.xz -C /tmp; cd /tmp/curl-8.24.0; \
    CC=clang ./configure --silent --prefix=/usr/local --disable-static --with-openssl --with-nghttp2 --without-libpsl --without-brotli --without-zstd --without-libidn2 \
      --disable-ldap --disable-rtsp --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smb --disable-smtp --disable-gopher --disable-mqtt --disable-ftp --disable-file --disable-ntlm --disable-manual --disable-docs; \
    make -s -j4 -C lib; make -s -C lib install; make -s -C include install; rm -r /tmp/curl.tar.xz /tmp/curl-8.24.0; ldconfig
