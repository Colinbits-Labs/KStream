# KStream

A native KDE Gmail client that talks to the Gmail REST API (never IMAP), modelled
on Mimestream's UI/UX. It should be indistinguishable from a first-party KDE app:
follows the Plasma theme, icons, global menu, shortcut editor and command bar,
like Dolphin or System Settings.

The owner is a Go developer, not a C++ one: explain non-obvious C++/Qt choices
in commit bodies, and prefer the boring, idiomatic KDE way over clever code.

## Stack

- C++23, CMake + Extra CMake Modules (ECM), Ninja, `CMakePresets.json`.
- Qt 6 Widgets + KDE Frameworks 6. **Not** Kirigami/QML: Kirigami apps cannot use
  the global menu (KDE bug 441029) and the target look is Dolphin.
- KXmlGui for menus/toolbars (`src/ui/kstreamui.rc`, compiled into resources),
  KStandardAction, KHamburgerMenu, KCommandBar (automatic via KXmlGuiWindow),
  KConfig, KNotification, KStatusNotifierItem, KI18n (`i18n()` for every UI string).
- Planned: QCoro (coroutines over QNetworkReply), QtNetworkAuth (Google OAuth),
  QtKeychain (tokens), KMime (address parsing; mimetreeparser for PGP/S-MIME
  later), KIO (opening and saving attachments), KPimTextEdit + KIdentityManagement (composer),
  QtWebEngine (HTML reader). No Akonadi, ever: messagelib/KMail libraries that
  pull in Akonadi are off limits.

## Layout (by domain, not by technical layer)

```
src/mail/    Gmail domain types: Thread, Message, Label ids. No Qt Widgets.
src/demo/    Deterministic demo mailbox (`--demo`, screenshots, tests).
src/gmail/   Account (OAuth sign-in, keyring), REST Client (quota pacing,
             backoff), client credentials.
src/ui/      Main window, models, delegates, reader, kstreamui.rc.
src/sync/    Loading mailboxes and counts on demand; live updates via
             history.list polling.
autotests/   Qt Test, one executable per unit, run by ctest.
```

Everything except `main.cpp` builds into the `kstreamcore` static library so
tests link the real code.

## Domain rules

- Model Gmail faithfully: state is labels. Read/unread is the `UNREAD` label,
  star is `STARRED`, archive removes `INBOX`, trash adds `TRASH`. Mutations go
  through `ThreadListModel::modifyLabels(add, remove)`, mirroring
  `threads.modify`, so the M2 API path drops in behind it.
- Labels belong to messages, as in the API; a thread's labels are the union of
  its messages' labels, and `threads.modify` changes every message.
