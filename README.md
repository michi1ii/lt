# lt - simple Wayland terminal
<img width="256" height="256" alt="logo" src="https://github.com/user-attachments/assets/f46a8ce1-29f8-49ea-92a0-6e69148d182a" />

### [HIGHLY VIBECODED]

lt is a minimal Wayland terminal emulator forked from suckless `st`, targeting `dwl` and other wlroots-based compositors. It uses native Wayland protocols (`wl_compositor`, `wl_shm`, `wl_seat`, `xdg_shell`, and optional `xdg_decoration` and `wl_data_device_manager`) with no X11 dependency.

## Requirements

To build `lt`, you need a C99 compiler, POSIX `make`, `pkg-config`, `wayland-scanner`, Linux input headers, `wayland-protocols`, and development headers for:

- `wayland-client`
- `libxkbcommon`
- `pixman-1`
- `fontconfig`
- `freetype2`

Installing the terminfo entry during `make install` also requires `tic` (usually provided by `ncurses`). Note that `wlroots` itself is only needed by the compositor (such as `dwl`), not to build or run `lt`.

On Void Linux:

```sh
xbps-install -S base-devel pkg-config wayland-devel wayland-protocols \
    libxkbcommon-devel pixman-devel fontconfig-devel freetype-devel \
    linux-headers ncurses
```

## Installation

Edit `config.mk` to match your local setup (`lt` installs into `/usr/local` by default).

Build and install `lt` (as root or with `doas`/`sudo`):

```sh
make clean install
```

## Configuration

`lt` is configured at compile time through `config.h`. Running `make` copies `config.def.h` to `config.h` if it does not exist yet. Edit `config.h` and rebuild with `make clean install` to apply changes.

## Usage

```sh
lt [-aiv] [-c class] [-f font] [-n name] [-o iofile] [-T title] [-t title] [-l line] [[-e] command [arguments ...]]
```

See `man 1 lt` after installation for options and default keybindings.

## Credits

- michi1ii on GitHub
- Based on `st` by suckless (see `LICENSE` for original authors and license terms)
