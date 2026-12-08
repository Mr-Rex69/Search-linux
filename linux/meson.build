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

executable(
  'search-linux',
  'src/main.c',
  dependencies: [gtk, webkit],
  install: true,
  install_dir: get_option('bindir'),
)

install_data(
  'data/com.mrrex.SearchLinux.desktop',
  install_dir: get_option('datadir') / 'applications',
)
