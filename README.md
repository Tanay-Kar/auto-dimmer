<h1 align="center">
  <br>
  <img src="assets/logo.svg" width="160" alt="" align="middle">
  <br>
  Auto Dimmer
  <br><br><br>
</h1>

<p align="center">
  <b>Bright page, dimmer screen. Dark page, brighter screen.</b><br>
  <sub>Windows only for now</sub>
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/Code%20License-MIT-green.svg" alt="Code: MIT"></a>
  <a href="assets/LICENSE"><img src="https://img.shields.io/badge/Assets-All%20Rights%20Reserved-lightgrey.svg" alt="Assets: all rights reserved"></a>
</p>

## Features

- Follows what’s on screen, with a curve you can edit
- Learns from your manual brightness changes
- Modern and minimal UI
- Ctrl+Alt+D to pause and resume
- Lives in the tray and can start with Windows

## Build

Windows, with CMake, Ninja and MinGW-w64 GCC.

```bash
cmake -B build -G Ninja
cmake --build build
```

## Limits

Built-in laptop display only. It pauses when HDR is on.

## License

Code is [MIT](LICENSE). The logo, icons and other assets are [all rights reserved](assets/LICENSE).