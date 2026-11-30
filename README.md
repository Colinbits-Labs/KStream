# KStream

A native KDE client for Gmail. It talks to the Gmail REST API rather than IMAP, so labels, threads, categories and
search work the way they do in Gmail, and it is built with Qt Widgets and KDE Frameworks so it follows your Plasma
theme, icons, global menu and shortcuts like any other KDE app. The interface is inspired by Mimestream on macOS.

![KStream with Breeze Light](doc/screenshot.png)

## Status

Early development. The window, menus, toolbar, Gmail keyboard shortcuts and label actions work against a built-in
demo mailbox; there is no Gmail account support yet.

1. ~~Three-pane window, menus, shortcuts, demo data~~
2. Google sign-in, incremental sync, offline cache
3. Sandboxed HTML reader, attachments
4. Archive, label, star, snooze and undo against the API
5. Compose, reply, forward, drafts
6. Packaging

## Building

Requires Qt 6.10+, KDE Frameworks 6, CMake 3.28+, Ninja and a C++23 compiler. On Arch Linux:

```sh
sudo pacman -S cmake ninja extra-cmake-modules qt6-base kxmlgui kconfigwidgets ki18n kcrash kiconthemes
cmake --preset dev && cmake --build --preset dev
ctest --preset dev
./build/dev/bin/kstream
```

## License

GPL-3.0-or-later. See [LICENSES](LICENSES/).
