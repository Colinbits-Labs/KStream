# KStream

A native KDE client for Gmail. It talks to the Gmail REST API rather than IMAP, so labels, threads, categories and
search work the way they do in Gmail, and it is built with Qt Widgets and KDE Frameworks so it follows your Plasma
theme, icons, global menu and shortcuts like any other KDE app. The interface is inspired by Mimestream on macOS.

![KStream with Breeze Light](doc/screenshot.png)

## Status

Early development. Google sign-in works (your labels appear), but mail is not downloaded yet. The window, menus,
toolbar, Gmail keyboard shortcuts and label actions can be tried against a built-in demo mailbox with `--demo`.

1. ~~Three-pane window, menus, shortcuts, demo data~~
2. ~~Google sign-in~~, incremental sync, offline cache
3. Sandboxed HTML reader, attachments
4. Archive, label, star, snooze and undo against the API
5. Compose, reply, forward, drafts
6. Packaging

## Building

Requires Qt 6.10+, KDE Frameworks 6, CMake 3.28+, Ninja and a C++23 compiler. On Arch Linux:

```sh
sudo pacman -S cmake ninja extra-cmake-modules qt6-base qt6-networkauth qt6-httpserver qtkeychain-qt6 qcoro \
    kxmlgui kconfigwidgets ki18n kcrash kiconthemes kmime knotifications kwindowsystem
cmake --preset dev && cmake --build --preset dev
ctest --preset dev
./build/dev/bin/kstream --demo
```

### Google sign-in for development

Gmail access needs your own OAuth client until KStream ships one:

1. In the [Google Cloud console](https://console.cloud.google.com/), create a project and enable the **Gmail API**.
2. Under **Google Auth Platform**, configure the consent screen, then either add your account as a **test user** or
   publish the app (an "unverified app" warning is expected).
3. Create an OAuth client of type **Desktop app** and put its id and secret in a `.env` file in the repository root
   (it is git-ignored):

   ```sh
   CLIENT_ID=1234-abc.apps.googleusercontent.com
   CLIENT_SECRET=GOCSPX-...
   ```
4. Re-run `cmake --preset dev`; the client is compiled into that build.

## License

GPL-3.0-or-later. See [LICENSES](LICENSES/).
