#include "include/window.hpp"
#include "include/display_presets.hpp"
#include "include/options.hpp"
#include "include/window_util.hpp"
#include "output_formats.hpp"
#include "task.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSpacerItem>
#include <QSpinBox>
#include <QStringList>
#include <QStyle>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QWidget>
#include <Qt>

#include <vips/vips8>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <optional>
#include <utility>

namespace fs = std::filesystem;

Window::Window(QWidget *parent) : QMainWindow(parent) {
    // Timer
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &Window::update_time_labels);
    overall_timer_.start_time = std::nullopt;
    overall_timer_.last_eta_time = std::nullopt;
    overall_timer_.images_since_last_eta = 0;
    is_programmatically_changing_values_ = false;

    setWindowTitle("Comicpress");
    central_widget_ = new QWidget(this);
    setCentralWidget(central_widget_);

    setup_ui();
    set_display_preset("None", "");

    set_widgets_from_settings();

    // Load the restored per-format settings into the widgets. This shows the
    // image format options, so re-apply the advanced options visibility.
    on_image_format_changed();
    on_advanced_options_changed(
        options_.advanced_options_check_box->checkState()
    );
    on_enable_image_scaling_changed(
        options_.enable_image_scaling_check_box->checkState()
    );
    on_double_page_spread_changed();
    on_output_format_combo_box_changed();
#if defined(PDF_ENABLED)
    on_pdf_pixel_density_combo_box_changed();
#endif
    connect_signals();

    restore_output_dir();
    connect(
        qApp,
        &QCoreApplication::aboutToQuit,
        this,
        &Window::save_settings_from_widgets
    );
}

void Window::setup_ui() {
    const auto container_layout = new QHBoxLayout(central_widget_);
    container_layout->setContentsMargins(40, 20, 40, 20);
    auto content_widget = new QWidget();
    container_layout->setAlignment(Qt::AlignTop);
    content_widget->setSizePolicy(
        QSizePolicy::Preferred, QSizePolicy::Preferred
    );

    const auto io_group = create_io_group();
    options_.settings_group = create_settings_group();

    progress_bars_group_ = new QGroupBox("File progress");
    progress_bars_group_->setFlat(true);
    progress_bars_layout_ = new QVBoxLayout(progress_bars_group_);
    progress_bars_group_->setVisible(false);

    create_log_group();

    auto tabs = new QTabWidget();
    tabs->setDocumentMode(true);

    auto io_scroll = new QScrollArea();
    io_scroll->setWidget(io_group);
    io_scroll->setWidgetResizable(true);
    io_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    io_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    tabs->addTab(io_scroll, "Files");

    auto settings_scroll = new QScrollArea();
    settings_scroll->setWidget(options_.settings_group);
    settings_scroll->setWidgetResizable(true);
    settings_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    settings_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    tabs->addTab(settings_scroll, "Options");

    const auto action_group = new QWidget();
    const auto action_layout = new QHBoxLayout(action_group);
    start_button_ = new QPushButton("Start");
    cancel_button_ = new QPushButton("Cancel");
    start_button_->setEnabled(false);
    cancel_button_->setEnabled(false);
    action_layout->addStretch();
    action_layout->addWidget(start_button_);
    action_layout->addWidget(cancel_button_);

    main_layout_ = new QVBoxLayout(content_widget);
    main_layout_->setContentsMargins(0, 0, 0, 0);

    main_layout_->addWidget(tabs);
    main_layout_->addSpacing(20);

    auto separator = new QFrame();
    separator->setFrameShape(QFrame::HLine);
    separator->setFrameShadow(QFrame::Sunken);
    main_layout_->addWidget(separator);

    main_layout_->addWidget(progress_bars_group_);
    main_layout_->addWidget(log_group_);
    main_layout_->addItem(
        new QSpacerItem(1000, 0, QSizePolicy::Preferred, QSizePolicy::Fixed)
    );
    main_layout_->addWidget(action_group);

    container_layout->addStretch(1);
    container_layout->addWidget(content_widget);
    container_layout->addStretch(1);
}

