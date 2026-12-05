# SC2336-specific optimization

Offline experiment: remove 16 sensor kernel modules other than sensor_sc2336.ko from a copy of APP. Baseline padded image: 5,238,784 bytes; experiment: 5,193,728 bytes; remaining partition space: 49,152 bytes. Not hardware tested. Preserve original image and all non-APP partitions.

Important: extraction under restrictive umask changed file permissions. Repacking is not release-ready until original modes, ownership and symlinks are restored and verified.

ARM disassembly of ht_tuya_service_start shows calls to TUYA_APP_Media_Init, IPC_APP_get_onvif_onoff, IPC_APP_set_onvif_onoff, IPC_APP_ptz_preset_sync, ht_uart_light_init and IPC_APP_Sync_Utc_Time, as well as cloud functions. Do not stub the entire service. Investigate individual cloud-only calls and verify return-value contracts.

TLS remains unimplemented; require authenticated hostname and CA verification, no plaintext fallback.
