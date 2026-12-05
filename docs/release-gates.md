# Release gates

1. Repack baseline and compare extracted files, modes and symlinks.
2. Map cloud service call graph and preserve capture, Wi-Fi and local streams.
3. TLS client must verify CA and hostname, reject expired/untrusted certificates, and never fall back to plaintext.
4. Check APP size and verify all non-APP partitions remain unchanged in offline candidates.
5. Test cold boot, Wi-Fi reconnect, both RTSP streams, ONVIF, PTZ, siren, MQTT and memory on hardware.
6. OTA must authenticate update requests, verify signed images and provide recovery; no automatic flash in CI.
