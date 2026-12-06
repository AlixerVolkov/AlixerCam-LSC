# OTA 6 — Local media migration

Baseline: OTA sequence 10010, installed through HTTPS and confirmed after reboot. APP SHA-256: `86a061ef368c24cc19ccf40c426c008a1b5f9e21fad227536cdb106baf8d6500`.

Target: remove Tuya cloud/P2P and eventually replace anyka_ipc, while preserving the SC2336 calibration, SSV6x5x Wi-Fi, local RTSP/ONVIF, MQTT TLS, HTTPS and OTA 2.1.

The reference ipcd implementation targets a different sensor and Wi-Fi chipset. ARM EABI compatibility is necessary but does not establish SDK or hardware compatibility. First build an isolated userspace candidate, then verify SDK symbols, driver interfaces, size, and runtime behavior. Do not replace the OEM boot path until the candidate is verified. Preserve the signed stable image and all configuration.

No private keys, live dumps, credentials, device configuration or unlicensed OEM libraries may enter this public repository. GitHub Actions performs builds; hardware validation and signing remain local. Initial CI only validates repository tests and an ARM userspace toolchain, not a complete firmware image.
