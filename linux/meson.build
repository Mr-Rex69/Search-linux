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

gtk = dependency('gtk4', version: '>=4.12')
webkit = dependency('webkitgtk-6.0', version: '>=2.42')
secret = dependency('libsecret-1', version: '>=0.20')
soup = dependency('libsoup-3.0', version: '>=3.0')

executable(
  'search-linux',
  'src/main.c',
  'src/passwords.c',
  'src/filters.c',
  'src/userscripts.c',
  'src/bookmarks.c',
  dependencies: [gtk, webkit, secret, soup],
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
