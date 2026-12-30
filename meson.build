project(
    'comicpress',
    'cpp',
    version: '1.3.0',
    license: 'GPL-3.0-or-later',
    license_files: 'Licence.txt',
    default_options: ['warning_level=3', 'werror=true', 'cpp_std=c++26'],
)

cpp = meson.get_compiler('cpp')

# The code relies on `std::filesystem::path::string()` returning UTF-8. On
# Windows, only libstdc++ does that.
if host_machine.system() == 'windows'
    if cpp.get_define('__GLIBCXX__', prefix: '#include <string>') == ''
        error(
            'Building on Windows requires libstdc++. Use the MSYS2 UCRT64 '
            + 'environment, as described in the Readme.',
        )
    endif
endif

if get_option('buildtype') == 'release'
    add_project_arguments('-flto', language: 'cpp')
    add_project_link_arguments('-flto', language: 'cpp')
endif

if cpp.get_id() == 'clang'
    add_project_arguments(['-Xclang', '-fno-pch-timestamp'], language: 'cpp')
endif

vips_dep = dependency('vips-cpp')
qt6_dep = dependency('qt6', modules: ['Widgets'])
qt6_core_dep = dependency('qt6', modules: ['Core'])
libarchive_dep = dependency('libarchive')
icu_dep = dependency('icu-uc')

pdfium_opt = get_option('pdfium')
pdfium_dep = dependency('', required: false)

if pdfium_opt.allowed()
    pdfium_dep = dependency('pdfium', required: false)
    if not pdfium_dep.found()
        pdfium_dep = cpp.find_library('pdfium', required: false)
    endif
endif

if pdfium_dep.found()
    add_project_arguments('-DPDF_ENABLED', language: 'cpp')
elif pdfium_opt.enabled()
    error(
        'PDFium support was explicitly enabled but the library was not found.',
    )
endif

qt6 = import('qt6')
# Compiled into the executable rather than the GUI library: the linker would
# drop the resource registration from a static library, since nothing
# references it.
qt_resource_files = qt6.preprocess(qresources: 'data/comicpress.qrc')

winsparkle_dep = dependency('', required: false)

if host_machine.system() == 'windows'
    winsparkle_dep = cpp.find_library('WinSparkle', required: true)

    windows = import('windows')

    # Takes four comma-separated fields. The project version is x.y.z, so the
    # last field is always zero.
    version_comma = ','.join(meson.project_version().split('.')) +  ',0'

    comicpress_rc = configure_file(
        input: 'packaging/windows/comicpress.rc.in',
        output: 'comicpress.rc',
        configuration: {
            'VERSION_COMMA': version_comma,
            'VERSION_STRING': meson.project_version(),
        },
    )

    windows_resources = windows.compile_resources(
        comicpress_rc,
        include_directories: include_directories('packaging/windows'),
        depend_files: files('packaging/windows/comicpress.ico'),
    )
else
    windows_resources = []
endif

subdir('src/io')
subdir('src/conversion')
subdir('src/worker')
subdir('src/gui')

executable(
    'comicpress',
    'src/main.cpp',
    qt_resource_files,
    windows_resources,
    dependencies: [gui_dep, worker_dep, winsparkle_dep],
    win_subsystem: 'windows', # prevents the console from opening on Windows
    install: true,
)

gtest_dep = dependency('gtest', main: true, required: get_option('tests'))
if gtest_dep.found()
    subdir('tests')
endif

install_data(
    'data/io.github.amarz45.Comicpress.metainfo.xml',
    install_dir: get_option('datadir') / 'metainfo',
)

install_data(
    'data/io.github.amarz45.Comicpress.desktop',
    install_dir: get_option('datadir') / 'applications',
)

install_data(
    'data/io.github.amarz45.Comicpress.svg',
    install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps',
)
