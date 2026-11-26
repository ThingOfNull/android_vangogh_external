# android_vangogh_external

Platform-level components and patches for the Xiaomi Mi 10 Lite Zoom
(vangogh, SM7250) running LineageOS 23 on a mainline Linux 7.3 kernel.
This is a development (`-debug`) branch.

Checked out at `external/vangogh` by the local manifest shipped with
[device_xiaomi_vangogh](https://github.com/ThingOfNull/device_xiaomi_vangogh).

## Contents

| Path | What it is |
|---|---|
| `libcamera/` | libcamera v0.6.0 with a Soong build and fixes for the simple pipeline, the software ISP and the Android camera HAL. Provides `libcamera`, `ipa_soft_simple` and `camera.libcamera_hal`. It coexists with AOSP `external/libcamera`, which is an older release. |
| `patches/external/mesa3d/` | Turnip (freedreno Vulkan) build glue and fixes for Adreno 620 on the mainline msm DRM driver. |
| `patches/external/minigbm/` | Gralloc: MSM backend always built, `cros_gralloc_handle.h` exported to libcamera, allocation error path and gralloc0 metadata fixes. |
| `patches/hardware/interfaces/` | Bluetooth AIDL HAL initialization fix; camera device 3.2 compatibility with the prebuilt vendor camera provider. |
| `apply-patches.sh` | Applies everything under `patches/` to the synced tree. |

## Usage

```sh
repo sync
external/vangogh/apply-patches.sh
```

The script skips patches that are already applied, so it is safe to run
after every sync.

## Patches

| Patch | Purpose | Upstream status |
|---|---|---|
| mesa3d 0001 | Disable turnip autotune on A620 (CP wedges on the fence write after a pagetable switch) | Device workaround |
| mesa3d 0002 | Soong build files and pre-generated register headers for turnip; report two graphics queues for HWUI | Android build glue |
| mesa3d 0003 | Mark VSC initialized only after it is allocated | Matches upstream Mesa |
| mesa3d 0004 | Bind `VkNativeBufferANDROID` memory in `vkBindImageMemory2` (deferred swapchain allocation) | To be sent upstream |
| mesa3d 0005 | Register the IMapper backend of `u_gralloc` | To be sent upstream |
| minigbm 0001 | Export `cros_gralloc_handle.h` through `libminigbm_gralloc_headers` for libcamera | Android build glue |
| minigbm 0002 | Always build the MSM backend (the `minigbm.platform` soong config is not applied) | Device workaround |
| minigbm 0003 | Fix a double free on late allocation errors | To be sent upstream |
| minigbm 0004 | gralloc0: enable the metadata fd that `allocate()` requires | To be sent upstream |
| interfaces 0001 | Bluetooth AIDL HAL: return after reporting an initialization failure | To be sent upstream |
| interfaces 0002 | Camera device 3.2: export the constructors under the names used by the prebuilt vendor provider | Device workaround; planned to move into a shim library in device_xiaomi_sm7250-common |

## Licensing

Each component keeps its upstream license: libcamera is LGPL-2.1-or-later
(library) and GPL-2.0-or-later (tools), see `libcamera/LICENSES/`; patches
follow the license of the project they apply to (MIT for Mesa, Apache-2.0
for hardware/interfaces).
