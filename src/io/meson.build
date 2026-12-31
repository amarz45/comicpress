# Common code shared by the GUI and the worker.
io_lib = static_library(
    'io',
    'archive.cpp',
    'worker_protocol.cpp',
    'unique_names.cpp',
    'reading_order.cpp',
    dependencies : [vips_dep, libarchive_dep, icu_dep, qt6_core_dep],
)

io_dep = declare_dependency(
    link_with : io_lib,
    include_directories : include_directories('include'),
    dependencies : [vips_dep, libarchive_dep],
)
