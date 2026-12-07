# Swarm era devices rockcat can only name

- Code: `src/lib/families/swarm_ident.cpp`
- What works
  - `rockcat-cli list` and the gui show the name, udev lets you open it
  - firmware shows bcdDevice
  - thats it, everything else says "unsupported" and NOTHING gets sent
- Pretend one: `ROCKCAT_SIM=vulcan-ii-mini-air`, answers nothing, to see how the gui copes
- Product ids are from Swarms module list, see `MODULES.md`

The rest of this is a head start for whoever picks one up, NOT checked.

## Where the protocol lives in Swarm

- **`ROCCAT_Swarm_Monitor.exe`** does all the usb traffic, one class per device
  - get the class names with `strings`, they are RTTI (`kone_xp_device_c`, `khan_aimo_device_c`, ...)
  - newer keyboards also have `core_kb_base_device_c`
  - all of them use `hid_send_feature_report`, `hid_get_feature_report` and `hid_write`
    - exported by name, hidapi is built in, its `hid_open` also matches usage page and usage
- **The module dlls** (`Modules/*`, `Turtlebeach-Modules/*`) are only the gui, no hid functions in there
- **`USBCmdLib.dll`** is NOT a second protocol, its just the firmware flasher
  - ships with 2DD2, AIMO_PAD, KAIN_100/120, KONE_PURE_SE/SEL, SUORA_FX
  - loaded by `firmware_upgrade.dll`
  - exports `ISP_ResetToIAP`, `ISP_EraseMass`, `ISP_WriteProgramB`, `ISP_CRCCheck`, `CRYPT_SetCommandKey` and friends
  - those modules have a `Command_Key.bin` next to the firmware
- **Default profiles** are Qt resources
  - monitor: `config/<device>/...`, `tools/re/qrcfind.py` misses those, trick is in [vulcan.md](vulcan.md#where-it-comes-from)
  - modules: `*_config/default.dat`
  - both are QSettings files full of raw reports, so free report ids and sizes

## Per device

| device                | pid            | kind       | in the monitor             |
|-----------------------|----------------|------------|----------------------------|
| Vulcan II Mini Air    | `3aa9`, `6978` | keyboard   | `config/vulcan2_mini_air/` |
| Kone Pure SE          | `2dca`         | mouse      | `kone_pure_se_device_c`    |
| Kone Pure SEL         | `2dcb`         | mouse      | `kone_pure_sel_device_c`   |
| Kone Pure Ultra       | `2dd2`         | mouse      |                            |
| Kone Pure Ultra iCafe | `2dd7`         | mouse      |                            |
| Kone Pro              | `2c88`         | mouse      | `kone_pro_wired_device_c`  |
| Kone Pro Air          | `2c8e`, `2c92` | mouse      | `kone_pro_air_device_c`    |
| Kone XP               | `2c8b`         | mouse      | `kone_xp_device_c`         |
| Kone XP Air           | `2cb2`, `2cb6` | mouse      | `kone_xp_air_device_c`     |
| Kone XP Air dock      | `2cb8`         | pad        |                            |
| Burst Core            | `2de6`         | mouse      | `config/burst/`            |
| Burst Pro             | `2de1`         | mouse      | `config/burst/`            |
| Burst Pro Air         | `2ca6`, `2cab` | mouse      | `config/burst/`            |
| Kain 100              | `2d00`         | mouse      | `config/kain/`             |
| Kain 120              | `2d5c`         | mouse      | `config/kain/`             |
| Kain 200              | `2d5f`, `2d60` | mouse      | `config/kain/`             |
| Kone Air              | `afc9`, `afca` | mouse      | `kone_air_device_c`        |
| Pure Air              | `2ccc`, `3c6e` | mouse      | `pure_air_device_c`        |
| Pure SEL              | `2cc8`         | mouse      | `pure_sel_device_c`        |
| Sense AIMO            | `343a`         | pad        | `aimo_pad_device_c`        |
| Sense AIMO XXL        | `343b`         | pad        | `aimo_pad_wide_device_c`   |
| Khan AIMO             | `39d0`         | headset    | `config/khan_aimo/`        |
| Elo 7.1 USB           | `3a34`         | headset    | `elo_usb_device_c`         |
| Elo 7.1 Air           | `3a37`, `3a39` | headset    | `ca300rx_device_c` (GUESS) |
| Syn Pro Air           | `3a3b`, `3a3d` | headset    | `config/syn_series/`       |
| Syn Max Air           | `3a3f`, `3a41` | headset    | `config/syn_series/`       |
| Torch                 | `3a56`         | microphone |                            |

- Vulcan II Mini Air: wireless, the monitor yaps alot of `pre_check_*` logging around its dongle
- Kone Pure SEL: firmware in the module, `kone_pure_sel_V1.02.bin`
- Kone Pure Ultra: module is `2DD2.dll`
- Classes of the ones that only have a folder in the table
  - Burst: `burst_pro_air_device_c`
  - Kain: `kain_100_device_c`, `kain_120_device_c`, `kain_200_device_c`
  - Khan AIMO: `khan_aimo_device_c`
  - Syn: `syn_pro_air_device_c`, `syn_max_air_device_c`
- Elo 7.1 USB: has a C-Media sound chip, so `cmedia_device_c` probably belongs to it too
- Elo 7.1 Air: probably `ca300rx_device_c` and `ca300tx_device_c` (receiver and headset)
  - GUESS because the CA300 battery pictures are the Elo Air ones
- Torch: module is `TORCH`, a headset in the code because theres no microphone kind
- Files worth a look
  - default profiles
    - `config/kone_xp_air/kone_xp_air_default_profile.dat`
    - `config/burst/Burst_default_profile.dat`
    - `config/khan_aimo/default_profile.dat`, with an `eq.ini` next to it
  - other stuff
    - `config/burst/Burst_Core_dpi.ini`
    - `config/kain/kain_dpi.ini`
    - `config/kone_pro_air/KPA_battery.ini`
