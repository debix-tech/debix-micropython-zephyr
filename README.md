# DEBIX Model A · MicroPython on Zephyr

MicroPython port for **DEBIX Model A (i.MX8M Plus, A53 + M7)**.

Linux on the A53 loads the M7 firmware through `remoteproc`; the M7 runs Zephyr + MicroPython.
The REPL is available on both **UART4** and the **RPMsg virtual tty** (`/dev/ttyRPMSG1024`), so
`mpremote` can be used to enter the REPL, run Python scripts, and drive the GPIOs and hardware
PWM on the J2 header.

> This repository is a branch of MicroPython's Zephyr port based on upstream `v1.30.0-preview`.
> More DEBIX SoMs (e.g. i.MX93 M33) will be added; branches follow the MicroPython version and
> are not tied to a specific SoC.

---

## Table of contents

- [Features](#features)
- [Versions and support](#versions-and-support)
- [Repository layout](#repository-layout)
- [Prerequisites](#prerequisites)
- [Getting the code](#getting-the-code)
- [Build](#build)
- [Deploy to the board](#deploy-to-the-board)
- [Using MicroPython](#using-micropython)
- [Examples](#examples)
- [Pins and peripherals](#pins-and-peripherals)
- [Notes](#notes)
- [FAQ](#faq)
- [License](#license)

---

## Features

- MicroPython port on **Zephyr 4.4.1** (NXP `nxp-v4.4.1.1`)
- **Dual console**: UART4 (115200 8N1) and the RPMsg tty (`/dev/ttyRPMSG1024`) share one REPL
- **mpremote support**: `mpremote connect /dev/ttyRPMSG1024`
- **Hardware PWM**: PWM2 output on J2-36, available as `machine.PWM`
- **GPIO**: 16 J2 pins that Linux does not claim are free for the M7
- **DDR image with ROMSTART relocation**, matching how `imx_rproc` releases the M7 from ITCM 0x0

## Versions and support

| Item | Version |
|---|---|
| Board | DEBIX Model A (i.MX8M Plus) |
| Target | `debix_model_a/mimx8ml8/m7/ddr` (M7 core) |
| MicroPython | `v1.30.0-preview` (`v1.30.0-preview-360-g7b24739d1`) |
| Zephyr | NXP Zephyr **4.4.1**, tag `nxp-v4.4.1.1` |
| Toolchain | Zephyr SDK **1.0.1** |
| Python | 3.12 (with `jsonschema`) |
| Console | `/dev/ttyRPMSG1024`, UART4 (J2-17/19) |

## Repository layout

| Path | Description |
|---|---|
| `ports/zephyr/` | MicroPython Zephyr port (application entry) |
| `ports/zephyr/boards/debix_model_a/` | DEBIX Model A board definition (board.yml, dts, pinctrl, defconfig) |
| `ports/zephyr/boards/debix_model_a_mimx8ml8_m7_ddr.conf` | Application config (RPMsg, PWM, DDR boot) |
| `ports/zephyr/pwm_debix.c` | i.MX8M hardware PWM driver (PWM2) |
| `ports/zephyr/rpmsg_tty.c` / `.h` | RPMsg virtual tty transport |
| `ports/zephyr/main.c` | Application entry (starts RPMsg, keeps the PWM device referenced) |
| `ports/zephyr/mpconfigport.h` | MicroPython feature switches |
| `py/`, `extmod/` | MicroPython core and extension modules |

## Prerequisites

### Dependencies

| Tool | Version | Purpose |
|---|---|---|
| git | any recent version | Clone the repository |
| CMake | >= 3.20 | Generate the build system |
| Ninja | >= 1.10 | Build |
| Python | 3.12 | Zephyr build scripts |
| west | >= 1.2 | Manage the Zephyr workspace |
| jsonschema | >= 4 | Parse `board.yml` (required) |
| Zephyr SDK | 1.0.1 | `arm-zephyr-eabi` cross compiler |

### Ubuntu

```sh
sudo apt update
sudo apt install -y git cmake ninja-build python3 python3-pip python3-venv

python3 -m venv ~/zephyr-venv
source ~/zephyr-venv/bin/activate
pip install west jsonschema

# Zephyr SDK 1.0.1: download from the releases page, extract, then run setup.sh
# https://github.com/zephyrproject-rtos/sdk-ng/releases/tag/v1.0.1
tar xf zephyr-sdk-1.0.1_linux-x86_64.tar.xz -C ~
~/zephyr-sdk-1.0.1/setup.sh
```

### Windows

```powershell
winget install Git.Git
winget install Kitware.CMake
winget install Ninja-build.Ninja
winget install Python.Python.3.12

py -3.12 -m pip install west jsonschema
$env:ZEPHYR_SDK_INSTALL_DIR = "C:\zephyr-sdk-1.0.1"
```

Verify the toolchain:

```sh
git --version
cmake --version
ninja --version
west --version
python -c "import jsonschema; print('jsonschema ok')"
```

> `jsonschema` is not optional: Zephyr 4.4 imports it while scanning `board.yml`. Without it the
> board directory is ignored and the build eventually fails with `board not found`.

## Getting the code

```sh
# 1. Main repository
git clone https://github.com/debix-tech/debix-micropython-zephyr.git
cd debix-micropython-zephyr

# 2. NXP Zephyr dependency (next to the main repository)
cd ..
west init -m https://github.com/nxp-zephyr/nxp-zephyr --mr nxp-v4.4.1.1 nxp_zephyr
cd nxp_zephyr
west update
cd ../debix-micropython-zephyr
```

Layout:

```text
workspace/
├── debix-micropython-zephyr/     # this repository
│   └── ports/zephyr/
└── nxp_zephyr/                  # Zephyr workspace created by west
    ├── zephyr/                  # ZEPHYR_BASE points here
    └── modules/
```

> `west update` downloads several GB; make sure you have network access and about 15 GB of free
> disk space. Submodules are not required to build the M7 firmware (frozen modules are disabled).

## Build

### 1. Set the environment

Linux:

```sh
export ZEPHYR_BASE=$PWD/../nxp_zephyr/zephyr
export ZEPHYR_SDK_INSTALL_DIR=$HOME/zephyr-sdk-1.0.1
export ZEPHYR_TOOLCHAIN_VARIANT=zephyr
```

Windows PowerShell:

```powershell
$env:ZEPHYR_BASE = "D:\work\nxp_zephyr\zephyr"
$env:ZEPHYR_SDK_INSTALL_DIR = "C:\zephyr-sdk-1.0.1"
$env:ZEPHYR_TOOLCHAIN_VARIANT = "zephyr"
```

### 2. Configure

Linux (run from the repository root):

```sh
cmake -GNinja -B build -S ports/zephyr \
  -DBOARD=debix_model_a/mimx8ml8/m7/ddr \
  -DBOARD_ROOT=$PWD/ports/zephyr \
  -DZEPHYR_SDK_INSTALL_DIR=$ZEPHYR_SDK_INSTALL_DIR \
  -DPython3_EXECUTABLE=$(which python)
```

Windows:

```powershell
cmake -GNinja -B build -S ports/zephyr `
  -DBOARD=debix_model_a/mimx8ml8/m7/ddr `
  -DBOARD_ROOT="$PWD\ports\zephyr" `
  -DZEPHYR_SDK_INSTALL_DIR="$env:ZEPHYR_SDK_INSTALL_DIR" `
  -DPython3_EXECUTABLE="C:\Python312\python.exe"
```

> `BOARD_ROOT` points to the `ports/zephyr` directory itself (the board definition lives under
> its `boards/` subdirectory), not to the `boards` subdirectory.

### 3. Build

```sh
ninja -C build
```

A successful build ends with:

```text
Generating files from .../build/zephyr/zephyr.elf for board: debix_model_a/mimx8ml8/m7/ddr
```

Artifacts:

| File | Description |
|---|---|
| `build/zephyr/zephyr.elf` | Final firmware (about 5.27 MB, loaded by remoteproc) |
| `build/zephyr/zephyr.map` | Symbol table / memory layout |

> The board config disables `CONFIG_BUILD_OUTPUT_BIN`, so no `zephyr.bin` is produced. Use
> `zephyr.elf`.

### Build with west (optional)

```sh
cd nxp_zephyr
west build -b debix_model_a/mimx8ml8/m7/ddr \
  -s ../debix-micropython-zephyr/ports/zephyr \
  -d ../debix-micropython-zephyr/build \
  -- -DBOARD_ROOT=../debix-micropython-zephyr/ports/zephyr
```

## Deploy to the board

### 1. Make sure the RPMsg DTBO is active

RPMsg depends on `imx8mp-debix-rpmsg.dtbo`, which U-Boot applies **at boot time** (it reads
`overlays=` from `/boot/debix.cfg`). A running Linux cannot apply it at runtime.

```sh
cat /boot/debix.cfg                  # should contain: overlays= imx8mp-debix-rpmsg.dtbo
ls /proc/device-tree/reserved-memory # should list vdev0vring0/1, vdevbuffer, rsc-table
cat /sys/class/remoteproc/remoteproc0/name
```

### 2. Load the rpmsg tty driver

```sh
modprobe imx_rpmsg_tty
ls -l /dev/ttyRPMSG1024
```

> When the module is loaded you may see the M7 print `hello world!`. That is output left over
> from a previous M7 session in the vring / TX queue, flushed when the Linux tty driver binds.
> It is harmless and does not affect subsequent use.

### 3. Start the M7 firmware

```sh
cp build/zephyr/zephyr.elf /lib/firmware/
echo stop  > /sys/class/remoteproc/remoteproc0/state
echo zephyr.elf > /sys/class/remoteproc/remoteproc0/firmware
echo start > /sys/class/remoteproc/remoteproc0/state
```

Verify:

```sh
cat /sys/class/remoteproc/remoteproc0/state   # running
dmesg | tail -10
```

UART4 (115200 8N1, J2-17/19) prints the Zephyr boot log and the MicroPython banner:

```text
MicroPython v1.30.0-preview.360.g7b24739d1 on ...; zephyr-debix_model_a with mimx8ml8
```

## Using MicroPython

### REPL

```sh
mpremote connect /dev/ttyRPMSG1024
```

Once you see `>>>` you are in the REPL. Useful keys:

| Key | Action |
|---|---|
| `Ctrl-C` | Interrupt the running program, back to `>>>` |
| `Ctrl-D` | Soft reset (prints the banner again) |
| `Ctrl-E` | Paste mode; paste multiple lines, then `Ctrl-D` to execute |

You can also connect a USB-TTL adapter to J2-17/19 and use the same REPL on UART4 (do not type
on both consoles at the same time).

### Run scripts

```sh
# Save the examples below as blink.py / pwm.py first
mpremote connect /dev/ttyRPMSG1024 run blink.py
mpremote connect /dev/ttyRPMSG1024 exec "print('hello from M7')"
```

- `print()` output appears on both UART4 and the RPMsg tty;
- when the script ends you are back in the REPL, and `mpremote` triggers a soft reset and prints
  the banner;
- exceptions print a traceback; press `Ctrl-C` to stop an endless loop.

## Examples

### GPIO blink (J2-36)

```python
from machine import Pin
import time

led = Pin(("gpio5", 4), Pin.OUT, value=0)

for _ in range(10):
    led.value(1)
    time.sleep_ms(500)
    led.value(0)
    time.sleep_ms(500)

led.value(0)
print("done")
```

Hardware behaviour: the LED is on for 0.5 s and off for 0.5 s, 10 times.

### Hardware PWM (J2-36 / PWM2_OUT)

```python
from machine import PWM
import time

pwm = PWM(("pwm2", 0), freq=1000, duty_u16=32768)   # 1 kHz, 50%
print("hardware PWM on J2-36: 1 kHz, 50% duty")
time.sleep_ms(3000)

for d in (0, 8192, 16384, 32768, 49152, 65535):
    pwm.duty_u16(d)
    print("duty_u16 =", d)
    time.sleep_ms(600)

pwm.freq(200)
pwm.duty_u16(32768)
time.sleep_ms(2000)

pwm.deinit()
print("done")
```

Hardware behaviour: the LED is at half brightness, then brightness follows the duty cycle, then
the frequency switches to 200 Hz, and `deinit()` turns the output off.

## Pins and peripherals

J2 pins the M7 can control directly (not claimed by Linux):

| J2 | Default function | MicroPython | Available |
|---|---|---|---|
| 29 | GPIO1_IO11 | `Pin(("gpio1", 11))` | GPIO |
| 30 | GPIO1_IO12 | `Pin(("gpio1", 12))` | GPIO |
| 32 | GPIO1_IO13 | `Pin(("gpio1", 13))` | GPIO |
| 13 | UART3_RXD | `Pin(("gpio5", 26))` | GPIO |
| 15 | UART3_TXD | `Pin(("gpio5", 27))` | GPIO |
| 22 | ECSPI2_SS0 | `Pin(("gpio5", 13))` | GPIO |
| 24 | ECSPI2_MOSI | `Pin(("gpio5", 11))` | GPIO |
| 26 | ECSPI2_MISO | `Pin(("gpio5", 12))` | GPIO |
| 28 | ECSPI2_SCLK | `Pin(("gpio5", 10))` | GPIO |
| 34 | SPDIF_TX | `Pin(("gpio5", 3))` | GPIO / PWM3_OUT |
| 36 | SPDIF_RX | `Pin(("gpio5", 4))` / `PWM(("pwm2", 0))` | GPIO / hardware PWM2 |
| 25 | I2C6_SCL | `Pin(("gpio3", 19))` | GPIO |
| 27 | I2C6_SDA | `Pin(("gpio3", 20))` | GPIO |
| 31 | CAN1_TXD | `Pin(("gpio3", 22))` | GPIO |
| 33 | CAN1_RXD | `Pin(("gpio3", 23))` | GPIO |
| 38 | GPIO3_IO21 | `Pin(("gpio3", 21))` | GPIO / PWM2_OUT |

Do not use pins claimed by Linux: J2-9/11 (UART2), J2-21/23 (I2C4), J2-14/16/18/20 (SPI1),
J2-35/37 (CAN2). J2-17/19 are the M7 console and cannot be used as GPIO.

> J2-36 is shared between GPIO and hardware PWM: after using `Pin`, the next PWM update
> re-applies the pinmux and takes the pad back for PWM.

## Notes

### Build

1. Zephyr SDK must be **1.0.1**; older versions fail during linking or on headers.
2. Python must have `jsonschema`, otherwise `board.yml` scanning fails with `board not found`.
3. `BOARD_ROOT` points to `ports/zephyr`, not to its `boards` subdirectory.
4. A device tree change re-runs CMake; `ZEPHYR_BASE` must be set at that point or the build fails
   with Zephyr version `unknown`.
5. Do not enable `CONFIG_BUILD_OUTPUT_BIN`: the DDR layout makes the bin about 2 GiB.
6. Keep `CONFIG_ROMSTART_RELOCATION_ROM`: `imx_rproc` releases the M7 from ITCM 0x0.
7. Keep `pwm_debix.c`, `CONFIG_PWM_IMX=n`, and the `__used` reference to the PWM device in
   `main.c`.
8. The board config file name must match `BOARD` (`debix_model_a_mimx8ml8_m7_ddr.conf`).

### Runtime

- Linux needs the `gpio-mxc` read-modify-write patch, otherwise A53 GPIO writes overwrite M7
  output (the LED only flashes once).
- Do not enable pads or controllers that conflict with the M7 (see the table above).
- UART4 and RPMsg share one REPL; do not type on both consoles, and use only one `mpremote`
  session per tty.
- With the current firmware, M7 access to the I2C controllers hangs; do not use them.
- `stop`/`start` of the M7 recreates the tty node; a running `mpremote` session disconnects and
  must be reconnected.

## FAQ

| Symptom | Cause | Fix |
|---|---|---|
| `No module named 'jsonschema'` | Python dependency missing | `pip install jsonschema`, and point `-DPython3_EXECUTABLE` at it |
| `Could not find ... package "Zephyr" ... version: unknown` | CMake re-ran without `ZEPHYR_BASE` | Set the environment variable and retry |
| `board 'debix_model_a/...' not found` | Wrong `BOARD_ROOT` or missing board directory | Point it to `ports/zephyr` |
| No `/dev/ttyRPMSG1024` | Module not loaded / M7 not running / DTBO missing | `modprobe imx_rpmsg_tty`; check remoteproc and reserved-memory |
| `device pwm2 not found` | Firmware is not from this repository | Rebuild and flash `zephyr.elf` |
| LED flashes once and goes off | Kernel lacks the `gpio-mxc` patch | Use a patched kernel |
| `hello world` appears on `modprobe` | Stale vring data replay | Expected; ignore it |
| `Permission denied` opening the tty | User not in the `dialout` group | `sudo` or `usermod -aG dialout <user>` |

## Version and checks

| Item | Value |
|---|---|
| MicroPython | `v1.30.0-preview` (`v1.30.0-preview-360-g7b24739d1`) |
| Zephyr | NXP Zephyr 4.4.1 (`nxp-v4.4.1.1`) |
| Zephyr manifest commit | `e5a841432a6262089eabb237e6f0f2eb87f81091` |
| Toolchain | Zephyr SDK 1.0.1 |
| Target | `debix_model_a/mimx8ml8/m7/ddr` |
| Console | `/dev/ttyRPMSG1024`, UART4 115200 8N1 |

## License

This repository is based on [MicroPython](https://github.com/micropython/micropython) and is
distributed under the MIT License. See [LICENSE](LICENSE).
