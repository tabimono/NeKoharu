# Everything `scripts/blood` needs: Clang, the C libraries behind `src/native` and `vendor/ui`, and what `scripts/appimage` packs with.
# After a change raise the number of the image in scripts/blood.
FROM --platform=linux/amd64 docker.io/library/debian:trixie-slim
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      clang lld libc6-dev libclang-rt-19-dev git ca-certificates curl unzip xz-utils pkg-config file patchelf squashfs-tools \
      libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev libxcb1-dev libxcb-randr0-dev \
      libfreetype-dev libfontconfig-dev libicu-dev libsqlite3-dev libpng-dev \
      libvulkan1 mesa-vulkan-drivers fonts-dejavu-core \
    && rm -rf /var/lib/apt/lists/*
RUN set -e; get() { curl -fsSL "$1" -o "$2"; echo "$3  $2" | sha256sum -c --quiet; }; \
    get https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-linux-x86_64-release.zip /tmp/wgpu.zip 95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a; \
    unzip -q /tmp/wgpu.zip 'include/*' lib/libwgpu_native.so -d /usr/local; rm /tmp/wgpu.zip; \
    get https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz /tmp/hb.tar.xz e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb; \
    tar xf /tmp/hb.tar.xz -C /tmp; cd /tmp/harfbuzz-15.2.0/src; mkdir -p /usr/include/harfbuzz; cp hb.h hb-*.h /usr/include/harfbuzz; \
    clang++ -std=c++17 -O2 -fPIC -shared -fno-exceptions -fno-rtti -DHAVE_PTHREAD -DHB_HAS_FREETYPE -DHB_HAS_RASTER -DHAVE_PNG -I/usr/include/freetype2 harfbuzz-world.cc -lfreetype -lpng -Wl,-soname,libharfbuzz.so.0 -o /usr/local/lib/libharfbuzz.so.0; \
    ln -s libharfbuzz.so.0 /usr/local/lib/libharfbuzz.so; rm -r /tmp/hb.tar.xz /tmp/harfbuzz-15.2.0; ldconfig
