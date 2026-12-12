#include "main_window.hpp"

#include "wavescope/query_engine.hpp"

#include <QAction>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QToolBar>
#include <QVBoxLayout>
#include <algorithm>
#include <thread>
#include <unordered_map>

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  qRegisterMetaType<std::shared_ptr<wavescope::SignalStore>>("std::shared_ptr<wavescope::SignalStore>");

  setupUi();

  worker_ = new LoadWorker();
  worker_->moveToThread(&worker_thread_);
  connect(&worker_thread_, &QThread::finished, worker_, &QObject::deleteLater);
  connect(worker_, &LoadWorker::finished, this, &MainWindow::onLoadFinished);
  connect(worker_, &LoadWorker::failed, this, &MainWindow::onLoadFailed);
  worker_thread_.start();
}

MainWindow::~MainWindow() {
  worker_thread_.quit();
  worker_thread_.wait();
}

void MainWindow::setupUi() {
  setWindowTitle("WaveScope - VCD Waveform Viewer");
  resize(1280, 760);

  auto* fileMenu = menuBar()->addMenu("&File");
  auto* openAct = fileMenu->addAction("&Open VCD...", QKeySequence::Open, this, &MainWindow::onOpenAction);
  fileMenu->addSeparator();
  fileMenu->addAction("E&xit", QKeySequence::Quit, this, &QWidget::close);

  auto* toolbar = addToolBar("Controls");

  auto* central = new QWidget(this);
  auto* mainLayout = new QHBoxLayout(central);
  mainLayout->setContentsMargins(4, 4, 4, 4);

  auto* splitter = new QSplitter(Qt::Horizontal, central);

  // Left panel: search box + signal hierarchy tree + add/remove buttons
  auto* leftPanel = new QWidget(splitter);
  auto* leftLayout = new QVBoxLayout(leftPanel);
  leftLayout->setContentsMargins(0, 0, 0, 0);

  search_edit_ = new QLineEdit(leftPanel);
  search_edit_->setPlaceholderText("Filter signals (glob, e.g. *clk)...");
  leftLayout->addWidget(search_edit_);

  signal_tree_ = new QTreeWidget(leftPanel);
  signal_tree_->setHeaderLabels({"Signal", "Width"});
  signal_tree_->header()->setStretchLastSection(false);
  signal_tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  signal_tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  leftLayout->addWidget(signal_tree_);

  auto* btnRow = new QHBoxLayout();
  auto* addBtn = new QPushButton("Add Signal", leftPanel);
  auto* remBtn = new QPushButton("Remove", leftPanel);
  auto* clrBtn = new QPushButton("Clear", leftPanel);
  btnRow->addWidget(addBtn);
  btnRow->addWidget(remBtn);
  btnRow->addWidget(clrBtn);
  leftLayout->addLayout(btnRow);

  // Right panel: waveform canvas + horizontal scrollbar
  auto* rightPanel = new QWidget(splitter);
  auto* rightLayout = new QVBoxLayout(rightPanel);
  rightLayout->setContentsMargins(0, 0, 0, 0);
  rightLayout->setSpacing(0);

  wave_widget_ = new WaveformWidget(rightPanel);
  hscroll_ = new QScrollBar(Qt::Horizontal, rightPanel);
  hscroll_->setRange(0, 0);
  rightLayout->addWidget(wave_widget_, 1);
  rightLayout->addWidget(hscroll_);

  splitter->addWidget(leftPanel);
  splitter->addWidget(rightPanel);
  splitter->setStretchFactor(0, 1);
  splitter->setStretchFactor(1, 3);
  splitter->setSizes({300, 960});

  mainLayout->addWidget(splitter);
  setCentralWidget(central);

  // Wire toolbar actions now that wave_widget_ exists
  toolbar->addAction(openAct);
  toolbar->addSeparator();
  toolbar->addAction("Zoom In", QKeySequence(Qt::Key_Plus), wave_widget_, &WaveformWidget::zoomIn);
  toolbar->addAction("Zoom Out", QKeySequence(Qt::Key_Minus), wave_widget_, &WaveformWidget::zoomOut);
  toolbar->addAction("Zoom Fit", QKeySequence(Qt::Key_F), wave_widget_, &WaveformWidget::zoomToFit);
  toolbar->addSeparator();
  toolbar->addAction("Prev Trans", QKeySequence(Qt::Key_BracketLeft),
                     wave_widget_, &WaveformWidget::jumpPrevTransition);
  toolbar->addAction("Next Trans", QKeySequence(Qt::Key_BracketRight),
                     wave_widget_, &WaveformWidget::jumpNextTransition);
  toolbar->addAction("Next Rising", wave_widget_, &WaveformWidget::jumpNextRisingEdge);
  toolbar->addAction("Next Falling", wave_widget_, &WaveformWidget::jumpNextFallingEdge);

  progress_bar_ = new QProgressBar(this);
  progress_bar_->setMaximumWidth(160);
  progress_bar_->setVisible(false);
  statusBar()->addPermanentWidget(progress_bar_);
  statusBar()->showMessage("Ready");

  connect(search_edit_, &QLineEdit::textChanged, this, &MainWindow::onSearchChanged);
  connect(signal_tree_, &QTreeWidget::itemDoubleClicked, this, &MainWindow::onTreeDoubleClicked);
  connect(addBtn, &QPushButton::clicked, this, &MainWindow::onAddSelectedClicked);
  connect(remBtn, &QPushButton::clicked, wave_widget_, &WaveformWidget::removeSelectedSignal);
  connect(clrBtn, &QPushButton::clicked, wave_widget_, &WaveformWidget::clearSignals);
  connect(wave_widget_, &WaveformWidget::viewChanged, this, &MainWindow::onViewChanged);
  connect(wave_widget_, &WaveformWidget::cursorChanged, this, [this](uint64_t t) {
    statusBar()->showMessage(QString("Cursor: %1").arg(t));
  });
  connect(hscroll_, &QScrollBar::valueChanged, this, &MainWindow::onScrollBarMoved);
}

