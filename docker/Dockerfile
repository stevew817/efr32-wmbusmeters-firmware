# Builder for efr32-wmbusmeters-firmware.
#
# Gecko SDK 4.4.6 is the last SDK line that supports Series 1 parts (ZGM130S,
# EFR32ZG14). slc-cli 6.0.22 still generates Gecko SDK 4.4 projects, provided
# it is given Silicon Labs' Python adapter pack with --tool-path. silabs.com
# refuses scripted downloads, so every tool comes from updates.silabs.com,
# GitHub or Arm, pinned by SHA-256. GBLs are written, and signed and encrypted
# where a board needs it, by scripts/gbl.py; Simplicity Commander is here for
# SWD access (scripts/commander.sh), not for the build.
#
# Builds on x86-64 and 64-bit Arm (linux/amd64, linux/arm64): each download is
# picked by the image's own architecture.
FROM debian:trixie-slim

ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates curl unzip xz-utils make python3 \
    && rm -rf /var/lib/apt/lists/*

ARG SILABS=https://updates.silabs.com/studio/v6/updates/update_site/archives
RUN set -eux; cd /tmp; \
    case "$(dpkg --print-architecture)" in \
        amd64) arch=x86_64; py=python.3.10.3.gtk.linux.x86_64.zip; \
            slc_sha=f05e078b369d7e7dbfa31bdd2ad8edf61f04a9291393deab4702137639ba7d19; \
            jre_sha=5382fa98bcc66fc3aef48792a3e84328eca16afa9bf97517527e92812516ee50; \
            py_sha=26f56b1cfa05b2b3b7dafb2c2a5e3c19498389c34dfe68be800f71f476c86363 ;; \
        arm64) arch=aarch64; py=python.3.10.gtk.linux.aarch64.zip; \
            slc_sha=5d13e09e605e5dfb94abeb0773055647764bb30d746916f3fc3991a48282a6ba; \
            jre_sha=61b4be111fe14d7a9138de920047489c679c7a697320cf69d28b23046edbaf73; \
            py_sha=0bd0334fead1e3c2647b6c09b9801b214ab3b999e9e6a9d13553ff57c1e04bb2 ;; \
        *) echo "unsupported architecture: use linux/amd64 or linux/arm64" >&2; exit 1 ;; \
    esac; \
    fetch() { curl -fsSL -o "$1" "$2"; echo "$3  $1" | sha256sum -c -; }; \
    fetch slc.zip $SILABS/slc-cli/6.0.22/slc-cli.linux.gtk.$arch.zip $slc_sha; \
    fetch jre.zip $SILABS/java21/21.0.6/linux.${arch}_21.0.6.zip $jre_sha; \
    fetch py.zip $SILABS/python/3.10.3/$py $py_sha; \
    mkdir -p /opt/silabs; \
    unzip -q slc.zip -d /opt/silabs; \
    unzip -q jre.zip -d /opt/silabs/java; \
    unzip -q py.zip -d /opt/silabs; \
    mv /opt/silabs/java/linux.${arch}_21.0.6 /opt/silabs/java21; \
    rm -rf /opt/silabs/java slc.zip jre.zip py.zip; \
    # The JRE zip has a 0700 top-level directory; the build runs as the host user.
    chmod -R a+rX /opt/silabs; \
    test -x /opt/silabs/slc_cli/slc; test -f /opt/silabs/python/apack.json; \
    /opt/silabs/java21/jre/bin/java -version; /opt/silabs/python/bin/python3 --version

# The Arm Python pack is incomplete: it has x86-64 builds of NumPy and SciPy,
# which the radio configurator needs, and no libffi.so.7. Add the same NumPy
# and SciPy versions from PyPI, and libffi 3.3 from Debian 11.
RUN set -eux; cd /tmp; \
    if [ "$(dpkg --print-architecture)" = arm64 ]; then \
        fetch() { curl -fsSL -o "$1" "$2"; echo "$3  $1" | sha256sum -c -; }; \
        fetch numpy.whl https://files.pythonhosted.org/packages/0f/9e/fc7e8c4f98acb3be0bf32e16a0412bdbbb6a10292ba68061e46158c865b4/numpy-1.23.4-cp310-cp310-manylinux_2_17_aarch64.manylinux2014_aarch64.whl \
            c237129f0e732885c9a6076a537e974160482eab8f10db6292e92154d4c67d71; \
        fetch scipy.whl https://files.pythonhosted.org/packages/ce/28/635391e72e24bd3f4a91e374f4a186a5e4ecc95f23d8a55c9b0d25777cf7/scipy-1.9.3-cp310-cp310-manylinux_2_17_aarch64.manylinux2014_aarch64.whl \
            1a72d885fa44247f92743fc20732ae55564ff2a519e8302fb7e18717c5355a8b; \
        fetch libffi7.deb https://snapshot.debian.org/archive/debian/20230611T210420Z/pool/main/libf/libffi/libffi7_3.3-6_arm64.deb \
            eb748e33ae4ed46f5a4c14b7a2a09792569f2029ede319d0979c373829ba1532; \
        dpkg -i libffi7.deb; \
        cd /opt/silabs/python/lib/python3.10/site-packages; \
        rm -rf numpy numpy.libs numpy-*.dist-info scipy scipy.libs scipy-*.dist-info; \
        unzip -q /tmp/numpy.whl; unzip -q /tmp/scipy.whl; \
        chmod -R a+rX .; \
        rm /tmp/numpy.whl /tmp/scipy.whl /tmp/libffi7.deb; \
    fi; \
    LD_LIBRARY_PATH=/opt/silabs/python/lib /opt/silabs/python/bin/python3 -c \
        "import ctypes, numpy.matlib, scipy.signal, scipy.optimize, jinja2, yaml"

RUN set -eux; cd /tmp; \
    case "$(dpkg --print-architecture)" in \
        amd64) arch=x86_64; sha=84be93d0f9e96a15addd490b6e237f588c641c8afdf90e7610a628007fc96867 ;; \
        arm64) arch=aarch64; sha=7ee332f7558a984e239e768a13aed86c6c3ac85c90b91d27f4ed38d7ec6b3e8c ;; \
    esac; \
    gcc=arm-gnu-toolchain-12.2.rel1-$arch-arm-none-eabi; \
    curl -fsSL -o gcc.tar.xz https://armkeil.blob.core.windows.net/developer/Files/downloads/gnu/12.2.rel1/binrel/$gcc.tar.xz; \
    echo "$sha  gcc.tar.xz" | sha256sum -c -; \
    tar -C /opt -xf gcc.tar.xz; \
    mv /opt/$gcc /opt/gcc-arm-none-eabi; \
    rm gcc.tar.xz

RUN set -eux; cd /tmp; \
    curl -fsSL -o gsdk.zip https://github.com/SiliconLabs/gecko_sdk/releases/download/v4.4.6/gecko-sdk.zip; \
    echo "57edbc21ec9f9aa37e2b3dc6f68bff0d3823f5abd421cb31bbdd0c5048ff0839  gsdk.zip" | sha256sum -c -; \
    unzip -q gsdk.zip -d /opt/gecko_sdk_4.4.6; \
    rm gsdk.zip; \
    grep -q 'version: "4.4.6"' /opt/gecko_sdk_4.4.6/gecko_sdk.slcs

ENV PATH=/opt/silabs/java21/jre/bin:/opt/gcc-arm-none-eabi/bin:/opt/silabs/slc_cli:$PATH \
    GSDK=/opt/gecko_sdk_4.4.6 \
    SLC_PYTHON_PACK=/opt/silabs/python \
    GCC_DIR=/opt/gcc-arm-none-eabi \
    HOME=/tmp

# Only this repository: scripts/gbl.py signs and encrypts GBLs for bootloaders
# that enforce it (stock Z-Wave sticks).
RUN apt-get update \
    && apt-get install -y --no-install-recommends python3-cryptography \
    && rm -rf /var/lib/apt/lists/* \
    && python3 -c "import cryptography"

# Simplicity Commander, for scripts/commander.sh. The archive brings its own
# Qt and J-Link library; the packages are what those link against (libpng and
# libpcre2-16 only in the Arm build).
RUN set -eux; \
    apt-get update; \
    apt-get install -y --no-install-recommends bzip2 libgl1 libdbus-1-3 libglib2.0-0t64 \
        libpng16-16t64 libpcre2-16-0; \
    rm -rf /var/lib/apt/lists/*; \
    cd /tmp; \
    case "$(dpkg --print-architecture)" in \
        amd64) arch=x86_64; sha=956ae8e9e1600e492e1c4e57d271941ebf83bde6bfe23530a4e09ea300fdea32 ;; \
        arm64) arch=aarch64; sha=3c8a61234b01c34dae3d86c26dd28325bf8bb7026a83d61a0413066695f3b927 ;; \
    esac; \
    curl -fsSL -o commander.tar.bz $SILABS/commander/1.25.0/Commander_linux_${arch}_1v25p0b1995.tar.bz; \
    echo "$sha  commander.tar.bz" | sha256sum -c -; \
    tar -C /opt/silabs --no-same-owner -xjf commander.tar.bz; \
    rm commander.tar.bz; \
    chmod -R a+rX /opt/silabs/commander; \
    ln -s /opt/silabs/commander/commander /usr/local/bin/commander; \
    commander --version
