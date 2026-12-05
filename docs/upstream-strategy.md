# Upstream-first strategy

Prefer evaluating https://github.com/michelostojski/akost-firmware and its camera daemon https://github.com/medevil/ipcd for a native local-first firmware. Keep the existing v0.9 SPI image as recovery baseline.

Akost documents GNCC GK2 and GT1 Pro support, not LSC3206233. Porting gates: SC2336 MIPI/ISP, DMA, Wi-Fi driver, PTZ, IR, audio, flash layout and bootloader compatibility. Test without persistent flash writes where supported. Verify upstream licenses and vendor redistribution rights before importing code.

Reference https://github.com/ErikBavenstrand/anyka-ak3918ev330-tuya-ipc-firmware for cloud decoupling on SC2336; its binary differs from ours, so offsets cannot be reused. Reference https://github.com/FluxAlchemist/LSC_AK3918AV130_cam_custom_firmware for lightweight architecture only.

Target: preserve RTSP/ONVIF, add MQTT TLS with CA and hostname verification, HA discovery, local portal and authenticated updates. No upstream firmware is yet validated on our camera. No proprietary dump or credentials in GitHub.
