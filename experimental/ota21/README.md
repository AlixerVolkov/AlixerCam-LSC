# OTA21 source release (21.0 RC1)

This directory consolidates the firmware changes exercised on the LSC3206233
between OTA19 and OTA21, with the exact OTA21 portal/MQTT sources and the
OTA20 R2 media patch. The installed camera reported 21.0-diagnostics-candidate.
This is a **source release**, not a generic flashable image.

## Build and tests

Use mbedTLS 3.6.8. For host tests build its static libraries using the normal
host configuration; for ARM build them using the included compact config,
the Anyka ARMv5TE soft-float uClibc toolchain and compatible LTO flags.
Set MBEDTLS_DIR and MBEDTLS_LIB_DIR to those directories. For ARM also set
CROSS_GCC and the legacy compiler host library path where required.

- `./build.sh host /tmp/ota21-host` builds the service and runs loopback
  TCP/TLS auth/anonymous, CA validation, performance and state fixture tests.
- `./build.sh arm /tmp/ota21-arm` builds the combined ARM service.
- Clone upstream ipcd at commit
  `63e72fb0ac2ddc32f7a314d729d41cd60effd860` and apply
  `git apply /absolute/path/to/ipcd-ota21.patch` at its repository root.
  Build in src/ipcd using `make CROSS_GCC=... LIB_DIR=...`. Matching vendor
  SDK libraries must be supplied locally and are not redistributed here.
- The previous OTA18 source history and workflows remain available for the
  PTZ, legacy recovery service and earlier development stages.
- scripts/ holds the local service scripts, including the hostname boot
  fragment; web/ contains the authenticated unified UI and recovery page.
  These are not a complete OEM root filesystem or turnkey installer.

## Installation and trust

Do not flash an arbitrary image from another camera. The signed delta format
requires an exact 5 MiB APP base, verified target layout, monotonic sequence
and a matching RSA trust anchor. make-delta.py produces an offline package
from explicitly supplied local images and an operator-owned RSA-2048 key,
with independent replay and signature validation. The retained OTA worker
contains a public verification key; deploying a different signing key
requires rebuilding the corresponding verifier and recovery trust chain.
No private key, OEM image, CONFIG dump, signed device package, passwords or
site-specific settings are included. Keep those backups privately.

Use HTTPS 8443 (same camera credentials), validate the OTA before installation,
close shell/editor sessions, keep power connected and supervise the physical
PTZ sweep. The device's existing rollback procedure and exact matching signed
rollback are essential. Do not use Telnet on an untrusted network.

## Validation scope

On the development camera, OTA21 installed and booted with the expected APP
digest; HD/SD video, MQTT TLS, fast white-light state feedback, PTZ boot homing,
and Frigate HD talkback were exercised. Browser microphone permission was
the cause of the last talkback failure. SD does not advertise talkback.
MQTT plain TCP and optional authentication have host handshake tests;
all settings combinations and long-duration stability are not certified.
The portal RSS is listener RSS, not peak memory across child requests.
Portal CPU includes completed child requests. Legacy entity IDs are retained.
