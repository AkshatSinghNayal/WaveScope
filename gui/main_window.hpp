#pragma once

#include "load_worker.hpp"
#include "waveform_widget.hpp"

#include <QLineEdit>
#include <QMainWindow>
#include <QProgressBar>
#include <QScrollBar>
#include <QThread>
#include <QTreeWidget>
#include <memory>

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

  void openFile(const QString& path);

private slots:
  void onOpenAction();
  void onSearchChanged(const QString& text);
  void onTreeDoubleClicked(QTreeWidgetItem* item, int column);
  void onAddSelectedClicked();
  void onLoadFinished(std::shared_ptr<wavescope::SignalStore> store, QString path, double secs);
  void onLoadFailed(QString message);
  void onViewChanged(uint64_t start, uint64_t end, uint64_t minT, uint64_t maxT);
  void onScrollBarMoved(int value);

private:
  void setupUi();
  void populateSignalTree(const QString& filter);

  std::shared_ptr<wavescope::SignalStore> store_;
  QLineEdit* search_edit_ = nullptr;
  QTreeWidget* signal_tree_ = nullptr;
  WaveformWidget* wave_widget_ = nullptr;
  QScrollBar* hscroll_ = nullptr;
  QProgressBar* progress_bar_ = nullptr;

  QThread worker_thread_;
  LoadWorker* worker_ = nullptr;
  bool updating_scroll_ = false;
  uint64_t full_min_t_ = 0;
  uint64_t full_max_t_ = 100;
};
