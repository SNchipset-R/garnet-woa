# Third-Party Notices & License Attribution

Project-authored source code in this repository (`drivers/gt9916rtouch/`, `drivers/garnet-disp/`, `drivers/adreno710-kmd/`, `scripts/`, and repository documentation) is licensed under the **MIT License**. Third-party material retains its own copyright and license terms.

## Upstream Integrations

### 1. Scarpy19/garnet-woa (MIT)
Integrated UEFI patches, ACPI reconstructions, `drivers/minipep/`, `drivers/ft3683touch/`, diagnostic probe drivers (`garnet-gpuccprobe`, `garnet-cmddbprobe`, `garnet-amssstats`), `tools/qc-drivers/`, and `tools/pc/` binary patchers from [Scarpy19/garnet-woa](https://github.com/Scarpy19/garnet-woa) (MIT License).
- UEFI patches modifying BSD-2-Clause-Patent Project Mu / EDK2 files retain the upstream **BSD-2-Clause-Patent** license.
- `drivers/ft3683touch/` preserves full upstream attribution to `qaz6750/FT3658-Touch`, `theR4K/SynapticsTouch`, `gus33000/FocalTechTouch`, LumiaWoA authors, Bingxing Wang, Roman Masanin, and Microsoft Corporation (MIT, see `drivers/ft3683touch/NOTICE.md`).

### 2. Project-Silicium / Mu-Silicium
Bootable UEFI firmware images are built against [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) and its submodules (`Mu_Basecore`, `Common/Mu`, `Common/Mu_OEM_Sample`, `Silicium-ACPI`, `Binaries`). Upstream binary firmware components remain subject to their respective owners' terms and are not redistributed in this repository.

### 3. Qualcomm Reference Drivers (Downloaded Locally, Not Redistributed)
`tools/qc-drivers/build.py` downloads pinned CABs from [WOA-Project/Qualcomm-Reference-Drivers](https://github.com/WOA-Project/Qualcomm-Reference-Drivers) and [Project-Aloha/windows_silicon_qcom_yupik](https://github.com/Project-Aloha/windows_silicon_qcom_yupik) locally on the user's machine and applies minimal interoperability patches. Proprietary `.sys` / `.cat` / firmware payloads are **not** committed to this repository.

### 4. Clean-Room Hardware Drivers
- **`drivers/gt9916rtouch/` (`Gt9916rTouch.sys`, MIT)**: Fresh clean-room KMDF 1.15 SPI HID minidriver for Goodix GT9916R (Berlin-D) using publicly documented SPI register/framing specifications.
- **`drivers/garnet-disp/` (`GarnetDisp.sys`, MIT)**: Fresh clean-room WDDM KMDOD display-only driver (`DxgkInitializeDisplayOnlyDriver`).
- **`drivers/adreno710-kmd/` (`Adreno710.sys`, MIT)**: Fresh clean-room WDDM KMD (`DxgkInitialize`) using SM7435 / Adreno 710 (`GEN7_3_0`) MMIO and firmware specifications documented in public Linux/KGSL/Mesa headers and `Scarpy19/garnet-woa` hardware reports. No AGPL or GPL code is copied into this repository.

### 5. Optional Fallback Touch Driver
`scripts/fetch_drivers.sh` can optionally fetch prebuilt binaries from [NikkaGames/GT9916R-Windows-driver](https://github.com/NikkaGames/GT9916R-Windows-driver) as an alternative fallback for CSOT-panel devices.

Windows, Qualcomm, Snapdragon, Adreno, Xiaomi, FocalTech, and Goodix are trademarks of their respective owners. This project is independent and not affiliated with or endorsed by them.
