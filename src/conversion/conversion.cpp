#include "include/conversion.hpp"
#include "archive.hpp"
#include "include/output_formats.hpp"
#include "task.hpp"

#include <QCoreApplication>
#include <QObject>
#include <QOverload>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <Qt>
#include <QtTypes>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(PDF_ENABLED)
#include <fpdfview.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <format>
#include <iomanip>
#include <ranges>
#include <sstream>

static bool create_output_dir(fs::path &output_dir) {
    const auto output_parent = output_dir.parent_path();
    auto err_code = std::error_code{};
    if (!output_parent.empty()) {
        fs::create_directories(output_parent, err_code);
        if (err_code) {
            return false;
        }
    }

    const auto output_base_dir = output_dir;
    auto i = 1;
    while (!fs::create_directory(output_dir, err_code)) {
        if (i > 1000 || (err_code && err_code != std::errc::file_exists)) {
            return false;
        }
        output_dir = output_base_dir;
        output_dir += "_" + std::to_string(i);
        i += 1;
    }

    return true;
}

Conversion::Conversion(ConversionRequest request, ConversionListener &listener)
    : request_(std::move(request)), listener_(listener) {
}

Conversion::~Conversion() {
    stop_workers();
    // Silent: this can run while the listener itself is being destroyed.
    if (!temp_dir_.empty()) {
        auto err_code = std::error_code{};
        fs::remove_all(temp_dir_, err_code);
    }
}

void Conversion::start() {
    // Create unique base temp directory for this run
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()
    )
                            .count();
    const auto temp_dir
        = fs::temp_directory_path() / ("comicpress_" + std::to_string(now_ms));

    try {
        fs::create_directories(temp_dir);
        temp_dir_ = temp_dir;
    }
    catch (const std::exception &e) {
        log_error(
            std::format("Failed to create temporary directory: {}", e.what())
        );
        finish();
        return;
    }

    const auto now = std::chrono::system_clock::now();
    auto now_time = std::chrono::system_clock::to_time_t(now);
    const auto local_time = std::localtime(&now_time);
    auto oss = std::ostringstream{};
    oss << std::put_time(local_time, "%Y-%m-%d %H-%M-%S");

    output_path_ = request_.output_dir / oss.str();
    if (!create_output_dir(output_path_)) {
        log_error("Failed to create output directory.");
        finish();
        return;
    }

    discover_tasks();
    if (task_queue_.empty()) {
        log_error("No pages found to process.");
        finish();
        return;
    }

    listener_.started(pages_total_);
    const auto num_workers
        = std::min(request_.num_workers, static_cast<int>(task_queue_.size()));
    for (auto i = 0; i < num_workers; i += 1) {
        auto process = start_worker_process();
        start_next_task(process);
    }
}

void Conversion::cancel() {
    task_queue_ = {};
    stop_workers();
    remove_temp_dir();

    // Clean up empty output dir
    auto err_code = std::error_code{};
    if (fs::is_directory(output_path_, err_code)
        && fs::is_empty(output_path_, err_code)) {
        fs::remove(output_path_, err_code);
    }
}

