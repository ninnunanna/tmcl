<p align="center">
  <img src="tmcl.png" width="80" alt="TMCL logo" />
</p>
<h1 align="center">Terminal Minecraft Launcher</h1>

> *[中文版](README.zh.md)*

## About

Terminal Minecraft Launcher (TMCL) is a lightweight, TUI-based launcher for Minecraft: Java Edition.
It is written in C, primarily intended for GNU/Linux systems,
and is distributed under the terms of the GNU General Public License version 3 (GPLv3).

### Development Status

TMCL currently supports installing and launching the following game versions:

- **Vanilla** — all release, snapshot, and ancient versions
- **Fabric** — lists the available Loaders for the selected version
- **Forge** — modern 1.13+ and legacy 1.7.10–1.12.2
- **NeoForge** — 1.20.2 and above

TMCL can load, manage, and download mods, resolving and downloading their dependencies, but does not handle shaders, resource packs, modpacks, or automatic OptiFine installation.

#### Other Features

- **Accounts**: Microsoft login (device code flow), offline accounts, LittleSkin and custom Yggdrasil servers (authlib-injector is injected automatically)
- **Mod sources**: CurseForge or Modrinth, with keyword search, filtering by game version / mod loader, enable/disable, and delete
- **Launch configuration**: global or per-version Java path, memory, and JVM arguments; optional per-version saves/mods directories
- **Download source**: official or BMCLAPI mirror

## Installation

### Dependencies

Build dependencies:

- **GCC** (C compiler)
- **ncursesw** — terminal UI library
- **cJSON** — JSON parsing library
- **pthread** — multi-threading

Runtime requirements:

- **curl** — every HTTP request goes through it
- **unzip** — extracts Forge / NeoForge installers
- **Java** — not required by TMCL itself, but needed to run the game; the version depends on the game version, so install it yourself (it can also be set manually on the Config page)

Debian / Ubuntu:

```bash
sudo apt install gcc libncurses-dev libcjson-dev curl unzip
```

Arch Linux:

```bash
sudo pacman -S gcc ncurses cjson curl unzip
```

### Build from source

```bash
git clone https://codeberg.org/ninnu/tmcl.git
cd tmcl
make                        # compile only
sudo make install           # installs to /usr/local/bin/tmcl
sudo make uninstall         # uninstall
```

### Package install (Arch Linux)

The repository ships a `PKGBUILD` for the AUR:

```bash
git clone https://codeberg.org/ninnu/tmcl.git
cd tmcl/packaging/aur/tmcl-git
makepkg -si                 # builds and installs to /usr/bin/tmcl
```

The package is named `tmcl-git`; once it is published you can install it with `yay -S tmcl-git`.
AUR account registration is currently paused, so the AUR submission is pending.

## Usage

- Keys shown in brackets are shortcuts (e.g. `[C]onfig` means press `C` to open the settings page); they are case-sensitive
- Vim-style navigation: `h` / `j` / `k` / `l` to move, `Enter` to confirm, `q` to go back or quit
- `T` / `V` / `C` / `A` jump directly to the Home / Version / Config / Account page, `H` / `L` cycle through pages
- The interface is currently English-only

### Data directory

Configuration and account data are stored in `~/.tmcl/`:

| File | Contents |
|------|----------|
| `tmcl.json` | global configuration |
| `accounts.json` | account list (contains plaintext access tokens; mind the permissions) |
| `authlib-injector.jar` | cached login component for LittleSkin / custom Yggdrasil servers |

## Contributing

- File an issue on [Codeberg](https://codeberg.org/ninnu/tmcl) to report bugs or request features
- Fork the repository and submit a Pull Request

## License

This project is released under **GPLv3**, with the following additional term (per GPLv3 Section 7):

- You may not remove the copyright notices displayed by the program (7(b))

## Disclaimer

We support legitimate copies of the game.
Please abide by Microsoft's EULA and other relevant regulations regarding Minecraft.
The copyright of Minecraft belongs to Mojang Studios and Microsoft.
The software developer assumes no responsibility for any copyright issues arising from the use of TMCL.
Users of TMCL must ensure the legitimacy of their game source themselves.
Users are obligated to ensure that they possess a legitimate account when using TMCL.
All consequences arising from the use of TMCL by the user shall be borne by the user themselves.
Any legal disputes and conflicts involving TMCL have no bearing on the developer,
and neither TMCL nor the developer shall bear any liability.

## Credits & Contact

- Upstream repository: https://codeberg.org/ninnu/tmcl — a star is appreciated if you like TMCL

#### Contributors

Currently the sole contributor to TMCL is ninnu, a free software enthusiast.
When the project started, the author was still a high school student with limited programming experience and not much free time — your understanding is appreciated.
We welcome your participation too.

<p align="center"><i>Buy us a coffee — it means a lot to us</i></p>

#### Contact

- ninnu   &lt;ninnunanna@163.com&gt;
