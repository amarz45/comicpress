#include "include/worker.hpp"
#include "include/processing.hpp"
#include "task.hpp"

#include <exception>
#include <iostream>
#include <string>

#if defined(PDF_ENABLED)
#include <fpdfview.h>
#endif

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

// This is the main entry point for the worker executable. It reads tasks from
// standard input and prints when it's done to the standard output.
int run_worker(const char *program_name) {
    // Initialize libraries required for processing.
    if (VIPS_INIT(program_name)) {
        vips_error_exit(nullptr);
        return 1;
    }
    vips_concurrency_set(1);
#if defined(PDF_ENABLED)
    FPDF_InitLibrary();
#endif

#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
#endif

    while (const auto task_optional = read_task(std::cin)) {
        const auto &task = task_optional.value();

        const auto logger
            = [](const std::string &msg) { std::cerr << msg << '\n'; };

        try {
            vips::VImage img;
            if (!task.path_in_archive.empty()) {
                img = load_archive_image(task);
            }
            else {
#if defined(PDF_ENABLED)
                img = load_pdf_page(task);
#else
                exit(1);
#endif
            }
            process_input_page(img, task, logger);
        }
        catch (const std::exception &e) {
            logger(
                "Worker error processing task for "
                + task.source_file.stem().string() + ": " + e.what()
            );
#if defined(PDF_ENABLED)
            FPDF_DestroyLibrary();
#endif
            vips_shutdown();
            return 1;
        }

        std::cout << "done\n" << std::flush;
    }

    // Clean up libraries.
#if defined(PDF_ENABLED)
    FPDF_DestroyLibrary();
#endif
    vips_shutdown();

    return 0;
}
