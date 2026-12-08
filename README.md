# KStream

A native KDE client for Gmail. It talks to the Gmail REST API rather than IMAP, so labels, threads, categories and
search work the way they do in Gmail, and it is built with Qt Widgets and KDE Frameworks so it follows your Plasma
theme, icons, global menu and shortcuts like any other KDE app. The interface is inspired by Mimestream on macOS.

![KStream with Breeze Light](doc/screenshot.png)

## Status

Early development, usable for reading mail. With a Gmail account, KStream:

- signs in with Google and keeps the token in your keyring;
- lists the Inbox, system mailboxes, categories and your labels (nested and coloured, as in Gmail), loading more
  threads as you scroll;
- picks up new mail by polling Gmail and notifies you about new Primary mail;
- shows conversations, with HTML mail in a sandboxed view: no scripts, nothing fetched from the web, and remote
  images only when you allow them for a message, a sender or all mail; plain-text mail has clickable links, and
  the quoted history a reply ends with is folded behind a ••• button;
- lists attachments and downloads one only when you open or save it;
- archives, trashes, reports spam, stars and marks read or unread in Gmail, at once in the window and undone
  with a warning if Gmail refuses; a two-finger swipe on a thread archives it (right) or trashes it (left);
- searches all your mail on Gmail when you press Enter, with Gmail's operators (`from:`, `has:attachment`, `label:`
  and the rest); Escape returns to the mailbox you were in;
- writes and sends new messages in rich or plain text, with spellcheck, and replies, replies to all and forwards
  (with the original's attachments) in the same conversation.

Not there yet: labelling, moving, snoozing and undo (milestone 4); inline images; drafts and attaching your own files
(milestone 5). Mail is loaded on demand and nothing is stored on disk. Everything can be tried without an
account against a built-in demo mailbox with `--demo`.

1. ~~Three-pane window, menus, shortcuts, demo data~~
2. ~~Google sign-in, mailboxes, paging, live updates, notifications~~
3. Sandboxed HTML reader (in progress), attachments
4. Archive, label, star, snooze and undo against the API
5. Compose, reply, forward, drafts
6. Packaging
7. Offline mode: local cache and sync

The [project board](https://github.com/orgs/Colinbits-Labs/projects/1) has the details.

## Building

Requires Qt 6.10+, KDE Frameworks 6, CMake 3.28+, Ninja and a C++23 compiler. On Arch Linux:

```sh
sudo pacman -S cmake ninja extra-cmake-modules qt6-base qt6-networkauth qt6-httpserver qt6-webengine qtkeychain-qt6 qcoro \
    kxmlgui kconfigwidgets ki18n kcrash kdbusaddons kiconthemes kio kmime knotifications kwindowsystem
cmake --preset dev && cmake --build --preset dev
ctest --preset dev
./build/dev/bin/kstream --demo
```

To start KStream from the application launcher and get its notifications, install it into your home directory
(make sure `~/.local/bin` is on your `PATH`):

```sh
cmake --install build/dev --prefix ~/.local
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