void Conversion::discover_tasks() {
    for (const auto &source_file : request_.input_files) {
        auto extension = source_file.extension().string();
        std::ranges::transform(extension, extension.begin(), ::tolower);

        // Collected first, so a file that fails partway queues nothing.
        auto tasks = std::vector<PageTask>{};
        try {
            if (extension == ".cbz" || extension == ".cbr") {
                fs::create_directories(temp_dir_ / source_file.stem());

                auto archive
                    = ArchiveReader::open(source_file.string().c_str());
                if (!archive) {
                    log_error(
                        std::format(
                            "Error: failed to read archive '{}'.",
                            source_file.string()
                        )
                    );
                    continue;
                }

                auto page_num = 0;
                while (auto entry = archive->next()) {
                    if (!entry->is_regular_file()) {
                        continue;
                    }

                    auto task = create_task(source_file, page_num);
                    task.path_in_archive = entry->pathname();
                    task.output_base_name = fs::path(task.path_in_archive)
                                                .replace_extension("")
                                                .string();
                    tasks.push_back(std::move(task));

                    page_num += 1;
                }

                if (tasks.empty()) {
                    log_error(
                        std::format(
                            "Archive {} contains no files.",
                            source_file.string()
                        )
                    );
                    continue;
                }
            }
#if defined(PDF_ENABLED)
            else if (extension == ".pdf") {
                const auto doc
                    = FPDF_LoadDocument(source_file.string().c_str(), nullptr);
                if (!doc) {
                    log_error(
                        std::format(
                            "Error: Cannot open PDF document {}. Error code: "
                            "{}",
                            source_file.string(),
                            FPDF_GetLastError()
                        )
                    );
                    continue;
                }

                const auto page_count = FPDF_GetPageCount(doc);
                FPDF_CloseDocument(doc);
                if (page_count == 0) {
                    log_error(
                        std::format(
                            "PDF {} contains no pages.", source_file.string()
                        )
                    );
                    continue;
                }

                fs::create_directories(temp_dir_ / source_file.stem());

                const auto padding_width
                    = static_cast<int>(std::floor(std::log10(page_count))) + 1;
                for (auto i = 0; i < page_count; i += 1) {
                    auto task = create_task(source_file, i);
                    task.output_base_name
                        = QString("%1")
                              .arg(i + 1, padding_width, 10, QChar('0'))
                              .toStdString();
                    tasks.push_back(std::move(task));
                }
            }
#endif
        }
        catch (const std::exception &e) {
            log_error(
                std::format(
                    "Error discovering tasks in {}: {}",
                    source_file.string(),
                    e.what()
                )
            );
            continue;
        }

        const auto page_count = static_cast<int>(tasks.size());
        files_[source_file].pages_total = page_count;
        pages_total_ += page_count;
        for (auto &task : tasks) {
            task_queue_.push(std::move(task));
        }
    }
}

QProcess *Conversion::start_worker_process() {
    auto process = new QProcess{};

    QObject::connect(
        process, &QProcess::readyReadStandardOutput, process, [this, process] {
            process->setReadChannel(QProcess::StandardOutput);
            while (process->canReadLine()) {
                const auto line = process->readLine().trimmed().toStdString();
                if (line == "done") {
                    handle_worker_done_task(process);
                }
            }
        }
    );

    QObject::connect(
        process, &QProcess::readyReadStandardError, process, [this, process] {
            process->setReadChannel(QProcess::StandardError);
            while (process->canReadLine()) {
                listener_.log(process->readLine().trimmed().toStdString());
            }
        }
    );

    QObject::connect(
        process,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        process,
        [this, process](int exit_code) {
            log_error(
                std::format(
                    "Worker process failed or crashed. Exit code: {}", exit_code
                )
            );

            auto node = running_tasks_.extract(process);
            process->deleteLater();

            if (node.empty()) {
                // The worker failed/crashed after having completed its task.
                return;
            }

            count_finished_page(node.mapped());
            if (!task_queue_.empty()) {
                // Skip the failed task and move on to the next one.
                const auto new_process = start_worker_process();
                start_next_task(new_process);
            }
        }
    );

    // Queued: on Windows, `start()` reports a failed launch synchronously, and
    // handling it inline would re-enter `start_next_task` once per queued page.
    QObject::connect(
        process,
        &QProcess::errorOccurred,
        process,
        [this, process](QProcess::ProcessError error) {
            // `finished` handles the cases where the process actually exists.
            if (error != QProcess::FailedToStart) {
                return;
            }
            log_error("Worker process failed to start.");

            running_tasks_.erase(process);
            process->deleteLater();

            stop_workers();
            finish();
        },
        Qt::QueuedConnection
    );

    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("RAYON_NUM_THREADS", "1");
    process->setProcessEnvironment(environment);

    process->start(QCoreApplication::applicationFilePath(), {"worker"});
    return process;
}

