# foo_out_cast

Native **Google Cast / Chromecast** audio output component (`output_v4`) for **foobar2000** on Windows (32-bit & 64-bit).

Stream lossless audio directly from foobar2000 to Chromecast devices, Google Nest / Home speakers, Android TV / Google TV, and Cast-enabled soundbars (such as Samsung SmartThings soundbars) with zero external runtime dependencies.

## Features

- **Lossless Audio Streaming**:
  - **Automatic mode**: 16-bit uncompressed WAV (PCM) for 16-bit sources, and lossless 24-bit FLAC for high-resolution sources.
  - **Force FLAC**: Always stream lossless FLAC (16-bit & 24-bit).
  - **Force WAV**: Always stream 16-bit PCM WAV.
- **Automatic Multichannel Downmix**: Converts 5.1 and 7.1 surround tracks to stereo on the fly for stereo Cast receivers.
- **Configurable Sample Rate Limiter**: Native (unlimited), 96 kHz max (recommended for Chromecast hardware), or 48 kHz max.
- **Configurable Stream Buffer**: Adjustable stream buffer in milliseconds (`50 ms` to `10000 ms`) to balance seek speed vs. Wi-Fi stability.
- **Real-Time Track Metadata**: Sends track title and artist metadata (`MusicTrackMediaMetadata`) on every track change to Google Home, SmartThings, and Cast displays.
- **Two-Way Volume & Playback Sync**: Hardware/app volume synchronization from foobar2000, Google Home, SmartThings, and physical remotes.
- **Zero External Dependencies**: Uses native Windows Sockets (`Winsock2`), native Windows TLS (`Schannel`), and built-in mDNS device discovery.

## Installation

1. Download **`foo_out_cast-1.1.1.fb2k-component`** from the [Releases](https://github.com/devaser/foo_out_cast) page (supports both **x86 32-bit** and **x64 64-bit** foobar2000).
2. Open **foobar2000** and go to `File -> Preferences -> Components`.
3. Click **Install...** (or drag and drop the `.fb2k-component` file into the window) and click **Apply** to restart foobar2000.
4. Go to `File -> Preferences -> Playback -> Output` and select your Chromecast device (`<Device Name> (Chromecast)`).

## Configuration

Go to `File -> Preferences -> Playback -> Output -> Chromecast Output` to configure:
- **Audio stream format** (Automatic / Force FLAC / Force WAV)
- **Maximum sample rate limit** (Native / Max 96 kHz / Max 48 kHz)
- **Stream buffer length (ms)** (`50` – `10000` ms; lower values give faster seek response)
- **Multichannel downmix** (5.1 / 7.1 to stereo)
- **Track metadata** toggle & manual local network scan

## Building from Source

### Prerequisites
- Windows 10/11
- Visual Studio 2022 with C++ Desktop Development workload
- CMake 3.20 or newer
- [foobar2000 SDK](https://foobar2000.org) extracted into `./foobar2000/`

### Build Steps (x86 & x64)
```cmd
mkdir build32 && cd build32
cmake .. -A Win32
cmake --build . --config Release
cd ..

mkdir build64 && cd build64
cmake .. -A x64
cmake --build . --config Release
cd ..
```

## Support & Discussion

https://hydrogenaudio.org/index.php/topic,130302



## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** - see the [LICENSE](LICENSE) file for details.

Developed by [devaser](https://github.com/devaser).


## ☕ Support

I build and maintain these tools in my free time for free. If this project saved you some time or you find it useful, consider buying me a coffee to help me cover a premium AI subscription so I can keep building and improving tools like this!

<a href="https://www.buymeacoffee.com/devaser" target="_blank"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" style="height: 60px !important;width: 217px !important;" ></a>

foo_out_cast is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. See the [LICENSE] file for the full text.

Third-party components and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

