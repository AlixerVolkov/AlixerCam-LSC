# Hardware and firmware research

- Anyka AK3918EV330, ARM EABI5 soft float, SC2336.
- APP: 5 MiB SquashFS v4, XZ, 128 KiB blocks. Original filesystem uses 5,238,254 bytes.
- OEM service launches daemon and anyka_ipc. Local services start after Wi-Fi is available.
- Exported symbols include ht_tuya_service_start/stop, ht_tuya_av_capture_start/stop, ht_rtsp_init/start. Symbol presence is not proof of independent operation.
- Do not disable the entire Tuya SDK until Wi-Fi, capture, events and RTSP dependencies are mapped.
- Existing MQTT clients lack dynamic TLS dependencies; current scripts use plaintext.
- Keep OEM images and device-specific configuration local. Never publish CONFIG or full SPI dumps.
