# Search for Linux

A Linux-native rewrite of Search, targeting Arch Linux distributions first (CachyOS included) and Wayland compositors such as Hyprland.

This is a separate implementation, not a compatibility layer around the macOS SwiftUI/AppKit application. The macOS sources remain untouched. The Linux application uses GTK 4 and WebKitGTK 6.

## Tabs and navigation

Tabs open on the left by default. Drag the edge to resize the column. The browser menu has options for a right-hand sidebar, icons only and a persistent address field. Click the magnifier or press **Ctrl+L** to enter an address. Select **Browser menu → Show tabs across the top** for horizontal, draggable tabs. Select **Show tabs in the sidebar** to switch back. Each profile remembers its layout. Drag tabs to reorder them. Drop a sidebar tab on a pin to pin it, on a regular row to unpin it or on the page to join a split.

- **Ctrl+T** and **New tab** focus the address field and respect the new-tab homepage setting. A fresh profile starts with a blank tab.
- **Browser menu → Pin or unpin tab** moves the current tab into or out of the grid above the list. Pins show the site icon or the first letter of the tab label. Hover to see the full label. **Ctrl+W** closes the active tab, including a pin.
- Right-click a tab to pin, reload, duplicate, copy its address, mute, split or close it. Middle-click closes a tab. Bulk close leaves pins alone and stays within regular or private tabs.
- **Ctrl+click** or middle-click a web link for a background tab. **Ctrl+Shift+click** brings it forward. Right-click a link to open it in a private tab or split view. Clicked links and sign-in windows can open new tabs. Unsolicited pop-ups are blocked unless you allow them in Settings.
- **Ctrl+D** duplicates the active tab. **Ctrl+Shift+T** reopens the most recently closed regular tab. Up to 25 are kept in memory until exit. Closing a blank or private tab does not add it to this list.
- Restored tabs keep their titles, groups and pin positions. Only the selected page creates a WebKit view at launch. Selecting a restored page loads it on demand.
- **Ctrl+Shift+N** opens a private tab. Private tabs are marked in the tab list and address field and are excluded from session restore. Each independently opened private tab has an ephemeral network session. A pop-up created by a private page shares its opener’s ephemeral session so sign-ins can work. Private download records stay in memory, while files you download remain on disk.
- The browser menu also contains bookmarks, history, downloads, extensions, profiles, settings and page tools.

## Windows

Press **Ctrl+N** to open a window in the current space. Each window has its own tabs, selected space and recently closed tabs. Windows share profile settings, history, bookmarks, downloads and sign-ins within the same space.

**Ctrl+Shift+W** closes one window. Closing the last window keeps its regular tabs for the next launch. **Ctrl+Q** saves all open windows together and quits Search. Choose **Restore session** in Settings to reopen them. Private tabs and temporary previews are excluded.

## Settings and search

Open **Settings** with **Ctrl+,**. Use **Ctrl+F** there to find a setting across categories. Choose how to start, which tabs to put to sleep and whether to use the system, light or dark GTK appearance. Under **Shortcuts**, click an action’s shortcut and press the new keys. Esc cancels recording. Restore defaults and individual edits take effect when you save.

DuckDuckGo is the default. Google, Bing, Ecosia, Kagi, Brave, Qwant, Startpage and custom search URLs are available. A custom template such as `https://example.org/search?q=%s` receives the escaped search terms in place of %s. A custom provider can also use an optional HTTPS endpoint returning OpenSearch JSON.

**Suggestions from your search engine** is off by default. Turning it on sends eligible address field text to the chosen provider as you type, before you press Enter. The browser skips private tabs, tab searches, addresses, paths, email addresses and some strings that resemble secrets. These checks cannot identify all sensitive text. Suggestions are separate from saving history and showing local matches. Disable either of those independently in Settings.

See [the porting notes](PORTING.md) for current coverage, limitations and testing.

## Split view

