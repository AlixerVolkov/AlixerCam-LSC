# OTA6 compression budget

Read-only laboratory sizing on Commander; no firmware compilation or device update.
Baseline APP partition: 5242880 bytes; baseline physical SHA256 86a061ef368c24cc19ccf40c426c008a1b5f9e21fad227536cdb106baf8d6500.

Temporary fixture copied from audited APP extraction. Removed candidate Tuya executable, three OEM libraries and nat_lite tree; added reference SDK *.so files. Replaced service.sh with a deliberately nonbootable stub and reserved 262144 incompressible bytes for executable and integration. Compressed with SquashFS 4, XZ, 131072-byte blocks, all-root, no xattrs, no exports. Temporary fixture deleted after measurement.

- Padded image: 3469312 bytes
- Partition headroom: 1773568 bytes (33.83%)

This is a sizing experiment, not a bootable or signed image. Original xattrs, exact executable, real boot integration, runtime dependencies, sensor and network validation, and differential update feasibility remain release gates. All executable compilation remains in GitHub Actions.
