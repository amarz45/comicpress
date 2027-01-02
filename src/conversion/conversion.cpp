#include "include/conversion.hpp"
#include "archive.hpp"
#include "include/output_formats.hpp"
#include "reading_order.hpp"
#include "task.hpp"
#include "unique_names.hpp"
#include "worker_protocol.hpp"

#include <QCoreApplication>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <Qt>
#include <QtTypes>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <queue>

#include <string>
#include <system_error>
#include <utility>

#if defined(PDF_ENABLED)
#include <cpp/fpdf_scopers.h>
#include <fpdfview.h>
#endif

#include <algorithm>
#include <chrono>
#include <ctime>
#include <format>
#include <functional>
#include <iomanip>
#include <optional>
#include <ranges>
#include <sstream>
#include <vector>

static fs::path generate_temp_dir_path() {
    const auto now_duration_nanos
        = std::chrono::system_clock::now().time_since_epoch();
    const auto now_duration_millis
        = std::chrono::duration_cast<std::chrono::milliseconds>(
            now_duration_nanos
        );
    const auto now_millis = now_duration_millis.count();

    const auto temp_dir = fs::temp_directory_path()
                        / ("comicpress_" + std::to_string(now_millis));

    return temp_dir;
}

static bool create_temp_dir(const fs::path &temp_dir, auto &&logger) {
    auto ec = std::error_code{};
    const auto created = fs::create_directories(temp_dir, ec);
    if (!created) {
        const auto log_message = std::format(
            "Failed to create temporary directory: {}",
            ec ? ec.message() : "already exists"
        );
        logger(log_message);
        return false;
    }
    return true;
}

static fs::path generate_output_dir_stem() {
    const auto now = std::chrono::system_clock::now();
    auto now_time = std::chrono::system_clock::to_time_t(now);
    const auto local_time = std::localtime(&now_time);
    auto oss = std::ostringstream{};
    oss << std::put_time(local_time, "%Y-%m-%d %H-%M-%S");
    return oss.str();
}

static std::optional<fs::path>
create_output_dir(const fs::path &requested_dir, auto &&logger) {
    const auto fail = [&]() -> std::optional<fs::path> {
        logger("Failed to create output directory");
        return {};
    };

    const auto parent = requested_dir.parent_path();
    if (!parent.empty()) {
        auto ec = std::error_code{};
        fs::create_directories(parent, ec);
        if (ec) {
            return fail();
        }
    }

    for (const auto i : std::views::iota(1, 1001)) {
        auto output_dir = requested_dir;
        if (i > 1) {
            output_dir += "_" + std::to_string(i);
        }

        auto ec = std::error_code{};
        const auto created = fs::create_directory(output_dir, ec);
        if (created) {
            return output_dir;
        }

        if (ec && ec != std::errc::file_exists) {
            return fail();
        }
    }

    return fail();
}

Conversion::Conversion(
    ConversionRequest request,
    ConversionListener &listener,
    QString worker_executable_path
)
    : request_(std::move(request)), listener_(listener),
      worker_executable_path_(std::move(worker_executable_path)) {
}

Conversion::~Conversion() {
    stop_workers();
    // Avoid logging to ensure the destructor is noexcept.
    remove_temp_dir_silent();
}

void Conversion::start() {
    const auto logger = std::bind_front(&Conversion::log_error, this);
    auto temp_dir = generate_temp_dir_path();
    if (!create_temp_dir(temp_dir, logger)) {
        finish();
        return;
    }
    temp_dir_ = std::move(temp_dir);

    const auto output_dir_stem = generate_output_dir_stem();
    auto output_dir
        = create_output_dir(request_.output_dir / output_dir_stem, logger);
    if (!output_dir) {
        finish();
        return;
    }
    output_path_ = std::move(output_dir.value());

    const auto output_names = unique_names::for_output(request_.input_files);
    for (auto [input_path, output_name] :
         std::views::zip(request_.input_files, output_names)) {
        enqueue_tasks(input_path, output_name);
    }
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
    auto ec = std::error_code{};
    if (fs::is_directory(output_path_, ec) && fs::is_empty(output_path_, ec)) {
        // Not worth logging if it fails
        fs::remove(output_path_, ec);
    }
}

