project(
  'search-linux',
  'c',
  version: '0.1.0',
  meson_version: '>=1.2.0',
  default_options: [
    'c_std=c11',
    'warning_level=3',
    'werror=true',
  ],
)

gtk = dependency('gtk4', include_type: 'system', version: '>=4.12')
webkit = dependency('webkitgtk-6.0', include_type: 'system', version: '>=2.42')
secret = dependency('libsecret-1', version: '>=0.20')
soup = dependency('libsoup-3.0', version: '>=3.0')
json_glib = dependency('json-glib-1.0', version: '>=1.6')
archive = dependency('libarchive', version: '>=3.6')

# WebKitGTK native web-process extension module. This API is distinct from
# Chrome/Firefox WebExtensions and executes inside WebKit's web process.
webkit_extension = dependency('webkitgtk-web-process-extension-6.0', include_type: 'system', version: '>=2.42')

extension_dir = join_paths(
  get_option('prefix'),
  get_option('libdir'),
  'search-linux',
  'web-process-extensions',
)

config = configuration_data()
config.set_quoted('SEARCH_LINUX_WEB_PROCESS_EXTENSION_DIR', extension_dir)
configure_file(output: 'config.h', configuration: config)

shared_module(
  'search-linux-web-process-extension',
  'src/web_process_extension.c',
  dependencies: [webkit_extension],
  install: true,
  install_dir: extension_dir,
)

gnome = import('gnome')
browser_resources = gnome.compile_resources(
  'search-resources',
  'resources/search.gresource.xml',
  source_dir: 'resources',
  c_name: 'search_resources',
)
browser_sources = files(
  'src/element_rules.c',
  'src/curtain.c',
  'src/tab_sidebar.c',
  'src/tab_actions.c',
  'src/suggestions.c',
  'src/omnibox.c',
  'src/links.c',
  'src/link_preview.c',
  'src/engine_suggest.c',
  'src/shortcuts.c',
  'src/preferences.c',
  'src/downloads.c',
  'src/site_card.c',
  'src/home_page.c',
  'src/home_settings.c',
  'src/home_tiles.c',
  'src/tab_sleep.c',
  'src/space_panel.c',
  'src/space_tools.c',
  'src/spaces.c',
  'src/split_view.c',
  'src/address.c',
  'src/tab_session.c',
  'src/passwords.c',
  'src/filters.c',
  'src/userscripts.c',
  'src/bookmarks.c',
  'src/extensions.c',
  'src/extensions_runtime.c',
)

executable(
  'search-linux',
  'src/main.c',
  browser_sources,
  browser_resources,
  dependencies: [gtk, webkit, secret, soup, json_glib, archive],
  install: true,
  install_dir: get_option('bindir'),
)

install_data(
  'data/com.mrrex.SearchLinux.desktop',
  install_dir: get_option('datadir') / 'applications',
)

install_data(
  'data/com.mrrex.SearchLinux.metainfo.xml',
  install_dir: get_option('datadir') / 'metainfo',
)


filter_tests = executable(
  'filter-tests',
  'tests/filter_tests.c',
  'src/filters.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0')],
)
test('ABP filter subset parser', filter_tests)

userscript_tests = executable(
  'userscript-tests',
  'tests/userscript_tests.c',
  'src/userscripts.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0')],
)
test('userscript match parser', userscript_tests)

bookmark_tests = executable(
  'bookmark-tests',
  'tests/bookmark_tests.c',
  'src/bookmarks.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0')],
)
test('bookmark HTML import and export', bookmark_tests)

password_tests = executable(
  'password-tests',
  'tests/password_tests.c',
  'src/passwords.c',
  include_directories: include_directories('src'),
  dependencies: [gtk, webkit, secret],
)
test('secure password generation', password_tests)


extension_tests = executable(
  'extension-tests',
  'tests/extension_tests.c',
  'src/extensions.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0'), json_glib],
)
test('WebExtensions manifest validation', extension_tests)

extension_runtime_tests = executable(
  'extension-runtime-tests',
  'tests/extension_runtime_tests.c',
  'src/extensions_runtime.c',
  'src/extensions.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('gio-2.0'), dependency('json-glib-1.0'), archive],
)
test('WebExtensions safe installation', extension_runtime_tests)

