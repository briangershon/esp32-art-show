# M5Stack CoreS3 Art Slideshow

<img src="esp32-art-show.jpg" alt="CoreS3 SE displaying The Great Wave by Katsushika Hokusai, with the title and artist above the artwork" width="400">

The CoreS3 SE downloads a curated selection of public-domain artwork from the Art Institute of Chicago. It changes artwork every minute. Tap the display or use **Next artwork** on your phone to advance sooner. After the last artwork, the slideshow loops back to the first.

The device beeps once at startup. Each artwork fills the display, with the title and artist visible at the top throughout the slide. The footer shows the IP address for the first four seconds of each slide. A CoreS3 SE without a battery shows **No battery** in the footer.

On battery power, the display dims to half its normal brightness and shows still images. The footer shows the battery percentage and checks it every five seconds. When USB power returns, the percentage disappears and the normal brightness and pan-and-zoom animation resume. Touch and phone controls work in both modes.

After 10 continuous minutes on battery, the CoreS3 SE plays a short descending chime and enters deep sleep. Tap the screen or press Reset to wake it and restart the countdown if it is still on battery.

The slideshow saves its position on both USB and battery power. After a manual power-off, reset, or wake from deep sleep, it starts a fresh one-minute interval on the last displayed artwork if that artwork is still cached.

The slideshow includes 40 artworks. On the first run, the CoreS3 needs internet access to download the museum’s 400-pixel-wide JPEGs. Playback starts as soon as the first artwork is ready. The JPEGs total about 2.3 MiB and are saved to built-in flash. After a reboot, saved artwork plays without Wi-Fi. When the device reconnects, it can download missing or damaged entries.

## Phone controls

1. Add your home Wi-Fi credentials as described below, then build and upload the firmware.
2. On a phone or computer connected to the same home network, enter `http://` followed by the IP address shown on the CoreS3 when a slide begins. Tap the CoreS3 if you need to see the address again.
3. Use **Next artwork** to advance. The page shows the current work's title, artist, and museum link.

Anyone who can reach the page on your home network can advance the slideshow.

## Home Wi-Fi configuration

Create `src/wifi_config.local.h` with the name and password of your home network. The CoreS3 SE connects over 2.4 GHz.

```cpp
#pragma once

constexpr char wifiSsid[] = "Your Wi-Fi name";
constexpr char wifiPassword[] = "Your Wi-Fi password";
```

Git ignores this file. Keep the configured firmware image private because it contains the credentials. A build without the file displays **Wi-Fi not configured**.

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

## License

[MIT](LICENSE)
