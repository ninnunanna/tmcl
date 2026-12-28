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

#### Implemented

- **Installation & launch** — Vanilla, Fabric, Forge (modern 1.13+ and legacy 1.7.10–1.12.2) and NeoForge (1.20.2+)
- **Accounts** — Microsoft login (device code flow), offline accounts, LittleSkin and custom Yggdrasil servers
- **Mods** — search and install from CurseForge or Modrinth, plus mod management; supports dependency and conflict resolution
- **Configuration** — global or per-version Java path (auto-detected or picked manually), memory, and JVM arguments
- **Version maintenance** — `check & complete` repairs missing files; rename, delete

#### Not Implemented

- **Modpacks** — CurseForge / Modrinth modpack import and installation are not supported
- **Shader packs and resource packs** — browsing, downloading and management are not supported
- **OptiFine** — no automatic installation
- **Quilt** — the installer does not support it yet (only available as a mod-filter option)
- **Localization** — the interface is English-only
- **Download progress** — installation and mod downloads show text logs only, without a single-line progress bar
- **File checksums** — downloaded files are checked for existence and ZIP magic only, not against expected SHA1 hashes

## Installation

### Dependencies

Build dependencies:

- **GCC** (C compiler)
- **ncursesw** — TUI library
- **cJSON** — JSON parsing library
- **libcurl** — HTTP client library
- **pthread** — multi-threading

Runtime requirements:

- **unzip** — extracts Forge / NeoForge installers
- **Java** — not required by TMCL itself, but needed to run the game; install it yourself (it can also be set manually on the Config page)

Debian / Ubuntu:

```bash
sudo apt install gcc libncurses-dev libcjson-dev libcurl4-openssl-dev unzip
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

### Microsoft login errors

If Microsoft login fails, TMCL shows a full-screen error page with the
actionable hint plus Microsoft's `error` and `error_description`. Common cases:

- `expired_token` / `bad_verification_code`: the device code expired or was
  entered incorrectly; start the login again from the Account page.
- `authorization_declined`: the authorization request was declined; start again
  and approve it.
- `invalid_grant`: the authorization is no longer valid; start the login again.
- Network errors: check your connection and retry.

These errors mean the login attempt needs to be restarted; they do not ask you
to change your account security settings such as enabling two-factor
authentication.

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
