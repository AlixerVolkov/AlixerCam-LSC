# AlixerCam-LSC

Local-first firmware research for LSC3206233 (Anyka AK3918EV330, ARMv5TE, SC2336, 8 MiB SPI).

Baseline: v0.9 running on hardware; live backup verified locally. Target v1.0: local RTSP/ONVIF/PTZ, MQTT TLS, reduced cloud dependencies, web UI and validated update mechanism.

No OEM binaries, device dumps, credentials or device configuration are distributed here. No flashable release yet.

Run `python3 -m unittest discover -s tests` for host-side tests.