QGroupBox *Window::create_io_group() {
    auto io_group = new QGroupBox();
    io_group->setFlat(true);
    const auto io_layout = new QVBoxLayout(io_group);
    io_layout->setContentsMargins(0, 10, 0, 0);
    const auto file_buttons_layout = new QHBoxLayout();

    file_list_ = new QListWidget();
    file_list_->setFont(QFont("monospace"));
    file_list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    file_list_->setMaximumHeight(500);

    add_files_button_ = new QPushButton("Add input files");
    remove_selected_button_ = new QPushButton("Remove selected");
    clear_all_button_ = new QPushButton("Remove all");

    remove_selected_button_->setVisible(false);
    clear_all_button_->setVisible(false);

    file_buttons_layout->addWidget(add_files_button_);
    file_buttons_layout->addWidget(remove_selected_button_);
    file_buttons_layout->addWidget(clear_all_button_);
    file_buttons_layout->addStretch();

    io_layout->addLayout(file_buttons_layout);
    io_layout->addWidget(file_list_, 1);

    const auto output_layout = new QHBoxLayout();

    output_dir_field_ = new QLineEdit();
    output_dir_field_->setPlaceholderText(tr("No output folder chosen"));

    // The folder must be picked through the file dialog so the sandbox grants
    // access to it; a typed-in path would not be writable.
    output_dir_field_->setReadOnly(true);
    output_dir_field_->setCursor(Qt::PointingHandCursor);

    // Folder icon inside the field.
    const auto browse_icon = style()->standardIcon(QStyle::SP_DirIcon);
    output_dir_field_->addAction(browse_icon, QLineEdit::LeadingPosition);

    browse_output_button_ = new QPushButton("Browse output folder");
    output_layout->addWidget(browse_output_button_);
    output_layout->addWidget(output_dir_field_);

    io_layout->addLayout(output_layout);
    io_layout->addStretch();

    return io_group;
}

QGroupBox *Window::create_settings_group() {
    auto settings_group = new QGroupBox();
    settings_group->setFlat(true);
    options_.settings_layout = new QFormLayout(settings_group);
    options_.settings_layout->setContentsMargins(0, 10, 0, 0);
    options_.settings_layout->setFieldGrowthPolicy(
        QFormLayout::FieldsStayAtSizeHint
    );
    options_.settings_layout->setLabelAlignment(
        Qt::AlignRight | Qt::AlignVCenter
    );
    const auto style = this->style();

    // Preprocessing
    add_display_presets_widget();
    add_output_format_widget(style, &options_);
#if defined(PDF_ENABLED)
    add_pdf_pixel_density_widget(style, &options_);
#endif
    options_.settings_layout->addItem(new QSpacerItem(0, 25));
    add_convert_to_greyscale_widget(style, &options_);
    add_contrast_widget(style, &options_);
    options_.settings_layout->addItem(new QSpacerItem(0, 25));
    add_double_page_spread_widget(style, &options_);
    add_remove_spine_widget(style, &options_);

    options_.settings_layout->addItem(new QSpacerItem(0, 25));
    options_.advanced_options_check_box = new QCheckBox();
    const auto advanced_options_label = new QLabel("Show advanced options");
    QFont font = advanced_options_label->font();
    font.setBold(true);
    advanced_options_label->setFont(font);
    const auto container = new QWidget();
    const auto container_layout = new QHBoxLayout(container);
    container_layout->setContentsMargins(0, 0, 0, 0);
    container_layout->addWidget(options_.advanced_options_check_box);
    container_layout->addWidget(advanced_options_label);
    container_layout->addStretch();
    options_.settings_layout->addRow(container);

    // Colour
    add_linear_light_resampling_widget(style, &options_);
    add_quantization_widgets(style, &options_);
    add_scaling_widgets(style, &options_);

    options_.settings_layout->addItem(new QSpacerItem(0, 25));
    add_image_format_widgets(style, &options_);
    add_parallel_workers_widget(style, &options_);

    on_advanced_options_changed(
        options_.advanced_options_check_box->checkState()
    );

    return settings_group;
}

