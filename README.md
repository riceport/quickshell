<p align="center">
  <img src="https://raw.githubusercontent.com/riceport/riceport/main/assets/riceport-tile-black.svg" alt="Riceport" width="110">
</p>

# Quickshell for Riceport

[Quickshell](https://quickshell.outfoxxed.me) with a native Windows backend, used by [Riceport](https://github.com/riceport/riceport) to run Linux Quickshell rices on Windows 10 and 11.

This is a fork of nunreasonable's [Quickshell for Windows](https://github.com/nunreasonable/quickshell-windows) ([nunreasonable/quickshell](https://github.com/nunreasonable/quickshell), branch `windows`), which adds the Windows backend to upstream Quickshell: panels as AppBars, input masks from a low-level mouse hook, global shortcuts from `RegisterHotKey` and a keyboard hook, and a `Quickshell.Hyprland` module backed by a window tracker and Windows' virtual desktops. Modules keep their Linux names, so the same config runs on both systems.

On top of that, Riceport works on window management that behaves like Hyprland's (`src/windows`): dwindle, master and scrolling layouts with Hyprland's animations, floating windows that stay where Hyprland keeps them, `focus_on_activate`, and windows that float centered when they can't fit their tile.

> [!WARNING]
> This is an **unofficial** fork. It isn't made or supported by the Quickshell developers or by
> nunreasonable, so please don't take its problems to their repos: open an issue in
> [riceport/riceport](https://github.com/riceport/riceport/issues) instead.

## Building on Windows

Riceport builds it with MSVC (Visual Studio 2022 Build Tools), CMake, Ninja, Qt 6.11.2 (`msvc2022_64`) and [CLI11](https://github.com/CLIUtils/CLI11). See [BUILD.md](BUILD.md) for the CMake options.

## Credits

- [@outfoxxed](https://github.com/outfoxxed) and the contributors of [Quickshell](https://quickshell.outfoxxed.me)
- [@nunreasonable](https://github.com/nunreasonable) for the Windows backend
- The full history of both is kept in this repo

## License

Licensed under the GNU LGPL 3, like Quickshell. See [LICENSE](LICENSE) and [LICENSE-GPL](LICENSE-GPL).

---

## Upstream Quickshell

See the [website](https://quickshell.outfoxxed.me) for more information
and installation instructions.

The upstream repo is hosted at:
- https://git.outfoxxed.me/quickshell/quickshell
- https://github.com/quickshell-mirror/quickshell

### Contributing / Development
- [HACKING.md](HACKING.md) - Development instructions and policy.
- [CONTRIBUTING.md](CONTRIBUTING.md) - Contribution policy.
- [BUILD.md](BUILD.md) - Packaging and build instructions.

<sub>
Unless you explicitly state otherwise, any contribution submitted
for inclusion shall be licensed as above, without any additional
terms or conditions.
</sub>
