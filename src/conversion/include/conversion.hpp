#pragma once

#include "archive.hpp"
#include "output_formats.hpp"
#include "task.hpp"

#include <QCoreApplication>
#include <QObject>
#include <QProcess>

#include <filesystem>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(PDF_ENABLED)
#include <fpdfview.h>
#endif

namespace fs = std::filesystem;

struct ConversionRequest {
    std::vector<fs::path> input_files;
    // Parent of the timestamped folder the run writes into.
    fs::path output_dir;
    OutputFormat output_format;
    ProcessingSettings processing_settings;
    int num_workers;
};

class ConversionListener {
  public:
    virtual ~ConversionListener() = default;

    virtual void started(int pages_total) = 0;
    virtual void file_started(
        const fs::path &source,
        const std::string &output_filename,
        int pages_total
    ) = 0;
    virtual void page_finished(const fs::path &source, int pages_done) = 0;
    virtual void file_finished(const fs::path &source) = 0;
    virtual void log(const std::string &message) = 0;
    // `ok` is false if anything was logged as an error.
    virtual void finished(bool ok) = 0;
};

struct FileConversion {
    std::string output_filename;
    int pages_total = 0;
    int pages_done = 0;
};

class Conversion {
  public:
    Conversion(
        ConversionRequest request,
        ConversionListener &listener,
        QString worker_executable_path = QCoreApplication::applicationFilePath()
    );
    ~Conversion();

    Conversion(const Conversion &) = delete;
    Conversion &operator=(const Conversion &) = delete;
    Conversion(Conversion &&) = delete;
    Conversion &operator=(Conversion &&) = delete;

    void start();
    // Doesn't call `finished`, since the caller already knows.
    void cancel();

  private:
    void
    enqueue_tasks(const fs::path &input_file, const std::string &output_name);
    std::queue<PageTask> create_tasks(
        ArchiveReader &input_archive, const PageTask::Document &document
    ) const;
#if defined(PDF_ENABLED)
    std::queue<PageTask> create_tasks(
        FPDF_DOCUMENT input_pdf, const PageTask::Document &document
    ) const;
#endif
    PageTask
    create_task(const PageTask::Document &document, int input_index) const;

    QProcess *start_worker_process();
    void start_next_task(QProcess *process);
    void count_finished_page(const PageTask &task);
    void handle_worker_done_task(QProcess *process);
    void create_archive(const PageTask::Document &document);
    void finish();
    void stop_workers();
    void remove_temp_dir();
    void remove_temp_dir_silent();
    void log_error(const std::string &message);

    ConversionRequest request_;
    ConversionListener &listener_;
    std::queue<PageTask> task_queue_;
    std::unordered_map<QProcess *, PageTask> running_tasks_;
    std::unordered_map<fs::path, FileConversion> files_;
    int pages_total_ = 0;
    int pages_done_ = 0;
    bool ok_ = true;
    fs::path temp_dir_;
    fs::path output_path_;
    QString worker_executable_path_;

    QObject connection_context_;
};
