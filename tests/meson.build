fake_worker = executable(
    'fake_worker',
    'fake_worker.cpp',
    dependencies : [io_dep]
)

conversion_test = executable(
    'conversion_test',
    'conversion_test.cpp',
    dependencies : [conversion_dep, gtest_dep]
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
}

foreach name, deps : tests
    exe = executable(
        name + '_test',
        name + '_test.cpp',
        dependencies : deps + [gtest_dep]
    )
    test(name, exe, protocol : 'gtest')
endforeach
