# Linux port handoff

The native GTK 4 and WebKitGTK 6 implementation lives in `linux/`. Work continues on [linux/sidebar](https://github.com/Mr-Rex69/Search-linux/tree/linux/sidebar) from [the Arch port](https://github.com/Mr-Rex69/Search-linux/commit/626754cc349fc7fba2cbec141ab138c846a1d2f7). The comparison point is [Search on macOS at 92ae8df](https://github.com/driceroland/Search/tree/92ae8dfb771c00b4b7eb3764d0001888b1a53f38). Recheck its README, release notes and Swift tests when adopting a newer reference. The root build scripts are for macOS.

## Running and checking changes

- Follow [the Linux README](README.md). For a lightweight build use `meson compile -C build-linux -j1` and `meson test -C build-linux --num-processes 1 --print-errorlogs`.
- The Arch CI job compiles with warnings as errors, exercises GTK under Xvfb and packages the checked-out sources. The Ubuntu job runs the actual WebKit browser in a temporary profile on a virtual display. The job grants its test binary the namespace permission needed by WebKit's sandbox. No machine-wide user namespace setting is changed.
- Run `meson test -C build-linux --suite webkit --print-errorlogs` with a working display and WebKit sandbox to exercise the real window. Headless runs without a display skip GTK and browser tests. Do not treat a skip as a pass.
- For manual Wayland checks use a fresh, disposable profile and the native extension directory. Do not point tests at an existing profile. Check the blank window, an existing session, narrow and wide layouts, light and dark appearances, popovers, menus, keyboard-only navigation, a real download and an actual sign-in prompt. CI uses local fixtures and does not verify external sites or desktop portals.

## Feature map

| Upstream area | Linux implementation | Remaining work |
| --- | --- | --- |
| Side, TabBar, Pins | Resizable left and right sidebars, top tabs, icons-only mode, folding, favicons, letter pins, tab menus, audio indicators, dragging, saved layout and named groups | Finer layout and hover behavior, multi-select, more pin controls |
| Session, Tab, TabSwitcher | Multiple windows with shared profile services, on-demand views, cached titles, pin and group restoration, in-memory reopen, duplicate, local tab search, recent order, configurable idle sleep, edit and media checks, wake with back/forward history and scroll | Thumbnails, memory pressure response and session crash recovery |
| Address, Omnibox, History | Local completion by title or URL, empty and local-file inputs, LAN, IPv6, international names, eight search providers, custom URL templates, optional online suggestions, paste and go, site card and print support | Search shortcuts and history import |
| Split, Spaces, Little, Peek | Two to four resizable panes backed by real tabs, focus tracking, separate without reload, spaces with optional shared sign-ins and distinct download folders, removal across windows, tab moves and site rules for new links, nested Shift-click previews with promotion to a tab | Persistent splits, export and import, and small windows |
| Design, HomeTheme, HomeTiles | Blank by default, optional search field, solid color, gradients, local photos and editable tiles backed by Home bookmarks | Field transparency, finer layout and optional darkening of pages without a dark appearance |
| Shield, Curtain, Reading | Native tracker filter with host exceptions, limited ABP, isolated element picker, saved rules per host and reader window | Position and resize tools, reading controls and broader filter support |
| Downloads, Bookmarks | Searchable download history, per-tab private records in memory, reveal, retry, cancel, removal, bookmark folders and HTML import/export | Queues, history export and browser-to-browser migration |
| Profiles, Vault, Forms | Profile-specific data and Secret Service, manual fill, separate ephemeral private sessions | Capture and successful-sign-in detection, broader import support and safe handling of OS-specific APIs |
| Extensions, ExtensionShims | Unpacked and ZIP installs, isolated content scripts, subset of storage and tabs APIs, persistent MV2 scripts and popup windows | Permission coverage, reply routing, service worker lifecycle, action buttons and verified store packages |
| Settings, Shortcuts | Searchable categories, startup, GTK appearance, gestures, saved history, shortcut recording and conflict checks | More mouse controls, profile tools and settings import/export |
| Platform services | GTK launch integration, desktop files, Arch packages and CI | Other distributions, system integration and Linux equivalents for Apple-only functionality |

This list reports concrete features, not a percentage. Native iCloud and Apple Keychain services require separate platform decisions. Never claim a private, signed, or synchronized operation is supported without tests for its boundaries.

## Code entry points

- `src/main.c` owns the application, browser tab shells, view creation, navigation and managers. A notebook page owns its tab record. The WebKit view can be absent until selection. Never assume that a notebook page is itself a WebKit view. A separate GTK stack owns the awake views. The split tree in `src/split_view.c` reparents the existing views during layout changes.
- `src/tab_session.c` reads and writes the parallel lists in the existing INI file. It strips private tabs and remaps selection when ordering pins. The closed stack is in memory. The first window uses the original session group. Additional windows save their own lists and active space. The first Browser owns profile services until shutdown, even if its own window closes earlier.
- `src/site_card.c` renders site controls. `src/element_rules.c` and `src/curtain.c` apply per-host element styles. The picker in `resources/element-picker.js` runs in a separate WebKit script world. Private choices use a disposable key file per tab.
- `src/home_page.c` draws a GTK overlay for new tabs. Settings live in `src/home_settings.c` and the filtered, editable bookmark list lives in `src/home_tiles.c`. Test images use only fixture names.
- `src/downloads.c` owns WebKit transfers, progress and the downloads window. The browser supplies the originating space and private tab ID. History cleanup leaves saved files on disk.
- `src/tab_sleep.c` guards edited pages and media, checks paused audio timing and restores navigation. The timer in `main.c` probes at most one eligible tab per tick. A sleeping view detaches from the same stack as a closed view.
- `src/spaces.c` persists ordered space identities per profile. `src/space_panel.c` handles switching and editing. Space transfer and routing dialogs live in `src/space_tools.c`. A transfer across stores discards any WebKit snapshot before reloading. The browser parks tabs by hiding notebook pages and lazily creates one WebKit session per isolated space. Personal uses the profile session. Removing it promotes the next home without changing the store that home uses. WebKit cleans removed isolated stores one at a time after saving the session, with a retry at launch.
- `src/link_preview.c` displays a stack of temporary pages. Each has a hidden notebook shell, is excluded from tab lookup and persistence, and lives in the preview stack until kept. Closing the parent disposes of its previews.
- `src/links.c` handles modified clicks and link context actions. Pop-ups use WebKit’s related view and wait for `ready-to-show`. CI exercises pointer events on an isolated Xvfb server. The production executable has no XTest dependency.
- `src/preferences.c` applies a validated batch of settings. `src/shortcuts.c` holds action names, default shortcuts and conflict checks. `src/engine_suggest.c` handles optional online results. Tests use a loopback fixture, never a public provider.
- `src/tab_sidebar.c` renders regular rows and pins. `src/omnibox.c` handles the address and recent-tab overlay. Ranking, privacy filtering and history titles are in `src/suggestions.c`. Address interpretation lives in `src/address.c`.
- `tests/browser_tests.c` exercises the actual application callbacks in a test-only translation unit. App and test share the `browser_sources` list and `browser_resources` bundle in Meson. Put new modules there. Keep fixture pages local and free of personal data.
