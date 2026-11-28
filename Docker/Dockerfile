FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

# gcc-arm-none-eabi builds the firmware; gcc, libc6-dev and lcov run the host
# tests and coverage; sigrok-cli decodes logic analyzer captures.
RUN apt-get update && apt-get install -y --no-install-recommends \
        make gcc-arm-none-eabi binutils-arm-none-eabi \
        libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib \
        gcc libc6-dev lcov sigrok-cli \
        python3 git ca-certificates srecord \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /workspace