std::queue<PageTask> Conversion::create_tasks(
    ArchiveReader &input_archive, const PageTask::Document &document
) {
    auto tasks = std::queue<PageTask>{};

    auto input_image_paths = std::vector<fs::path>{};
    while (true) {
        auto [entry, status] = input_archive.next();
        switch (status) {
        case ArchiveReadStatus::Warn:
        case ArchiveReadStatus::Ok:
            break;
        case ArchiveReadStatus::Eof:
            goto done_loop;
        case ArchiveReadStatus::Failed:
        case ArchiveReadStatus::Retry:
            log_error(
                std::format(
                    "Error: skipped a file inside '{}' because its header "
                    "couldn't be read.",
                    document.input_file.string()
                )
            );
            continue;
        case ArchiveReadStatus::Fatal:
            log_error(
                std::format(
                    "Error: couldn't read '{}' to the end. The pages after the "
                    "unreadable part will be missing from the output.",
                    document.input_file.string()
                )
            );
            goto done_loop;
        }

        if (!entry.is_regular_file()) {
            continue;
        }

        const auto *const path_name = entry.pathname();
        if (path_name == nullptr) {
            log_error(
                std::format(
                    "Error: skipped a page in '{}' because its filename isn't "
                    "valid UTF-8.",
                    document.input_file.string()
                )
            );
            continue;
        }

        input_image_paths.emplace_back(path_name);
    }

done_loop:
    reading_order::sort(input_image_paths);

    const auto page_count = input_image_paths.size();
    const auto padding_width = std::to_string(page_count).size();

    auto input_index = 0;
    for (const auto &input_image_path : input_image_paths) {
        auto task = create_task(document, input_index);
        task.page.input_image_path_in_archive = input_image_path.string();

        const auto page = input_index + 1;
        task.page.output_image_path_prefix
            = std::format("{:0{}}", page, padding_width);

        tasks.push(std::move(task));
        input_index += 1;
    }

    return tasks;
}

#if defined(PDF_ENABLED)
std::queue<PageTask> Conversion::create_tasks(
    const FPDF_DOCUMENT input_pdf, const PageTask::Document &document
) const {
    auto tasks = std::queue<PageTask>{};

    const auto page_count = FPDF_GetPageCount(input_pdf);
    const auto padding_width = std::to_string(page_count).size();

    for (auto i = 0; i < page_count; i += 1) {
        auto task = create_task(document, i);
        task.page.output_image_path_prefix
            = std::format("{:0{}}", i + 1, padding_width);
        tasks.push(std::move(task));
    }

    return tasks;
}
#endif

void Conversion::enqueue_tasks(
    const fs::path &input_file, const std::string &output_name
) {
    auto extension = input_file.extension().string();
    std::ranges::transform(extension, extension.begin(), ::tolower);

    const auto document = PageTask::Document{
        .input_file = input_file,
        .output_temp_image_dir = temp_dir_ / output_name
    };

    auto ec = std::error_code{};
    fs::create_directories(document.output_temp_image_dir, ec);
    if (ec) {
        const auto message = std::format(
            "Error creating temp directory for {}: {}",
            input_file.string(),
            ec.message()
        );
        log_error(message);
        return;
    }

    files_[input_file].output_filename = [&] {
        switch (request_.output_format) {
        case OutputFormat::CBZ:
            return output_name + ".cbz";
        case OutputFormat::EPUB:
            return output_name + ".epub";
        }
        std::abort();
    }();

    const auto enqueue = [&](std::queue<PageTask> &tasks) {
        const auto page_count = static_cast<int>(tasks.size());
        files_[input_file].pages_total = page_count;
        pages_total_ += page_count;
        while (!tasks.empty()) {
            task_queue_.push(std::move(tasks.front()));
            tasks.pop();
        }
    };

    if (extension == ".cbz" || extension == ".cbr") {
        auto archive = ArchiveReader::open(input_file);
        if (!archive) {
            const auto message = std::format(
                "Error: failed to read archive '{}'.", input_file.string()
            );
            log_error(message);
            return;
        }

        auto tasks = create_tasks(archive.value(), document);
        if (tasks.empty()) {
            const auto message = std::format(
                "Archive {} contains no files.", input_file.string()
            );
            log_error(message);
        }
        else {
            enqueue(tasks);
        }
    }
#if defined(PDF_ENABLED)
    else if (extension == ".pdf") {
        const auto pdf = ScopedFPDFDocument{
            FPDF_LoadDocument(input_file.string().c_str(), nullptr),
        };
        if (!pdf) {
            const auto message = std::format(
                "Error: Cannot open PDF document {}. Error code: "
                "{}",
                input_file.string(),
                FPDF_GetLastError()
            );
            log_error(message);
            return;
        }

        auto tasks = create_tasks(pdf.get(), document);
        if (tasks.empty()) {
            const auto message
                = std::format("PDF {} contains no pages.", input_file.string());
            log_error(message);
        }
        else {
            enqueue(tasks);
        }
    }
#endif
}

