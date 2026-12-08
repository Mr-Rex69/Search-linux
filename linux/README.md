# Search for Linux

A Linux-native rewrite of Search, targeting Arch Linux distributions first (CachyOS included) and Wayland compositors such as Hyprland.

This is a separate implementation, not a compatibility layer around the macOS SwiftUI/AppKit application. The macOS sources remain untouched. The Linux application uses GTK 4 and WebKitGTK 6.

## Current status

**Early foundation / not feature complete.** The native browser shell now includes WebKitGTK rendering, address/search, back/forward/reload, closable tabs, tab titles, keyboard shortcuts, local session restoration, persistent bookmarks, and a history viewer. Advanced browser features remain in progress.

## Dependencies (Arch Linux / CachyOS)

```sh
sudo pacman -S --needed base-devel meson ninja pkgconf gtk4 webkitgtk-6.0
```

## Build and run

From the repository root:

```sh
meson setup build-linux linux
meson compile -C build-linux
meson test -C build-linux --print-errorlogs
./build-linux/search-linux
```

## Hyprland / Wayland

The app uses GTK's native Wayland backend when available. Run it normally in a Hyprland session. For diagnostics:

```sh
GDK_BACKEND=wayland ./build-linux/search-linux
```

Use XWayland only as a troubleshooting fallback:

```sh
GDK_BACKEND=x11 ./build-linux/search-linux
```

File chooser, clipboard, and other desktop integration will use GTK/GIO and XDG desktop portals where supported.

## Planned milestones

1. Native GTK4 + WebKitGTK browser shell (current).
2. Persistent tabs, pinned tabs, session restore, bookmarks and history (basic session/bookmark/history foundations are implemented).
3. Stronger network-level content filtering, filter-list subscriptions, and persistent per-site element hiding.
4. Reader view and a basic downloads window are implemented; picture-in-picture and split view remain planned.
5. Secret Service password storage and import/export.
6. Extension support investigation against WebKitGTK's supported extension APIs.
7. Arch packaging, Flatpak packaging, accessibility and automated tests.

Some macOS-specific services do not have direct Linux equivalents. iCloud sync, Handoff, Apple passkeys/keychain integration and Apple's WebKit extension engine will not be copied; Linux-native alternatives will be evaluated separately.

## Privacy

The Linux implementation should keep browsing data local by default. No analytics, telemetry, or remote account service is planned.