void Window::create_log_group() {
    log_group_ = new QGroupBox("Total progress");
    log_group_->setVisible(false);
    log_group_->setFlat(true);
    const auto log_layout = new QVBoxLayout(log_group_);

    const auto time_layout = new QHBoxLayout();
    elapsed_label_ = new QLabel("Elapsed: –");
    eta_label_ = new QLabel("ETA: –");
    time_layout->addWidget(elapsed_label_);
    time_layout->addWidget(eta_label_);
    time_layout->addStretch();
    time_layout->setSpacing(50);

    progress_bar_ = new QProgressBar();
    progress_bar_->setVisible(false);
    progress_bar_->setTextVisible(true);
    progress_bar_->setFormat("%p % (%v / %m pages)");

    log_output_ = new QTextEdit();
    log_output_->setVisible(false);
    log_output_->setReadOnly(true);

    log_layout->addWidget(progress_bar_);
    log_layout->addLayout(time_layout);
    log_layout->addWidget(log_output_);
}

void Window::add_display_presets_widget() {
    const auto display_preset_brand
        = QString::fromStdString(display_preset.brand);
    options_.display_preset_button = new QPushButton(display_preset_brand);
    auto display_menu = new QMenu(this);

    if (const auto custom_action = display_menu->addAction("None")) {
        connect(custom_action, &QAction::triggered, this, [this]() {
            set_display_preset("None", "");
        });
    }
    display_menu->addSeparator();

    for (const auto &[brand, model] : DISPLAY_PRESETS) {
        if (!model.has_value()) {
            continue;
        }

        const auto brand_qstr = QString::fromStdString(brand);
        const auto brand_menu = display_menu->addMenu(brand_qstr);
        if (!brand_menu) {
            continue;
        }

        for (const auto &[model_name, _] : *model) {
            const auto model_name_qstr = QString::fromStdString(model_name);
            const auto model_action = brand_menu->addAction(model_name_qstr);
            if (!model_action) {
                continue;
            }

            connect(
                model_action,
                &QAction::triggered,
                this,
                [this, brand, model_name]() {
                    set_display_preset(brand, model_name);
                }
            );
        }
    }

    const auto label
        = create_widget_with_info(style(), new QLabel("Device preset"), "");
    options_.display_preset_button->setMenu(display_menu);
    options_.settings_layout->addRow(label, options_.display_preset_button);
}

void Window::file_started(const fs::path &source, int pages_total) {
    const auto source_qstr = QString::fromStdString(source.string());

    const auto output_format
        = options_.output_format_combo_box->currentData().value<OutputFormat>();

    progress_bars_group_->setVisible(true);

    const auto widget = new QWidget();
    const auto vbox = new QVBoxLayout(widget);
    vbox->setContentsMargins(5, 2, 5, 2);

    auto filename = QFileInfo(source_qstr).completeBaseName();
    if (output_format == OutputFormat::EPUB) {
        filename += ".epub";
    }
    else if (output_format == OutputFormat::CBZ) {
        filename += ".cbz";
    }

    const auto progress_layout = new QHBoxLayout();
    const auto label = new QLabel("<code>" + filename + "</code>");
    auto progress_bar = new QProgressBar();
    progress_bar->setMaximum(pages_total);
    progress_bar->setValue(0);
    progress_bar->setTextVisible(true);
    progress_bar->setFormat("%p % (%v / %m pages)");

    progress_layout->addWidget(label);
    progress_layout->addWidget(progress_bar);

    const auto time_layout = new QHBoxLayout();
    const auto elapsed_label = new QLabel("Elapsed: –");
    const auto eta_label = new QLabel("ETA: –");
    time_layout->addWidget(elapsed_label);
    time_layout->addWidget(eta_label);
    time_layout->addStretch();
    time_layout->setSpacing(50);

    vbox->addLayout(progress_layout);
    vbox->addLayout(time_layout);

    progress_bars_layout_->addWidget(widget);

    auto &job = jobs_[source_qstr];
    job.pages_total = pages_total;
    job.pages_processed = 0;
    job.widget = widget;
    job.progress_bar = progress_bar;
    job.elapsed_label = elapsed_label;
    job.eta_label = eta_label;

    const auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  now.time_since_epoch()
    )
                  .count();
    ProgressTimer file_timer;
    file_timer.start_time = ms;
    file_timer.last_eta_time = ms;
    file_timer.images_since_last_eta = 0;
    job.timer = std::move(file_timer);
}