PageTask Conversion::create_task(const fs::path &source_file, int page_num) {
    auto task = PageTask{};
    task.source_file = source_file;
    task.output_dir = temp_dir_ / source_file.stem();
    task.page_number = page_num;
    task.processing_settings = request_.processing_settings;
    return task;
}

void Conversion::start_next_task(QProcess *process) {
    if (task_queue_.empty()) {
        std::abort();
    }

    auto task = std::move(task_queue_.front());
    task_queue_.pop();

    // Tasks are queued in page order, so this is the file's first.
    if (task.page_number == 0) {
        listener_.file_started(
            task.source_file, files_[task.source_file].pages_total
        );
    }

    const auto encoded_task = encode_task(task);
    running_tasks_.emplace(process, std::move(task));

    process->write(
        encoded_task.data(), static_cast<qint64>(encoded_task.size())
    );
}

void Conversion::count_finished_page(const PageTask &task) {
    const auto &source = task.source_file;
    auto &file = files_[source];
    file.pages_done += 1;
    pages_done_ += 1;
    listener_.page_finished(source, file.pages_done);

    if (file.pages_done == file.pages_total) {
        create_archive(source);
        listener_.file_finished(source);
    }

    if (pages_done_ == pages_total_) {
        finish();
    }
}

void Conversion::handle_worker_done_task(QProcess *process) {
    const auto node = running_tasks_.extract(process);
    if (node.empty()) {
        return;
    }

    count_finished_page(node.mapped());

    if (!task_queue_.empty()) {
        start_next_task(process);
        return;
    }

    running_tasks_.erase(process);
    std::ignore = process->disconnect();
    QObject::connect(
        process,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        process,
        &QObject::deleteLater
    );
    process->closeWriteChannel();
}

void Conversion::create_archive(const fs::path &source) {
    const auto title = source.stem();
    const auto temp_dir = temp_dir_ / title;
    auto output_filename = source.filename();

    try {
        if (request_.output_format == OutputFormat::EPUB) {
            output_filename.replace_extension(".epub");
            create_epub(
                temp_dir, output_path_ / output_filename, title.generic_string()
            );
        }
        else {
            output_filename.replace_extension(".cbz");
            create_cbz(temp_dir, output_path_ / output_filename);
        }
    }
    catch (const NoImagesError &) {
        log_error(
            std::format(
                "Error: source '{}' does not contain any images.",
                source.string()
            )
        );
        return;
    }
    catch (const ArchiveError &) {
        log_error("Error: failed to create archive.");
        return;
    }
    catch (const std::exception &e) {
        log_error(std::format("Error: {}", e.what()));
        return;
    }

    try {
        fs::remove_all(temp_dir);
    }
    catch (const std::exception &e) {
        log_error(
            std::format(
                "Error cleaning up temp directory {}: {}",
                temp_dir.string(),
                e.what()
            )
        );
    }
}

// Every exit from a run goes through here, so a failure can’t leave the temp
// directory behind.
void Conversion::finish() {
    remove_temp_dir();
    listener_.finished(ok_);
}

void Conversion::stop_workers() {
    for (auto *const process : running_tasks_ | std::views::keys) {
        // A killed process lives on until it exits, which can be after `this`
        // is gone, so it must not call back into it.
        std::ignore = process->disconnect();
        if (process->state() == QProcess::NotRunning) {
            delete process;
            continue;
        }
        QObject::connect(
            process,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            process,
            &QObject::deleteLater
        );
        process->kill();
    }
    running_tasks_.clear();
}

void Conversion::remove_temp_dir() {
    if (temp_dir_.empty()) {
        return;
    }

    auto err_code = std::error_code{};
    fs::remove_all(temp_dir_, err_code);
    if (err_code) {
        listener_.log(
            std::format(
                "Warning: failed to delete temp directory '{}': {}",
                temp_dir_.string(),
                err_code.message()
            )
        );
    }
    temp_dir_.clear();
}

void Conversion::log_error(const std::string &message) {
    ok_ = false;
    listener_.log(message);
}
