#include "include/worker.hpp"
#include "include/processing.hpp"
#include "task.hpp"
#include "worker_protocol.hpp"

#include <clocale>
#include <cstddef>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

#if defined(PDF_ENABLED)
#include <fpdfview.h>
#endif

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#else
#include <langinfo.h>
#endif

static void set_utf8_locale_on_non_windows_platforms() {
#if !defined(_WIN32)
    std::setlocale(LC_CTYPE, "");
    const auto encoding = std::string(nl_langinfo(CODESET));
    if (encoding == "UTF-8") {
        return;
    }
#if defined(__APPLE__)
    const auto fallback_locale = "UTF-8";
#else
    const auto fallback_locale = "C.UTF-8";
#endif
    if (std::setlocale(LC_CTYPE, fallback_locale) == nullptr) {
        std::cerr << "Warning: failed to set a UTF-8 locale. Pages in CBZ and "
                     "CBR files will fail if their names can't be converted to "
                  << encoding << ".\n";
    }
#endif
}

// This is the main entry point for the worker executable. It reads tasks
// from standard input and prints when it's done to the standard output.
int run_worker(const char *program_name) {
    // On Windows, libarchive converts archive bytes to UTF-16 after reading. On
    // Linux and macOS, it uses the locale's encoding instead.
    set_utf8_locale_on_non_windows_platforms();

    // Initialize libraries required for processing.
    if (VIPS_INIT(program_name)) {
        vips_error_exit(nullptr);
        return 1;
    }
    vips_concurrency_set(1);
    vips_cache_set_max(0);
#if defined(PDF_ENABLED)
    FPDF_InitLibrary();
#endif

#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
#endif

    auto img_buffer = std::vector<std::byte>{};

    while (const auto task_optional = worker_protocol::read_task(std::cin)) {
        const auto &task = task_optional.value();

        const auto logger
            = [](const std::string &msg) { std::cerr << msg << '\n'; };

        try {
            vips::VImage img;
            if (!task.page.input_image_path_in_archive.empty()) {
                img_buffer.clear();
                img = load_archive_image(task, img_buffer);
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
                + task.document.input_file.stem().string() + ": " + e.what()
            );
#if defined(PDF_ENABLED)
            FPDF_DestroyLibrary();
#endif
            vips_shutdown();
            return 1;
        }

        std::cout << worker_protocol::TASK_DONE << '\n' << std::flush;
    }

    // Clean up libraries.
#if defined(PDF_ENABLED)
    FPDF_DestroyLibrary();
#endif
    vips_shutdown();

    return 0;
}
