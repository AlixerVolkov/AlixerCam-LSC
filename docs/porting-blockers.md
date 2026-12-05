# LSC porting audit

Pinned Akost c49bed2a39929d169eb833217e91b29a1bb74f2d and its ipcd fork 63e72fb0ac2ddc32f7a314d729d41cd60effd860 (v0.3.1-gk2). Both cloned successfully after correcting the upstream name to medevil84/ipcd; Akost uses michelostojski/ipcd.

Host make syntax succeeds; two implicit-declaration warnings in cap_pipeline.c (ak_venc_close, ak_venc_release_stream). Not a linked ARM binary.

LSC flash layout differs: ROOTFS 0x1c0000/0x100000, APP 0x300000/0x500000, KERNEL 0x40000/0x180000. Never use upstream flash images or its extraction/flash offsets unchanged. Wi-Fi uses SSV6x5x, not ATBM. SC2336 ISP tuning and driver are present. None of the 23 named multimedia SDK shared libraries required by ipcd were found in extracted LSC files. Vendor library ABI compatibility is unproven.

Investigate https://github.com/tuya/tuya-bsp-gpl-public-components for toolchain/kernel and https://github.com/thxrben/anyka-rstp for nearby EV331 media API references. Keep all proprietary files private. First milestone: link an ARM test binary against verified compatible SDK libraries; retain existing kernel and test without flashing. No build or deployment until dependencies are resolved.
