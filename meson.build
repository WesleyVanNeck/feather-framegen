project('feather', 'c', version: '0.3.0', license: 'MIT', meson_version: '>=0.56', default_options: ['c_std=gnu11', 'warning_level=2', 'buildtype=release'])
pkg = import('pkgconfig')
gles = dependency('glesv2', required: get_option('gles'))
vkh = dependency('vulkan', required: get_option('vulkan'))
m = meson.get_compiler('c').find_library('m', required: false)
if not gles.found() and not vkh.found()
  error('neither OpenGL ES nor Vulkan found: nothing to build')
endif
if gles.found()
  lib = library('feather', 'feather.c', dependencies: gles, version: '0.3.0', install: true)
  install_headers('feather.h')
  pkg.generate(lib, description: 'Light frame generation and upscaling on OpenGL ES')
  feather_dep = declare_dependency(link_with: lib, include_directories: '.', dependencies: gles)
  egl = dependency('egl', required: false)
  if egl.found() and not meson.is_subproject()
    executable('feather-demo', 'demo/demo.c', dependencies: [feather_dep, egl])
    test('feather', executable('feather-test', 'demo/test.c', dependencies: [feather_dep, egl, m]))
  endif
endif
if vkh.found()  # the headers alone: feather_vk.c gets its functions from the caller
  libvk = library('feather-vk', 'feather_vk.c', dependencies: vkh.partial_dependency(compile_args: true, includes: true), version: '0.3.0', install: true)
  install_headers('feather_vk.h')
  pkg.generate(libvk, description: 'Light frame generation and upscaling on Vulkan')
  feather_vk_dep = declare_dependency(link_with: libvk, include_directories: '.')
  if not meson.is_subproject()
    test('feather-vk', executable('feather-test-vk', 'demo/test_vk.c', dependencies: [feather_vk_dep, vkh, m]))
  endif
endif
if not meson.is_subproject()
  test('pace', executable('pace-test', 'tests/pace_test.c', dependencies: m))
endif
if get_option('app')
  subdir('linux')
endif