Press **Ctrl+Alt+N** to add a blank page alongside the current one. Choose **Add page to split view** in the browser menu for a third or fourth pane. Drag dividers to resize them. Click in a page or use **Ctrl+Alt+Left / Right** to change focus. **Ctrl+W** closes the focused tab. **Ctrl+Alt+N** separates the panes without closing the pages. A window has one split at a time. Splits do not mix regular and private pages. The tabs themselves restore on restart as separate tabs.

## Link previews

**Shift+click** a web link or select **Preview Link** from its context menu. The page opens over the current tab. Press **Esc** or click outside to dismiss it. **Ctrl+Enter** keeps the loaded page as a tab, including edits and scroll position. Shift-click inside a preview to stack another page.

Switching tabs puts a preview away until you return. Closing the parent closes its previews. Unkept preview pages stay out of the saved tab list and local history. Disable Shift-click previews under **Settings → Tabs** to open a foreground tab instead.

## Site controls

Click the selected tab in the sidebar, right-click a tab and choose **Site information**, or press **Ctrl+I**. The site card includes the full address, connection type, sign-in scope, zoom, copy, reload and print controls. **Ctrl+P** opens the print dialog. The options for native content filtering, automatic playback and keeping pages awake apply to the exact host. A private tab keeps these changes in memory and discards them when closed. Changing filtering reloads an idle page. When edits or media are detected, reload manually after saving your work.

## Hide elements

Use **Ctrl+Shift+H** on a website. Point at an element and click to hide it. Use **↑** to target its parent, **↓** to return to the original element, **Enter** to confirm or **Escape** to cancel. **Ctrl+Shift+U** opens the list for this host. Restore a single selector or all of them, or enter a CSS selector by hand. Rules apply to the top-level page. Private tabs keep a separate temporary list.

The picker uses CSS selectors. When a page changes structure, a position-based selector can hide something different. Review the saved elements if a site looks incomplete.

## New tab appearance

A blank page is the default. Choose **Browser menu → New tab appearance** to add a search field, sites or a background. Choose a solid color, a two-color gradient or a local image. Dusk, Sea, Peach, Mint and Mono use the same color pairs and angles as upstream. The image picker stores a scaled PNG copy in the profile so moving the original does not break the background.

**Show sites** reads up to 12 web addresses from the Home bookmark folder. Use **Add site** to save a bookmark or the small menu on a tile to edit, reorder or remove it. Opening this page never contacts the listed sites. Private tabs show read-only tiles with initials. A configured new-tab homepage still takes precedence.

## Sleeping tabs

Idle background pages sleep after 30 minutes by default. Change the delay to 10 minutes, two hours or Never in **Settings**. Right-click a tab to **Keep tab awake**, **Put tab to sleep** or **Wake tab**. A crescent marks a sleeping page. Selecting it loads the page again with its navigation history and scroll position. That recovery state is kept in memory until you close the browser.

The browser skips private tabs, split panes, visible tabs, active transfers, media capture, playing pages and pages where it detects edits. Recently audible pages get at least two hours. Pins in the active space stay awake automatically. Save important work before sleeping a page. Web apps can keep state that the browser cannot detect or restore.

## Spaces

Open **Browser menu → Spaces** to create a space, edit its name, color or downloads folder, or reorder the list. A switcher appears once you have more than one. Use **Ctrl+Alt+1** through **Ctrl+Alt+9** to switch. **Ctrl+1** through **Ctrl+9** still select tabs in the current space.

Personal keeps your previous tabs and sign-ins. A new space uses separate cookies and website storage unless you select **Share profile sign-ins** at creation. Settings, bookmarks, history, passwords, downloads history and extensions are shared within the profile. Use different profiles to separate those. Switching spaces keeps open pages alive and returns you to the last selected page. Each space can send new downloads to a different existing folder.

