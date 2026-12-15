FROM debian:bookworm-slim

ENV DEBIAN_FRONTEND=noninteractive
ENV ARCH=arm
ENV CROSS_COMPILE=arm-linux-gnueabihf-

RUN dpkg --add-architecture armhf
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential \
      gcc-arm-linux-gnueabihf \
      binutils-arm-linux-gnueabihf \
      bc \
      bison \
      flex \
      libssl-dev \
      libelf-dev \
      libncurses-dev \
      dwarves \
      device-tree-compiler \
      rsync \
      git \
      ca-certificates \
      python3 \
      cpio \
      gzip \
      u-boot-tools \
      kmod \
    && cd /tmp && apt-get download busybox-static:armhf \
    && dpkg-deb -x busybox-static*.deb /opt/armhf \
    && rm busybox-static*.deb \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
CMD ["bash", "/src/docker/build.sh"]

