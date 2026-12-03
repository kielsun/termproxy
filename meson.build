project('termproxy', 'c',
  version: '0.2.0',
  meson_version: '>=1.3.0',
  default_options: ['c_std=c17', 'warning_level=3', 'force_fallback_for=libuv'],
)

cc = meson.get_compiler('c')
platform = host_machine.system()
if platform == 'windows'
  if cc.get_id() != 'clang-cl'
    error('Windows requires upstream LLVM clang-cl and the Windows SDK. Use toolchains/windows-clang-cl.ini.')
  endif
elif cc.get_id() != 'clang'
  error('Use Clang to build termproxy. See toolchains/clang.ini.')
endif

libuv = dependency('libuv', version: '>=1.44', static: true,
  fallback: ['libuv', 'libuv_dep'],
  default_options: [
    'default_library=static',
    'build_tests=false',
    'build_benchmarks=false',
    'warning_level=1',
  ],
)
deps = [libuv]
flags = []

if platform == 'windows'
  deps += [cc.find_library('winhttp'), cc.find_library('iphlpapi'), cc.find_library('ws2_32')]
  flags += ['-D_WIN32_WINNT=0x0A00']
else
  flags += ['-D_POSIX_C_SOURCE=200809L']
  if platform == 'darwin'
    deps += [dependency('appleframeworks', modules: ['SystemConfiguration', 'CoreFoundation'])]
    flags += ['-D_DARWIN_C_SOURCE']
  endif
endif

executable('termproxy',
  'src/main.c',
  'src/session.c',
  'src/platform.c',
  'src/proxy.c',
  'src/discover.c',
  'src/probe.c',
  'src/tui.c',
  c_args: flags,
  dependencies: deps,
  install: true,
)