QProcess *Conversion::start_worker_process() {
    auto process = new QProcess{};

    QObject::connect(
        process,
        &QProcess::readyReadStandardOutput,
        &connection_context_,
        [this, process] {
            process->setReadChannel(QProcess::StandardOutput);
            while (process->canReadLine()) {
                const auto line = process->readLine().trimmed().toStdString();
                if (line == worker_protocol::TASK_DONE) {
                    handle_worker_done_task(process);
                }
            }
        }
    );

    QObject::connect(
        process,
        &QProcess::readyReadStandardError,
        &connection_context_,
        [this, process] {
            process->setReadChannel(QProcess::StandardError);
            while (process->canReadLine()) {
                listener_.log(process->readLine().trimmed().toStdString());
            }
        }
    );

    QObject::connect(
        process,
        &QProcess::finished,
        &connection_context_,
        [this, process](int exit_code) {
            const auto message = std::format(
                "Worker process failed or crashed. Exit code: {}", exit_code
            );
            log_error(message);

            auto task_node = running_tasks_.extract(process);
            process->deleteLater();

            if (const auto is_task_completed = task_node.empty();
                is_task_completed) {
                return;
            }

            count_finished_page(task_node.mapped());
            if (!task_queue_.empty()) {
                // Skip the failed task and move on to the next one.
                const auto new_process = start_worker_process();
                start_next_task(new_process);
            }
        }
    );

    // This connection is queued because `process->start(...)` can emit
    // `FailedToStart` before it returns. That would cause the lambda below to
    // run too early, as `process` wouldn't be in `running_tasks_` yet. Thus,
    // when `process` eventually gets added to `running_tasks_`, it will never
    // get removed, since the lambda below has already run.
    QObject::connect(
        process,
        &QProcess::errorOccurred,
        &connection_context_,
        [this, process](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) {
                return;
            }

            if (running_tasks_.erase(process) == 0) {
                return;
            }
            log_error("Worker process failed to start.");

            process->deleteLater();
            stop_workers();
            finish();
        },
        Qt::QueuedConnection
    );

    // Avoid thread contention by preventing libimagequant from spawning
    // multiple threads for each process.
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("RAYON_NUM_THREADS", "1");
    process->setProcessEnvironment(environment);

    process->start(worker_executable_path_, {"worker"});
    return process;
}

PageTask Conversion::create_task(
    const PageTask::Document &document, int input_index
) const {
    auto task = PageTask{};
    task.document = document;
    task.page.input_index = input_index;
    task.processing_settings = request_.processing_settings;
    return task;
}

void Conversion::start_next_task(QProcess *process) {
    if (task_queue_.empty()) {
        std::abort();
    }

    auto task = std::move(task_queue_.front());
    task_queue_.pop();

    if (task.page.input_index == 0) {
        const auto &input = task.document.input_file;
        listener_.file_started(
            input, files_[input].output_filename, files_[input].pages_total
        );
    }

    const auto encoded_task = worker_protocol::encode_task(task);
    running_tasks_.emplace(process, std::move(task));

    process->write(
        encoded_task.data(), static_cast<qint64>(encoded_task.size())
    );
}

void Conversion::count_finished_page(const PageTask &task) {
    const auto &source = task.document.input_file;
    auto &file = files_[source];
    file.pages_done += 1;
    pages_done_ += 1;
    listener_.page_finished(source, file.pages_done);

    if (file.pages_done == file.pages_total) {
        create_archive(task.document);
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

    std::ignore = process->disconnect();
    QObject::connect(
        process, &QProcess::finished, process, &QObject::deleteLater
    );
    process->closeWriteChannel();
}

void Conversion::create_archive(const PageTask::Document &document) {
    const auto temp_dir = document.output_temp_image_dir;
    const auto title = document.input_file.stem().generic_string();
    const auto output_filename = files_[document.input_file].output_filename;

    try {
        switch (request_.output_format) {
        case OutputFormat::EPUB: {
            const auto reading_direction
                = request_.processing_settings.reading_direction;
            const auto output_path = output_path_ / output_filename;
            create_epub(temp_dir, output_path, title, reading_direction);
            break;
        }
        case OutputFormat::CBZ:
            create_cbz(temp_dir, output_path_ / output_filename);
            break;
        }
    }
    catch (const NoImagesError &) {
        const auto message = std::format(
            "Error: source '{}' does not contain any images.",
            document.input_file.string()
        );
        log_error(message);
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
        const auto message = std::format(
            "Error cleaning up temp directory {}: {}",
            temp_dir.string(),
            e.what()
        );
        log_error(message);
    }
}

// Call when a conversion stops by itself.
void Conversion::finish() {
    remove_temp_dir();
    listener_.finished(ok_);
}

void Conversion::stop_workers() {
    for (auto *const process : running_tasks_ | std::views::keys) {
        std::ignore = process->disconnect();

        if (process->state() == QProcess::NotRunning) {
            process->deleteLater();
            continue;
        }

        QObject::connect(
            process, &QProcess::finished, process, &QObject::deleteLater
        );
        QObject::connect(
            process,
            &QProcess::errorOccurred,
            process,
            [process](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart) {
                    process->deleteLater();
                }
            }
        );

        process->kill();
    }
    running_tasks_.clear();
}

void Conversion::remove_temp_dir() {
    auto ec = std::error_code{};
    if (temp_dir_.empty()) {
        return;
    }

    fs::remove_all(temp_dir_, ec);
    if (ec) {
        const auto message = std::format(
            "Warning: failed to delete temp directory '{}': {}",
            temp_dir_.string(),
            ec.message()
        );
        listener_.log(message);
    }

    temp_dir_.clear();
}

void Conversion::remove_temp_dir_silent() {
    if (!temp_dir_.empty()) {
        auto ec = std::error_code{};
        fs::remove_all(temp_dir_, ec);
        temp_dir_.clear();
    }
}

void Conversion::log_error(const std::string &message) {
    ok_ = false;
    listener_.log(message);
}
