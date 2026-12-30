fake_worker = executable(
    'fake_worker',
    'fake_worker.cpp',
    dependencies : [io_dep]
)

# On Windows, libstdc++ keeps the terminal functions `std::println` needs in a
# separate library.
stdcxxexp_dep = dependency('', required : false)
if host_machine.system() == 'windows'
    stdcxxexp_dep = cpp.find_library('stdc++exp', required : false)
endif

conversion_test = executable(
    'conversion_test',
    'conversion_test.cpp',
    dependencies : [conversion_dep, gtest_dep, stdcxxexp_dep]
)

test(
    'conversion',
    conversion_test,
    protocol : 'gtest',
    depends : [fake_worker],
    env : { 'FAKE_WORKER_PATH' : fake_worker.full_path() },
)

tests = {
    'worker_protocol' : [io_dep],
    'processing' : [worker_dep],
    'unique_names' : [io_dep]
}

foreach name, deps : tests
    exe = executable(
        name + '_test',
        name + '_test.cpp',
        dependencies : deps + [gtest_dep]
    )
    test(name, exe, protocol : 'gtest')
endforeach
