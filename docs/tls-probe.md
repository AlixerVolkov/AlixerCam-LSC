# Experimental TLS milestone

Mbed TLS 3.6.8 compiled successfully using the pinned Anyka GCC 4.9.4 toolchain for ARMv5TE soft-float uClibc. A stripped probe is 439792 bytes. Local x86 host loopback tests passed: trusted hostname, rejection of an untrusted CA, rejection of a wrong hostname. This is an anonymous MQTT 3.1.1 CONNECT/CONNACK/DISCONNECT probe, not a publisher/subscriber; no production broker or camera was tested. Do not deploy it as a complete client.

APP metadata: re-extracted the baseline under a permissive umask within a private parent directory and rebuilt with original ownership; numeric unsquashfs long listings match. No hardware boot test yet.

Offline APP space experiment with probe, ARM XZ BCJ filter, removal of 16 unused sensor modules and five other sensor ISP configs: 5,197,824 bytes, leaving 45,056 bytes (44 KiB). Without BCJ the image is 5,328,896 bytes, exceeding the 5,242,880-byte APP partition by 86,016 bytes. Confirm decoder support and sensor configuration before deployment. No flash writes, no release candidate.

Mbed TLS 3.6 support ends March 2027: evaluate migration to supported LTS before release. Next gates: ARM execution, TLS clock and CA provisioning, authenticated MQTT publisher/subscriber with bounded memory and reconnection, real broker testing, and flash space validation. For ipcd, locate a legitimately usable EV330 SDK library set; name matches alone are insufficient to establish ABI compatibility.