void Window::log(const std::string &message) {
    log_output_->setVisible(true);
    log_output_->append(QString::fromStdString(message));
}

void Window::page_finished(const fs::path &source, int pages_done) {
    pages_processed_ += 1;
    overall_timer_.images_since_last_eta += 1;
    progress_bar_->setValue(pages_processed_);

    auto &job = jobs_[QString::fromStdString(source.string())];
    job.pages_processed = pages_done;
    job.timer.images_since_last_eta += 1;
    job.progress_bar->setValue(pages_done);

    // Creating the file's archive blocks the event loop next, so paint the
    // final progress now.
    if (pages_done == job.pages_total) {
        progress_bar_->repaint();
        job.progress_bar->repaint();
    }
}

ProcessingSettings Window::processing_settings_from_widgets() const {
    auto settings = ProcessingSettings{};
#if defined(PDF_ENABLED)
    settings.pdf_pixel_density = options_.pdf_pixel_density_spin_box->value();
#endif
    settings.convert_pages_to_greyscale
        = options_.convert_to_greyscale->isChecked();
    settings.double_page_spread_action
        = options_.double_page_spread_combo_box->currentData()
              .value<DoublePageSpreadActions>();
    settings.reading_direction
        = options_.reading_direction_combo_box->currentData()
              .value<ReadingDirection>();
    settings.rotation_direction
        = options_.rotation_direction_combo_box->currentData()
              .value<RotationDirection>();
    settings.remove_spine = options_.remove_spine_check_box->isChecked();
    settings.linear_light_resampling
        = options_.linear_light_resampling_check_box->isChecked();
    settings.stretch_page_contrast = options_.contrast_check_box->isChecked();
    settings.scale_pages = options_.enable_image_scaling_check_box->isChecked();
    settings.page_width = options_.width_spin_box->value();
    settings.page_height = options_.height_spin_box->value();
    settings.page_resampler
        = options_.resampler_combo_box->currentData().value<VipsKernel>();
    settings.quantize_pages
        = options_.enable_image_quantization_check_box->isChecked();
    settings.bit_depth
        = options_.bit_depth_combo_box->currentData().value<BitDepth>();
    settings.dither = options_.dithering_spin_box->value();
    settings.image_format = current_image_format();
    settings.compression_type
        = options_.image_compression_type_combo_box->currentData()
              .value<CompressionType>();
    settings.quality_type = options_.image_quality_label_jpeg_xl->currentData()
                                .value<QualityType>();
    settings.quality = options_.image_quality_spin_box->value();
    settings.compression_effort = options_.image_compression_spin_box->value();
    return settings;
}

void Window::update_file_list_buttons() {
    const auto count = file_list_->count();
    const auto has_items = count > 0;

    start_button_->setEnabled(has_items);
    remove_selected_button_->setVisible(has_items);
    clear_all_button_->setVisible(has_items);

#if defined(PDF_ENABLED)
    auto pdf_inputs_exist = false;
    for (auto i = 0; i < count; i += 1) {
        const auto path_variant = file_list_->item(i)->data(Qt::UserRole);
        const auto path = fs::path(path_variant.toString().toStdString());
        auto extension = path.extension().string();
        std::ranges::transform(extension, extension.begin(), ::tolower);
        if (extension == ".pdf") {
            pdf_inputs_exist = true;
            break;
        }
    }

    options_.pdf_pixel_density_label->setVisible(pdf_inputs_exist);
    options_.pdf_pixel_density_combo_box->setVisible(pdf_inputs_exist);
    options_.pdf_pixel_density_tooltip->setVisible(pdf_inputs_exist);
    options_.pdf_options_container->setVisible(pdf_inputs_exist);
#endif

    if (!has_items) {
        remove_selected_button_->setEnabled(false);
        return;
    }

    const auto has_selection = !file_list_->selectedItems().isEmpty();
    remove_selected_button_->setEnabled(has_selection);
}

void Window::set_display_preset(
    const std::string &brand, const std::string &model
) {
    display_preset.brand = brand;
    display_preset.model = model;
    const QString text = model.empty()
                           ? QString::fromStdString(brand)
                           : QString::fromStdString(brand + " " + model);
    options_.display_preset_button->setText(text);
    on_display_preset_changed();
}

Window::~Window() {
}
