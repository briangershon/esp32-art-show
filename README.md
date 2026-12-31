# M5Stack CoreS3 Hello World

The app shows **Hello, world!** on the built-in display. Touch anywhere on the screen to rotate the greeting 10° clockwise. Lift your finger before touching again.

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