Right-click a tab and choose **Move to space**. The active tab takes you with it. Moving a background tab keeps you in the current space. Between spaces sharing sign-ins, the page stays loaded. Between separate sign-ins, save your work first. Only the page address and tab preferences move, and the page reloads on selection. A private tab keeps its temporary session.

To route new web links, choose **Open links in spaces** in the space switcher. Enable routing, select a destination, enter a site and choose **Set rule**. Each rule includes subdomains. The most specific rule wins. A matching link opens in a window already showing that space, or switches the current window. A fallback space applies only to web links from other apps. Typed addresses, same-tab links, previews, scripts opening windows and private links keep their current context.

To remove a space, edit it in **Manage spaces**, choose **Remove space** and confirm. This closes all its tabs and pins across windows, forgets its link rules and download records, and asks WebKit to clear its separate website data. Finish or cancel its downloads first. Downloaded files, profile history and shared sign-ins are kept. Removing the home space makes the first remaining space home without changing its sign-ins. At least one space must remain.

## Browser profiles

The default profile keeps the existing `$XDG_DATA_HOME/search-linux` settings and browsing records. Additional isolated profiles can be launched with `SEARCH_LINUX_PROFILE=<name> search-linux`, for example:

```sh
SEARCH_LINUX_PROFILE=work search-linux
SEARCH_LINUX_PROFILE=testing search-linux
```

Profile names are case-insensitive and limited to 1–32 ASCII letters, digits and hyphens, beginning with a letter. Each named profile has separate WebKit cookies, website storage, cache, session, history, bookmarks, settings, download records, content-filter lists and userscripts. Its application identity is separate, so it can run alongside the default profile and other named profiles. The default profile retains the pre-profile data location and default WebKit session to avoid silently abandoning existing browsing data.

The graphical **Profiles** control lists the default and existing named profiles, creates new profiles, opens another browser instance for the selected profile, and can rename or delete an inactive named profile. Renaming moves its browsing-data directory and WebKit cache together and migrates the profile's Secret Service credentials to the new profile attribute. If credential migration fails, the data/cache move is rolled back and the original credentials are retained. The default profile and its legacy keyring entries are never migrated by this operation. Deletion requires typing the exact profile name, moves the WebKit cache and profile data to the desktop Trash, and clears that profile's Secret Service credentials. The default and currently active profiles cannot be renamed or deleted. Close the profile in every other browser window before renaming or deleting it. Switching does not close the current profile. Named profiles use separate Secret Service attributes, so their saved passwords are isolated; the default profile continues using the legacy keyring schema so existing default-profile credentials remain available. If the desktop does not provide a working Trash implementation, deletion reports the error and leaves the profile data intact.

## Dependencies (Arch Linux / CachyOS)

```sh
sudo pacman -S --needed base-devel meson ninja pkgconf gtk4 webkitgtk-6.0 libsecret libsoup3 json-glib libarchive
```

## Build and run

From the repository root:

```sh
meson setup build-linux linux
meson compile -C build-linux -j1
meson test -C build-linux --num-processes 1 --print-errorlogs
./build-linux/search-linux
```

The sidebar and browser interaction tests need a GTK display. Meson skips them when no display is available. The browser test uses a temporary profile and local pages. The session restoration tests run without a display.

The desktop launcher accepts local files and HTTP(S) links. For example, `./build-linux/search-linux https://example.org` opens the address in the active profile.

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