- Online only: mail is loaded from the Gmail API on demand and nothing is
  cached on disk. A local cache and offline mode are deferred (#8, #13).
- "All Mail" is every thread without `SPAM`/`TRASH`; it is not a label.
- Categories are their `CATEGORY_*` label alone, as in Gmail's sidebar: all
  mail in the category, archived or not. Primary is not listed.

## Modern C++ / Qt rules

- Ownership: QObjects are owned by their Qt parent; everything else by value or
  `std::unique_ptr`. No `new` without a parent; destroy QObjects with
  `deleteLater()`/`qDeleteAll()`, never a bare `delete`.
- Errors: `std::expected<T, Error>`; no exceptions across Qt code.
- Async: QCoro coroutines (`co_await reply`), not nested lambdas. Coroutine
  parameters are taken **by value** (a reference can dangle across
  `co_await`), and a callback that starts a coroutine is a plain lambda
  forwarding to a member coroutine, never a capturing coroutine lambda.
  Fire-and-forget from a slot with `QCoro::connect(task(), this, [] {})`.
  Exceptions are compiled in only because QCoro's promises need them.
- Strings: KDE compiler settings forbid implicit `const char*` → QString. Use
  `using namespace Qt::StringLiterals;` and `u"..."_s`, `i18n()` for UI text.
- Use `Q_SIGNALS`/`Q_SLOTS`/`Q_EMIT` (QT_NO_KEYWORDS), `std::ranges`, `auto`
  where the type is obvious, `[[nodiscard]]` on pure query functions.
- Colours, fonts and metrics come from the palette/style (`QPalette`,
  `QStyle`, `KColorScheme`). Never hardcode colours or use stylesheets: they
  break theme following.
- Icons only via `QIcon::fromTheme()` with freedesktop/Breeze names.
- Every user-visible action is a `QAction` in the `actionCollection()` and in
  `kstreamui.rc`, so it shows up in menus, the shortcut editor and the command
  bar. Gmail single-key shortcuts (c, e, #, j/k, s, g then i, ...) are the
  defaults.
- Comments explain why, never what. No emojis in logs.
- Every source file starts with SPDX headers
  (`SPDX-FileCopyrightText: 2026 Colin Wood`,
  `SPDX-License-Identifier: GPL-3.0-or-later`). Files ported from Mailbox add
  `SPDX-FileCopyrightText: 2026 Yauhen Shulitski` and keep `MIT` as an
  additional `SPDX-License-Identifier` line.
- The repo is public: demo data and tests use fictional names and
  `.example` domains, never real companies or people.

## Workflow: board, backlog, finish first

Work is planned on the GitHub Project board (https://github.com/orgs/Colinbits-Labs/projects/1, project number 1): epics per
milestone, stories as sub-issues with acceptance criteria, 2-week sprints.

- Work one story at a time, from the current sprint's **Ready** column. Move
  it to In Progress when starting. The board's workflows do the rest: a PR
  whose description says `Closes #N` moves the card to In Review, and the
  merge closes the issue and moves it to Done.
- **Finish the current story first.** Anything discovered along the way that
  is not needed for the story's acceptance criteria (a bug elsewhere, a nicer
  UI idea, a refactor, a missing feature) becomes a **backlog issue**, not a
  scope expansion. The owner reviews the backlog later and decides.
- Creating a backlog issue: `gh issue create --repo Colinbits-Labs/KStream` with a
  `type:` label, an `area:` label and the matching milestone (or `Polish`), a
  short why plus an acceptance-criteria checklist. The board adds it to
  Backlog automatically. Mention every issue you filed in your end-of-task
  summary.
- Small fixes that are required for the current story's acceptance criteria
  are part of the story, not backlog items.
- When a story changes what works for a user, update the Status section of
  README.md in the same commit.
- Moving a card: `gh project item-list 1 --owner Colinbits-Labs --format json` gives
  item ids; `gh project item-edit` with the Status field id and option id
  (`gh project field-list 1 --owner Colinbits-Labs --format json`) sets the column.
  Close the issue (`Closes #N` in the commit and PR description) when its
  criteria are met.
- A commit for a story names its issue at the end of the subject, e.g.
  `Load each mailbox from Gmail (#48)`, so `git log --oneline` maps to the
  board. The squash merge appends ` (#NN)` for the PR and cannot be edited
  in the queue, so subjects stay within 44 characters including the issue
  number, which keeps the merged subject within 50.
- `main` is protected by a ruleset: every change lands through a PR that
  passes the `dev`, `asan` and `lint` checks and is squash-merged through
  the merge queue (`gh pr merge <n> --squash` queues it); GitHub deletes the
  branch afterwards. Keep one commit per story so the squash keeps its body.
  CI also runs on `merge_group`, which the queue waits for.

## Google OAuth client

Sign-in uses a Google Cloud "Desktop app" OAuth client (loopback redirect +
PKCE, scope `gmail.modify`). Its id/secret are compiled in from the
`KSTREAM_GOOGLE_CLIENT_ID`/`_SECRET` CMake options; developer builds read
`CLIENT_ID=`/`CLIENT_SECRET=` from an untracked `.env` in the repo root. A
console-downloaded JSON at `~/.config/kstream/google-client.json` (or
`$KSTREAM_GOOGLE_CLIENT_FILE`) overrides both at runtime. Never commit any of
them: Google revokes secrets it finds in public repositories.

## Commands

```sh
cmake --preset dev && cmake --build --preset dev     # debug build
ctest --preset dev                                   # tests (offscreen)
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset lint && cmake --build --preset lint   # clang-tidy on every TU
cmake --build --preset dev --target clang-format     # format
./build/dev/bin/kstream --demo --screenshot /tmp/k.png   # offscreen screenshot
cmake --install build/dev --prefix ~/.local         # once, so notifications find kstream.notifyrc
```

Run the dev build, tests and the lint preset before calling anything done.
Visual changes need a screenshot under Breeze Light and Breeze Dark (point
`XDG_CONFIG_HOME` at a dir whose `kdeglobals` is a copy of
`/usr/share/color-schemes/BreezeDark.colors`, with
`QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=kde`).

## Reference

- License: GPL-3.0-or-later (`LICENSES/`), compatible with the KDE PIM libraries
  we will link (mimetreeparser pulls in GPL libkleo).
- Prior art: github.com/jsnjack/mailbox (Go/GTK, MIT). Its `internal/syncer`,
  `internal/gmailapi` and `internal/emailhtml` are references for M2/M3, not
  specs to port line by line: prefer a clean design. Ported files keep its MIT
  copyright notice.
- Mimestream is the UX reference only: never copy its name, icons or artwork.
- KDE HIG: https://develop.kde.org/hig/

## Milestones

1. Skeleton: three-pane window, menus, toolbar, context menus, shortcuts, demo data.
2. Google sign-in (done), Gmail client calls, per-mailbox loading, paging,
   live updates and new-mail notifications.
3. Secure HTML reader (WebEngine, custom scheme, CSP, proxied images), attachments.
4. Actions: archive/label/star/read/snooze/undo against the API.
5. Compose, reply, forward, drafts.
6. Packaging: PKGBUILD, desktop file, AppStream metadata.
