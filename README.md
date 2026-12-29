# ReSound

LAN-only, end-to-end encrypted audio streaming between Linux and Android, written in C++20 and C11.

## Overview

ReSound streams system audio, a dedicated virtual speaker sink, and a virtual microphone between a Linux host and Android devices over your local network or a USB cable (`adb reverse`).

- **Strict LAN-only transport**: accepts and connects only to RFC 1918 private subnets (`10.0.0.0/8`, `172.16.0.0/12`, `192.168.0.0/16`), link-local (`169.254.0.0/16`), and loopback (`127.0.0.0/8`). All sockets set `IP_TTL=1` (and `IP_MULTICAST_TTL=1` for UDP) and avoid DNS resolution entirely. Public IPs, CGNAT (`100.64.0.0/10`), and hostnames are rejected at the transport, pairing URI, and UI layers.
- **End-to-end encryption**: ephemeral X25519 key exchange, keyed BLAKE2b PSK/PIN authentication, XChaCha20-Poly1305 AEAD with 20-byte header AAD, 6-digit SAS verification code, post-auth 64-packet anti-replay window, and per-IP handshake rate limiting.
- **Low-latency audio pipeline**: lock-free SPSC ring buffers, Opus (`RESTRICTED_LOWDELAY`, 2.5–20 ms, up to 510 kbps, FEC/PLC), lossless PCM16 and PCM32F (MTU-clamped for UDP), RFC 3550 adaptive jitter buffer, fractional drift resampling, and optional RNNoise microphone noise suppression on Linux.
- **Native backends**: PipeWire (with virtual `Audio/Sink` and `Audio/Source`) and automatic PulseAudio fallback on Linux; AAudio (`EXCLUSIVE` with `SHARED` fallback) on Android.

## Screenshots

| Overview | Pairing |
| :---: | :---: |
| ![ReSound Overview](docs/screenshots/overview.png) | ![ReSound Pairing](docs/screenshots/pairing.png) |

| Audio | Network |
| :---: | :---: |
| ![ReSound Audio Settings](docs/screenshots/audio.png) | ![ReSound Network Settings](docs/screenshots/network.png) |

## Dependencies (Linux)

### Arch Linux / CachyOS
```bash
sudo pacman -S gcc make pkgconf pipewire libpulse opus libsodium qrencode qt6-base rnnoise
# Optional for USB cable streaming:
sudo pacman -S android-tools
```

### Fedora
```bash
sudo dnf install gcc-c++ make pkgconf-pkg-config pipewire-devel pulseaudio-libs-devel \
  opus-devel libsodium-devel qrencode-devel qt6-qtbase-devel
```

### Debian / Ubuntu
```bash
sudo apt install build-essential pkg-config libpipewire-0.3-dev libpulse-dev \
  libopus-dev libsodium-dev libqrencode-dev qt6-base-dev
```

## Build & Test (Linux)

```bash
# Release build
make -j$(nproc) PROFILE=release all test

# Native-tuned CachyOS / local CPU build
make -j$(nproc) PROFILE=cachyos all test

# ASan + UBSan + LSan debug test run
make clean && make -j$(nproc) PROFILE=debug test
```

CMake is also supported:
```bash
cmake -B build && cmake --build build -j$(nproc) && ctest --test-dir build --output-on-failure
```

Install system-wide or build an Arch package:
```bash
sudo make install
# or
cd packaging/arch && makepkg -si
```

## Usage

```bash
# Desktop GUI
resound-gui

# Headless host with terminal QR code
resound-cli server --mode duplex --codec opus --frame-ms 5 --bitrate 192 --qr

# Pairing URI / QR management
resound-cli qr
resound-cli qr --rotate

# Scan LAN hosts and inspect audio backends
resound-cli discover
resound-cli devices

# Set up USB cable tunnel (adb reverse tcp:59100 tcp:59100)
./scripts/usb-connect.sh 59100
```

## Android Build

With Android SDK (API 35), NDK r27+, JDK 17+, `cmake`, `ninja`, and `gradle` installed:
```bash
export ANDROID_NDK_HOME="$ANDROID_HOME/ndk/27.2.12479018"
bash scripts/build-android.sh
```

A GitHub Actions workflow is included at `.github/workflows/build-android.yml` to build both Linux targets and the Android APK automatically.

## License

MIT License — see [LICENSE](LICENSE).
