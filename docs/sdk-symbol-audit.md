# SDK symbol audit

The pinned ipcd ARM build produces 24 objects. Comparing their undefined ak_* symbols with defined GLOBAL/WEAK symbols in the original LSC anyka_ipc yields 49 required, 49 present, zero missing. This is a name-only check; neither calling conventions beyond ELF ABI nor data layout are proven. The functions are in the executable, not independently linkable shared libraries.

The public Tuya BSP repository contains the matching kernel family and toolchain. Its recursive GitHub tree is truncated, so the listing is not proof of absence of a full SDK. The ipcd repositories include decompilation references but no matching SDK shared objects in their inspected trees.

Use tools/sdk_symbols.py with local ARM objects and candidate ELF providers to compare names. Do not copy function addresses between firmware versions or treat decompiled code as redistributable source. No candidate library bundle has been validated.

CI ARM object build #1 passed; the modern host syntax job exposed two upstream implicit declarations (ak_venc_close, ak_venc_release_stream). CI retains these as warnings for the pinned upstream, not an ABI fix.
