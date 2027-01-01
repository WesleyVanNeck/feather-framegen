pkgdata = get_option('prefix') / get_option('datadir')
layer_dir = pkgdata / 'vulkan' / 'implicit_layer.d'
libexec = get_option('prefix') / get_option('libexecdir')
layer_lib = shared_module('feather-layer', 'layer.c', '../feather_vk.c', include_directories: ['..', '../common'], gnu_symbol_visibility: 'hidden',
  dependencies: [vkh.partial_dependency(compile_args: true, includes: true), dependency('threads'), m], install: true)
configure_file(input: 'layer.json.in', output: 'feather_layer.json', configuration: { 'lib': get_option('prefix') / get_option('libdir') / 'libfeather-layer.so' }, install_dir: layer_dir)
executable('feather-wm', 'wm.c', dependencies: dependency('x11'), install: true, install_dir: libexec)
configure_file(input: 'feather.py', output: 'feather-framegen', configuration: { 'layers': layer_dir, 'libexec': libexec }, install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
install_data('org.feather.Feather.desktop', install_dir: pkgdata / 'applications')
install_data('org.feather.Feather.svg', install_dir: pkgdata / 'icons' / 'hicolor' / 'scalable' / 'apps')
