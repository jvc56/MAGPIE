# The GUI's Linux toolchain: Rust, the dx CLI and WebKitGTK 4.1, on the
# Ubuntu release the Linux packages are built on (D56). gui/docker/run.sh runs
# a command in it with the repository mounted, as the calling user.
FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential clang libclang-dev llvm curl ca-certificates git \
      pkg-config libssl-dev libwebkit2gtk-4.1-dev libgtk-3-dev \
      libayatana-appindicator3-dev librsvg2-dev libxdo-dev xvfb xauth \
      file dpkg-dev fakeroot imagemagick \
    && rm -rf /var/lib/apt/lists/*

ENV RUSTUP_HOME=/opt/rustup CARGO_HOME=/opt/cargo PATH=/opt/cargo/bin:$PATH
ARG RUST_VERSION=1.98.0
RUN curl -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal \
      --default-toolchain ${RUST_VERSION} \
    && rustup component add rustfmt clippy \
    && rustup target add wasm32-unknown-unknown \
    && chmod -R a+rwX /opt/rustup /opt/cargo

# Built from source: the prebuilt dx needs glibc 2.39, newer than 22.04's.
ARG DX_VERSION=0.7.10
RUN cargo install dioxus-cli --version ${DX_VERSION} --locked --root /usr/local \
    && rm -rf /opt/cargo/registry /opt/cargo/git

# For driving the app in UI checks under Xvfb.
RUN apt-get update && apt-get install -y --no-install-recommends xdotool \
    && rm -rf /var/lib/apt/lists/*

# Cargo's registry and dx's downloads (wasm-bindgen, wasm-opt) go under the
# mounted cache folder, so they persist between runs.
ENV HOME=/cache/home CARGO_HOME=/cache/cargo
WORKDIR /src
