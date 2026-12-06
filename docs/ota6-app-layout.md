# OTA6 APP laboratory layout

Baseline: OTA sequence 10010, APP partition 5242880 bytes.
Baseline SHA256: 86a061ef368c24cc19ccf40c426c008a1b5f9e21fad227536cdb106baf8d6500.

Local read-only audit:
- Candidate removal set: 6274966 uncompressed file bytes.
- Reference SDK *.so file entries: 2170118 bytes (conservative, includes unused entries).
- Gross difference: 4104848 bytes before replacement executable, scripts, metadata and compression.
- No direct ELF NEEDED references from other APP executables to the three candidate OEM libraries were found. Dynamic loading remains unverified.

## Candidate removal, never automatic on hardware
- bin/anyka_ipc
- lib/libiot_ie_shared.so
- lib/liblvhsr.so
- lib/libaiot_person_detect.so
- local/nat_lite (audit contents before removal)

## Preserve
- alixer-ota/ and local/lsc/ (including signed updater, HTTPS and MQTT)
- SC2336 calibration and matching kernel modules
- SSV6x5x modules, firmware, WPA utilities, DHCP hook
- existing persistent CONFIG and device-local certificates
- all other files until a specific dependency and boot audit permits removal

## New laboratory components
- ipcd capture-only profile and its verified shared-library dependency closure
- local-wifi/sta.sh
- local-media/supervise.sh
- local-media/boot-lab.sh

No device dumps or OEM libraries may be committed or published as artifacts. The final compressed size, metadata preservation, exact APP block changes, boot recovery and physical capture remain release gates. Do not treat the uncompressed estimate as flash capacity.