tab_session_tests = executable(
  'tab-session-tests',
  'tests/tab_session_tests.c',
  'src/tab_session.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0')],
)
test('Tab session restoration', tab_session_tests)

tab_sidebar_tests = executable(
  'tab-sidebar-tests',
  'tests/tab_sidebar_tests.c',
  'src/tab_sidebar.c',
  'src/tab_actions.c',
  include_directories: include_directories('src'),
  dependencies: [gtk],
)
test('Tab sidebar interactions', tab_sidebar_tests)

# Pointer input is opt-in on a dedicated Xvfb server in CI. Keep X11
# libraries out of the browser and optional for ordinary Wayland builds.
input_deps = []
input_args = []
x11 = dependency('x11', required: false)
xtst = dependency('xtst', required: false)
gtk_x11 = dependency('gtk4-x11', required: false, include_type: 'system')
if x11.found() and xtst.found() and gtk_x11.found()
  input_deps = [x11, xtst, gtk_x11]
  input_args = ['-DSEARCH_X11_INPUT']
endif

browser_tests = executable(
  'browser-tests',
  'tests/browser_tests.c',
  browser_sources,
  browser_resources,
  c_args: input_args,
  dependencies: [gtk, webkit, secret, soup, json_glib, archive] + input_deps,
)
test('Browser window and session', browser_tests,
  suite: 'webkit',
  env: ['SEARCH_LINUX_WEB_PROCESS_EXTENSION_DIR=' + meson.current_build_dir()],
  timeout: 60,
)

address_tests = executable(
  'address-tests',
  'tests/address_tests.c',
  'src/address.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('gio-2.0')],
)
test('Address interpretation', address_tests)

suggestions_tests = executable(
  'suggestions-tests',
  'tests/suggestions_tests.c',
  'src/suggestions.c',
  'src/address.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('gio-2.0')],
)
test('Local suggestions and history', suggestions_tests)

split_view_tests = executable(
  'split-view-tests',
  'tests/split_view_tests.c',
  'src/split_view.c',
  include_directories: include_directories('src'),
  dependencies: [gtk],
)
test('Split pane lifecycle', split_view_tests)

spaces_tests = executable(
  'spaces-tests',
  'tests/spaces_tests.c',
  'src/spaces.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0')],
)
test('Space identities and settings', spaces_tests)

tab_sleep_tests = executable(
  'tab-sleep-tests',
  'tests/tab_sleep_tests.c',
  'src/tab_sleep.c',
  include_directories: include_directories('src'),
  dependencies: [gtk, webkit],
)
test('Tab sleep timing and audio protection', tab_sleep_tests)

home_tiles_tests = executable(
  'home-tiles-tests',
  'tests/home_tiles_tests.c',
  'src/home_tiles.c',
  'src/bookmarks.c',
  'src/address.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('gio-2.0')],
)
test('Home tiles and bookmark integrity', home_tiles_tests)

element_rules_tests = executable(
  'element-rules-tests',
  'tests/element_rules_tests.c',
  'src/element_rules.c',
  'src/address.c',
  include_directories: include_directories('src'),
  dependencies: [dependency('gio-2.0')],
)
test('Hidden elements and site scope', element_rules_tests)

engine_suggest_tests = executable(
  'engine-suggest-tests',
  'tests/engine_suggest_tests.c',
  'src/address.c',
  'src/suggestions.c',
  include_directories: include_directories('src'),
  dependencies: [soup, json_glib, dependency('gio-2.0')],
)
test('Search providers and suggestion privacy', engine_suggest_tests)

shortcuts_tests = executable(
  'shortcuts-tests',
  'tests/shortcuts_tests.c',
  'src/shortcuts.c',
  include_directories: include_directories('src'),
  dependencies: [gtk],
)
test('Keyboard shortcut assignment and conflicts', shortcuts_tests)

downloads_tests = executable(
  'downloads-tests',
  'tests/downloads_tests.c',
  'src/downloads.c',
  'src/address.c',
  include_directories: include_directories('src'),
  dependencies: [gtk, webkit],
)
test('Download history, private scope and destinations', downloads_tests)
