FROM ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    make gcc libc6-dev gcc-arm-none-eabi binutils-arm-none-eabi \
    libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib \
    python3 python3-pip git ca-certificates srecord \
    && rm -rf /var/lib/apt/lists/*
COPY tests/requirements.txt /tmp/verifeye-test-requirements.txt
RUN python3 -m pip install --no-cache-dir -r /tmp/verifeye-test-requirements.txt
WORKDIR /workspace