1. Native GTK4 + WebKitGTK browser shell (implemented foundation).
2. Persistent tabs, pinned tabs, session restore, bookmarks and history (search, per-entry removal, clear-all management, bookmark folders with rename/delete safeguards, bookmark URL/title editing, cross-folder moves and manual Up/Down reordering with title preservation, bookmark-preserving deletion, Netscape HTML bookmark import/export, and persistent named tab groups are implemented).
3. Built-in WebKit content-extension filters are compiled and applied. A local-list manager supports import, enable/disable, removal, and startup reload. A restricted ABP parser supports simple domain-block rules (`||domain^` and `||domain^$third-party`). Exceptions, cosmetic rules, other options, and complex ABP syntax are intentionally skipped; full ABP/uBlock compatibility is not claimed. Imported lists can be enabled, disabled, and removed. Remote HTTP(S) lists refresh at startup and cached rules are used if the network is unavailable.
4. Reader view extracts article headings, paragraphs, lists and quotations while removing common page chrome. Browser settings include search-engine, homepage, new-tab and startup-behavior preferences. PDF viewing is delegated to WebKitGTK when supported, with a downloads-manager fallback for unsupported PDF MIME responses. Downloads manager, split view, pinned tabs, ephemeral private tabs, site permission prompts and popup controls are implemented. PiP depends on WebKitGTK and site support and still needs runtime validation.
5. Secret Service password storage is implemented for manual save/retrieve/delete. Automatic credential capture, automatic submission and password import/export remain future work.
6. A preliminary WebExtensions manager can install and remove unpacked extension directories, persist enable/disable selections, display requested API and host permissions, and validate Manifest V2/V3 metadata. Enabled content scripts and styles are injected into matching pages in a named isolated JavaScript world; `matches`, `exclude_matches`, `js`, `css`, and `run_at` are supported, with document-idle currently approximated by document-end. Extensions are installed disabled and are not injected into private tabs. The isolated content-script world exposes `runtime.id`, `runtime.getManifest()`, `runtime.onMessage`/`sendMessage`, and a permission-gated `tabs` subset (`query`, `getCurrent`, `create`, `update`, `remove`, `sendMessage`). Native messaging can dispatch one-way messages to another matching tab in the same extension's isolated world. The tabs subset currently reports normal tabs only and supports a limited query filter; tab IDs are stable for the current browser process only. `storage.local` get/set/remove/clear uses profile-scoped native persistence and `storage.onChanged` notifications within the requesting page. Storage is kept separately per extension under the active profile, with restrictive directory/file permissions and a 5 MiB limit. Native bridge operations enforce declared `storage` and `tabs` permissions. Private tabs do not receive extension scripts or bridge access. This remains a compatibility subset: cross-tab messaging is one-way (no response routing), Manifest V2 `background.scripts` now run in a hidden persistent WebKit context, and content-script `runtime.sendMessage()` is delivered to that background context. This is not an event page and does not implement background HTML pages, MV3 service workers, service-worker lifecycle/suspension, or message response routing. MV2 `browser_action.default_popup` and MV3 `action.default_popup` pages can be opened from the Extensions manager using an "Open popup" control. This is not yet a toolbar action button or a complete action API. Store/CRX installation and complete permission/host-access enforcement remain unimplemented.
7. Arch packaging, Flatpak packaging, accessibility and automated tests.

Some macOS-specific services do not have direct Linux equivalents. iCloud sync, Handoff, Apple passkeys/keychain integration and Apple's WebKit extension engine will not be copied; Linux-native alternatives will be evaluated separately.

## Privacy

The Linux implementation should keep browsing data local by default. No analytics, telemetry, or remote account service is planned.



### Native WebKit extensions

The Linux build compiles and installs a small native WebKit web-process extension module under the application's library directory. This trusted module is distinct from user-installed WebExtensions and is not a Chrome extension runtime. The browser now has an Extensions manager for installing unpacked extension folders, listing installed manifests, persisting enabled/disabled selections, and removing extensions. Installation validates the manifest and copies files into the active profile's extension directory using a staging directory; symlinks, special files, excessive file counts and payloads above 50 MiB are rejected. The manager injects enabled content scripts and styles for declared match patterns in an isolated world and provides a limited `chrome.runtime`/`browser.runtime` shim, profile-scoped `storage.local`, and permission-gated tabs APIs. Cross-tab message delivery is currently one-way. Manifest V2 background script arrays run in a hidden persistent WebKit context; MV3 service workers and background HTML pages are not supported. Popup pages declared through MV2 `browser_action.default_popup` or MV3 `action.default_popup` can be opened from the Extensions manager. This is a basic popup window, not a browser-toolbar action implementation. Store/CRX installation and full host-permission enforcement remain unimplemented. The native WebKit web-process module is loaded before page creation and reports activation over WebKit's process-message channel; it remains a diagnostic integration foundation. WebKitGTK's migration guide warns that this native extension API may be removed in a future release, so it must remain version-checked and may need replacement.