void MainWindow::onOpenAction() {
  QString path = QFileDialog::getOpenFileName(
      this, "Open VCD Waveform", QString(), "VCD Files (*.vcd);;All Files (*)");
  if (!path.isEmpty()) {
    openFile(path);
  }
}

void MainWindow::openFile(const QString& path) {
  progress_bar_->setRange(0, 0);
  progress_bar_->setVisible(true);
  statusBar()->showMessage("Loading " + path + " ...");

  unsigned int threads = std::max(1u, std::thread::hardware_concurrency());
  QMetaObject::invokeMethod(worker_, "loadFile", Qt::QueuedConnection,
                            Q_ARG(QString, path), Q_ARG(unsigned int, threads));
}

void MainWindow::onLoadFinished(std::shared_ptr<wavescope::SignalStore> store,
                                QString path, double secs) {
  progress_bar_->setVisible(false);
  store_ = std::move(store);
  wave_widget_->setStore(store_);
  populateSignalTree(search_edit_->text());

  setWindowTitle(QString("WaveScope - %1").arg(path));
  statusBar()->showMessage(
      QString("Loaded %1 signals, %2 transitions in %3 s (%4 B/trans)")
          .arg(store_->signal_count())
          .arg(static_cast<qulonglong>(store_->total_transitions()))
          .arg(secs, 0, 'f', 3)
          .arg(store_->memory_stats().bytes_per_transition, 0, 'f', 2));
}

void MainWindow::onLoadFailed(QString message) {
  progress_bar_->setVisible(false);
  statusBar()->showMessage("Load failed");
  QMessageBox::critical(this, "WaveScope Error", message);
}

