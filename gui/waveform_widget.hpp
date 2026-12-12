#pragma once

#include "wavescope/query_engine.hpp"
#include "wavescope/signal_store.hpp"

#include <QWidget>
#include <cstdint>
#include <memory>
#include <vector>

class WaveformWidget : public QWidget {
  Q_OBJECT
public:
  explicit WaveformWidget(QWidget* parent = nullptr);

  void setStore(std::shared_ptr<wavescope::SignalStore> store);
  void addSignal(wavescope::SignalId id);
  void removeSelectedSignal();
  void clearSignals();

  wavescope::SignalId selectedSignal() const noexcept { return selected_sig_; }
  uint64_t viewStart() const noexcept { return view_start_; }
  uint64_t viewEnd() const noexcept { return view_end_; }
  uint64_t cursorTime() const noexcept { return cursor_time_; }

public slots:
  void zoomIn();
  void zoomOut();
  void zoomToFit();
  void panByFraction(double fraction);
  void setViewWindow(uint64_t start, uint64_t end);
  void jumpNextTransition();
  void jumpPrevTransition();
  void jumpNextRisingEdge();
  void jumpNextFallingEdge();

signals:
  void viewChanged(uint64_t start, uint64_t end, uint64_t minT, uint64_t maxT);
  void cursorChanged(uint64_t time);
  void selectionChanged(wavescope::SignalId id);

protected:
  void paintEvent(QPaintEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;

private:
  int waveAreaLeft() const noexcept { return kLabelWidth; }
  int waveAreaWidth() const noexcept;
  uint64_t xToTime(int x) const noexcept;
  int timeToX(uint64_t t) const noexcept;
  void zoomAround(double factor, uint64_t anchor_time);
  void ensureCursorVisible();

  void drawRuler(QPainter& p, int left, int width);
  void drawScalarRow(QPainter& p, wavescope::SignalId sig, int y, int row_h, int left, int width);
  void drawVectorRow(QPainter& p, wavescope::SignalId sig, int y, int row_h, int left, int width);
  void drawRealRow(QPainter& p, wavescope::SignalId sig, int y, int row_h, int left, int width);

  static constexpr int kRulerHeight = 28;
  static constexpr int kRowHeight = 36;
  static constexpr int kLabelWidth = 240;

  std::shared_ptr<wavescope::SignalStore> store_;
  std::unique_ptr<wavescope::QueryEngine> query_;
  std::vector<wavescope::SignalId> displayed_;
  wavescope::SignalId selected_sig_ = wavescope::kInvalidId;

  uint64_t view_start_ = 0;
  uint64_t view_end_ = 100;
  uint64_t cursor_time_ = 0;

  bool dragging_ = false;
  bool did_pan_ = false;
  int drag_start_x_ = 0;
  uint64_t drag_start_view0_ = 0;
  uint64_t drag_start_view1_ = 0;
};
