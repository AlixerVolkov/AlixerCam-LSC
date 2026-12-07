# AlixerCam-LSC

Local-first firmware research for LSC3206233 (Anyka AK3918EV330, ARMv5TE, SC2336, 8 MiB SPI).

Current final development candidate: **v21.0-rc1 (OTA21)**, exercised on the LSC3206233. Local RTSP/ONVIF/PTZ, Home Assistant MQTT discovery, authenticated HTTPS management and signed incremental OTA. See [OTA21 source and build notes](experimental/ota21/README.md) and [CHANGELOG](CHANGELOG.md).

No OEM binaries, device dumps, credentials or device configuration are distributed here. The release contains source only; device-specific signed packages remain private.

Run `python3 -m unittest discover -s tests` for host-side tests.