void MainWindow::populateSignalTree(const QString& filter) {
  signal_tree_->clear();
  if (!store_) return;

  QString trimmed = filter.trimmed();
  std::vector<wavescope::SignalId> ids;
  if (trimmed.isEmpty()) {
    ids.reserve(store_->signal_count());
    for (wavescope::SignalId i = 0; i < store_->signal_count(); ++i) {
      ids.push_back(i);
    }
  } else {
    std::string pat = trimmed.toStdString();
    if (pat.find('*') == std::string::npos && pat.find('?') == std::string::npos) {
      pat = "*" + pat + "*";
    }
    wavescope::QueryEngine qe(*store_);
    ids = qe.find_signals(pat);
  }

  std::unordered_map<wavescope::ScopeId, QTreeWidgetItem*> scope_items;
  auto get_scope_item = [&](auto& self, wavescope::ScopeId sc_id) -> QTreeWidgetItem* {
    if (sc_id == wavescope::kInvalidId || sc_id >= store_->scopes().size()) {
      return nullptr;
    }
    auto it = scope_items.find(sc_id);
    if (it != scope_items.end()) return it->second;

    const auto& sc = store_->scopes()[sc_id];
    QTreeWidgetItem* parent_item = self(self, sc.parent);
    auto* item = parent_item ? new QTreeWidgetItem(parent_item)
                             : new QTreeWidgetItem(signal_tree_);
    item->setText(0, QString::fromStdString(sc.name));
    item->setData(0, Qt::UserRole, QVariant::fromValue<uint>(wavescope::kInvalidId));
    scope_items.emplace(sc_id, item);
    return item;
  };

  for (wavescope::SignalId id : ids) {
    auto info = store_->signal_info(id);
    QTreeWidgetItem* parent_item = get_scope_item(get_scope_item, info.scope_id);
    auto* item = parent_item ? new QTreeWidgetItem(parent_item)
                             : new QTreeWidgetItem(signal_tree_);
    item->setText(0, QString::fromStdString(info.short_name));
    item->setText(1, info.kind == wavescope::SignalKind::Real
                         ? "real"
                         : QString::number(info.width));
    item->setData(0, Qt::UserRole, QVariant::fromValue<uint>(id));
  }
  signal_tree_->expandAll();
}

void MainWindow::onSearchChanged(const QString& text) {
  populateSignalTree(text);
}

void MainWindow::onTreeDoubleClicked(QTreeWidgetItem* item, int) {
  if (!item) return;
  uint raw = item->data(0, Qt::UserRole).toUInt();
  if (raw != wavescope::kInvalidId) {
    wave_widget_->addSignal(static_cast<wavescope::SignalId>(raw));
  }
}

void MainWindow::onAddSelectedClicked() {
  onTreeDoubleClicked(signal_tree_->currentItem(), 0);
}

void MainWindow::onViewChanged(uint64_t start, uint64_t end, uint64_t minT, uint64_t maxT) {
  full_min_t_ = minT;
  full_max_t_ = std::max(minT + 1, maxT);

  uint64_t total = full_max_t_ - full_min_t_;
  uint64_t span = std::max<uint64_t>(1, end - start);

  updating_scroll_ = true;
  if (span >= total) {
    hscroll_->setRange(0, 0);
  } else {
    constexpr int kScale = 10000;
    double total_d = static_cast<double>(total);
    int page = std::max(1, static_cast<int>((static_cast<double>(span) / total_d) * kScale));
    int pos = static_cast<int>((static_cast<double>(start - full_min_t_) / total_d) * kScale);
    hscroll_->setRange(0, std::max(0, kScale - page));
    hscroll_->setPageStep(page);
    hscroll_->setValue(pos);
  }
  updating_scroll_ = false;
}

void MainWindow::onScrollBarMoved(int value) {
  if (updating_scroll_ || !store_) return;
  constexpr double kScale = 10000.0;
  uint64_t total = std::max<uint64_t>(1, full_max_t_ - full_min_t_);
  uint64_t span = std::max<uint64_t>(1, wave_widget_->viewEnd() - wave_widget_->viewStart());
  uint64_t ns = full_min_t_ +
                static_cast<uint64_t>((static_cast<double>(value) / kScale) * static_cast<double>(total));
  if (ns + span > full_max_t_) {
    ns = (full_max_t_ > span) ? (full_max_t_ - span) : full_min_t_;
  }
  wave_widget_->setViewWindow(ns, ns + span);
}