### Userscripts

Userscripts can be imported as local `.js` files and injected at document start or end on matching pages using `// @match` URL metadata, with `// @exclude` patterns taking precedence over matching URLs. Only HTTP and HTTPS patterns with a host and path are accepted; `*://` is expanded to HTTP and HTTPS, and host wildcards are limited to `*` or a leading `*.`. Invalid schemes, credentials, malformed hosts and ports, whitespace, query strings, and fragments are rejected. The userscript manager displays `@name`, `@version`, and `@description` metadata when present, shows the expanded HTTP(S) site-match rules, and supports per-script enable/disable, export, and removal, with enabled state persisted. Importing a script with an already-installed filename is rejected instead of silently overwriting it. Private tabs intentionally do not run imported userscripts. This is a small WebKitGTK userscript facility, not a Chrome extension or full Tampermonkey-compatible runtime. The manager flags unsupported `@grant` APIs and remote `@require` dependencies rather than silently implying compatibility; those APIs and dependency loading are not implemented. Imports are limited to valid UTF-8 JavaScript text up to 2 MiB; malformed or oversized installed scripts are skipped. Reload matching pages after changing script settings.

### Downloads

Open **Downloads** with **Ctrl+Shift+J**. Filter by name, site, path or status. Open a finished file or show it in the file manager. A failed web transfer can be retried in its original space. Retrying starts a new download. Removing one entry or clearing finished matches keeps files and active transfers intact.

Normal downloads keep their source, destination, time, size and completion state in the local profile. An unfinished entry is marked interrupted on restart. A private tab shows only its own downloads and stores no download history in the profile. Files that you save from a private tab remain on disk.

### Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+N / Ctrl+Shift+W / Ctrl+Q | New window, close window or quit all windows |\n| Ctrl+L | Edit the address or search, with local suggestions from open tabs, bookmarks and recent history |
| Ctrl+Shift+V | Paste and go in the current tab |
| Ctrl+F / Ctrl+G / Ctrl+Shift+G | Find in page, next match or previous match |
| Ctrl+Alt+P / Ctrl+Shift+M | Pin or unpin the tab, mute or unmute its audio |
| F11 | Enter or leave fullscreen |
| Ctrl+K | Search the current set of regular or private tabs by title, address or group |
| Ctrl+Tab / Ctrl+Shift+Tab | Cycle through tabs in recent-use order. Release Ctrl to switch, or press Escape to cancel |
| Ctrl+1 through Ctrl+8 / Ctrl+9 | Pick a numbered tab or the last tab |
| Ctrl+Page Up / Ctrl+Page Down | Previous or next tab |
| Alt+Left / Alt+Right | Back or forward |
| Ctrl+S / Ctrl+Shift+S | Hide or show the tab controls, or change their position |
| Ctrl+Shift+B / Ctrl+Y / Ctrl+Shift+J | Add a bookmark, open history or open downloads |
| Ctrl+Shift+R / Ctrl+Shift+P / Ctrl+Shift+H | Reader, picture in picture or hide an element |
| Ctrl+Alt+N / Ctrl+Alt+L / Ctrl+Alt+R | Split view, passwords or reload bypassing cache |
| Ctrl+Shift+C / Ctrl+, | Copy the current address or open settings |

The address field accepts local development servers, international domain names and absolute paths to regular files. Online suggestions require explicit opt-in. Private tabs suggest only other private tabs. Use the arrow keys to choose an item or press Enter without selecting one to use what you typed.
