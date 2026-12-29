#include "fake_worker.hpp"
#include "worker_protocol.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <vips/vips8>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

int main(int, char **) {
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
#endif

    while (const auto task_optional = worker_protocol::read_task(std::cin)) {
        const auto &task = task_optional.value();
        if (task.page.input_image_path_in_archive == fake_worker::CRASH_PAGE) {
            return EXIT_FAILURE;
        }
        const auto base_path = task.document.output_temp_image_dir
                             / task.page.output_image_path_prefix;
        fs::create_directories(task.document.output_temp_image_dir);
        auto file
            = std::ofstream(base_path.string() + fake_worker::OUTPUT_EXTENSION);
        file.close();
        std::cout << worker_protocol::TASK_DONE << '\n' << std::flush;
    }

    return 0;
}
