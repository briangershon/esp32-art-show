# M5Stack CoreS3 Hello World

The app shows **Hello, world!** on the built-in display. Touch anywhere on the screen to rotate the greeting 10° clockwise. Lift your finger before touching again.

## Phone controls

1. Add your home Wi-Fi credentials as described below, then build and upload the firmware.
2. On a phone or computer connected to the same home network, enter `http://` followed by the IP address in the CoreS3 display footer.
3. Update the greeting, rotate it 10° clockwise, or reset the angle. The page also shows angle changes made by tapping the device.

Anyone who can reach the page on your home network can use its controls. The greeting accepts 1–24 printable ASCII characters after trimming. Restarting the device restores **Hello, world!** at 0°.

## Home Wi-Fi configuration

Create `src/wifi_config.local.h` with the name and password of your home network. The CoreS3 SE connects over 2.4 GHz.

```cpp
#pragma once

constexpr char wifiSsid[] = "Your Wi-Fi name";
constexpr char wifiPassword[] = "Your Wi-Fi password";
```

Git ignores this file. Keep the configured firmware image private because it contains the credentials. A build without the file still runs the touchscreen demo and displays **Wi-Fi not configured**.

## Build

Start Docker on your Mac and run this from the project directory.

```sh
make build
```

PlatformIO and the compiler run inside Docker. The first build downloads the toolchain and libraries. Later builds reuse the Docker cache and PlatformIO packages. The flash image is written to `dist/cores3-hello-world.bin`.

## Upload

Install [uv](https://docs.astral.sh/uv/getting-started/installation/) on macOS if needed. Connect the CoreS3 with a USB-C data cable and run:

```sh
make upload
```

The command runs Espressif's `esptool` locally on macOS. It flashes the merged image starting at `0x0`, replacing the current firmware and potentially overwriting settings within the image's address range.

If the port is missing or the automatic reset fails, hold the side Reset button until the green LED lights. Release the button and rerun `make upload`.

When multiple USB modem ports are present, use the port reported by macOS for the CoreS3:

```sh
ls /dev/cu.usbmodem*
make upload PORT=/dev/cu.usbmodem1234
```

If the board stays in download mode, briefly press Reset after the upload completes.
