#include "waveform_widget.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

WaveformWidget::WaveformWidget(QWidget* parent) : QWidget(parent) {
  setMinimumSize(500, 300);
  setMouseTracking(true);
}

int WaveformWidget::waveAreaWidth() const noexcept {
  return std::max(1, width() - kLabelWidth);
}

void WaveformWidget::setStore(std::shared_ptr<wavescope::SignalStore> store) {
  store_ = std::move(store);
  displayed_.clear();
  selected_sig_ = wavescope::kInvalidId;

  if (store_) {
    query_ = std::make_unique<wavescope::QueryEngine>(*store_);
    zoomToFit();
    cursor_time_ = view_start_;
    // Auto-add first few signals so users immediately see waveforms
    size_t auto_n = std::min<size_t>(store_->signal_count(), 8);
    for (size_t i = 0; i < auto_n; ++i) {
      displayed_.push_back(static_cast<wavescope::SignalId>(i));
    }
    if (!displayed_.empty()) {
      selected_sig_ = displayed_[0];
    }
  } else {
    query_.reset();
    view_start_ = 0;
    view_end_ = 100;
    cursor_time_ = 0;
  }

  emit cursorChanged(cursor_time_);
  emit selectionChanged(selected_sig_);
  update();
}

void WaveformWidget::addSignal(wavescope::SignalId id) {
  if (!store_ || id >= store_->signal_count()) return;
  if (std::find(displayed_.begin(), displayed_.end(), id) == displayed_.end()) {
    displayed_.push_back(id);
  }
  selected_sig_ = id;
  emit selectionChanged(selected_sig_);
  update();
}

void WaveformWidget::removeSelectedSignal() {
  if (selected_sig_ == wavescope::kInvalidId) return;
  auto it = std::find(displayed_.begin(), displayed_.end(), selected_sig_);
  if (it != displayed_.end()) {
    displayed_.erase(it);
  }
  selected_sig_ = displayed_.empty() ? wavescope::kInvalidId : displayed_.front();
  emit selectionChanged(selected_sig_);
  update();
}

void WaveformWidget::clearSignals() {
  displayed_.clear();
  selected_sig_ = wavescope::kInvalidId;
  emit selectionChanged(selected_sig_);
  update();
}

void WaveformWidget::zoomToFit() {
  if (!store_ || !store_->has_time_bounds()) {
    view_start_ = 0;
    view_end_ = 100;
  } else {
    view_start_ = store_->min_time();
    view_end_ = std::max(view_start_ + 10, store_->max_time() + 1);
  }
  uint64_t minT = store_ ? store_->min_time() : 0;
  uint64_t maxT = store_ ? std::max(minT + 10, store_->max_time() + 1) : 100;
  emit viewChanged(view_start_, view_end_, minT, maxT);
  update();
}

void WaveformWidget::zoomIn() {
  zoomAround(0.5, cursor_time_);
}

void WaveformWidget::zoomOut() {
  zoomAround(2.0, cursor_time_);
}

void WaveformWidget::panByFraction(double fraction) {
  if (!store_) return;
  uint64_t span = std::max<uint64_t>(1, view_end_ - view_start_);
  int64_t delta = static_cast<int64_t>(static_cast<double>(span) * fraction);
  uint64_t minT = store_->min_time();
  uint64_t maxT = std::max(minT + 10, store_->max_time() + 1);

  int64_t ns = static_cast<int64_t>(view_start_) + delta;
  if (ns < static_cast<int64_t>(minT)) ns = static_cast<int64_t>(minT);
  uint64_t new_start = static_cast<uint64_t>(ns);
  uint64_t new_end = new_start + span;
  if (new_end > maxT) {
    new_end = maxT;
    new_start = (new_end > span) ? (new_end - span) : minT;
  }
  view_start_ = new_start;
  view_end_ = std::max(view_start_ + 1, new_end);
  emit viewChanged(view_start_, view_end_, minT, maxT);
  update();
}

void WaveformWidget::setViewWindow(uint64_t start, uint64_t end) {
  if (end <= start) end = start + 1;
  view_start_ = start;
  view_end_ = end;
  uint64_t minT = store_ ? store_->min_time() : 0;
  uint64_t maxT = store_ ? std::max(minT + 10, store_->max_time() + 1) : 100;
  emit viewChanged(view_start_, view_end_, minT, maxT);
  update();
}

void WaveformWidget::zoomAround(double factor, uint64_t anchor_time) {
  if (!store_) return;
  uint64_t minT = store_->min_time();
  uint64_t maxT = std::max(minT + 10, store_->max_time() + 1);
  uint64_t full_span = maxT - minT;

  uint64_t cur_span = std::max<uint64_t>(1, view_end_ - view_start_);
  uint64_t new_span = static_cast<uint64_t>(std::max(4.0, static_cast<double>(cur_span) * factor));
  if (new_span > full_span) new_span = full_span;

  double ratio = 0.5;
  if (anchor_time >= view_start_ && anchor_time <= view_end_ && cur_span > 0) {
    ratio = static_cast<double>(anchor_time - view_start_) / static_cast<double>(cur_span);
  }

  int64_t ns = static_cast<int64_t>(anchor_time) -
               static_cast<int64_t>(ratio * static_cast<double>(new_span));
  if (ns < static_cast<int64_t>(minT)) ns = static_cast<int64_t>(minT);
  uint64_t new_start = static_cast<uint64_t>(ns);
  uint64_t new_end = new_start + new_span;
  if (new_end > maxT) {
    new_end = maxT;
    new_start = (new_end > new_span) ? (new_end - new_span) : minT;
  }

  view_start_ = new_start;
  view_end_ = std::max(view_start_ + 1, new_end);
  emit viewChanged(view_start_, view_end_, minT, maxT);
  update();
}

void WaveformWidget::ensureCursorVisible() {
  if (cursor_time_ >= view_start_ && cursor_time_ < view_end_) {
    update();
    return;
  }
  uint64_t span = std::max<uint64_t>(1, view_end_ - view_start_);
  uint64_t minT = store_ ? store_->min_time() : 0;
  uint64_t maxT = store_ ? std::max(minT + 10, store_->max_time() + 1) : 100;

  uint64_t ns = (cursor_time_ > span / 2) ? (cursor_time_ - span / 2) : minT;
  if (ns < minT) ns = minT;
  uint64_t ne = ns + span;
  if (ne > maxT) {
    ne = maxT;
    ns = (ne > span) ? (ne - span) : minT;
  }
  view_start_ = ns;
  view_end_ = std::max(view_start_ + 1, ne);
  emit viewChanged(view_start_, view_end_, minT, maxT);
  update();
}

void WaveformWidget::jumpNextTransition() {
  if (!query_ || selected_sig_ == wavescope::kInvalidId) return;
  if (auto tr = query_->next_transition(selected_sig_, cursor_time_)) {
    cursor_time_ = tr->time;
    emit cursorChanged(cursor_time_);
    ensureCursorVisible();
  }
}

void WaveformWidget::jumpPrevTransition() {
  if (!query_ || selected_sig_ == wavescope::kInvalidId) return;
  if (auto tr = query_->prev_transition(selected_sig_, cursor_time_)) {
    cursor_time_ = tr->time;
    emit cursorChanged(cursor_time_);
    ensureCursorVisible();
  }
}

void WaveformWidget::jumpNextRisingEdge() {
  if (!query_ || selected_sig_ == wavescope::kInvalidId) return;
  if (auto t = query_->next_rising_edge(selected_sig_, cursor_time_)) {
    cursor_time_ = *t;
    emit cursorChanged(cursor_time_);
    ensureCursorVisible();
  }
}

void WaveformWidget::jumpNextFallingEdge() {
  if (!query_ || selected_sig_ == wavescope::kInvalidId) return;
  if (auto t = query_->next_falling_edge(selected_sig_, cursor_time_)) {
    cursor_time_ = *t;
    emit cursorChanged(cursor_time_);
    ensureCursorVisible();
  }
}

uint64_t WaveformWidget::xToTime(int x) const noexcept {
  int w = waveAreaWidth();
  double frac = static_cast<double>(std::clamp(x - kLabelWidth, 0, w)) / static_cast<double>(w);
  double span = static_cast<double>(view_end_ - view_start_);
  return view_start_ + static_cast<uint64_t>(frac * span);
}

int WaveformWidget::timeToX(uint64_t t) const noexcept {
  int w = waveAreaWidth();
  if (t <= view_start_) return kLabelWidth;
  if (t >= view_end_) return kLabelWidth + w;
  double frac = static_cast<double>(t - view_start_) / static_cast<double>(view_end_ - view_start_);
  return kLabelWidth + static_cast<int>(frac * static_cast<double>(w));
}

void WaveformWidget::wheelEvent(QWheelEvent* event) {
  if (!store_) return;
  int dy = event->angleDelta().y();
  int dx = event->angleDelta().x();
  if (event->modifiers() & Qt::ShiftModifier || std::abs(dx) > std::abs(dy)) {
    int d = (std::abs(dx) > std::abs(dy)) ? dx : dy;
    panByFraction(d > 0 ? -0.15 : 0.15);
  } else if (dy != 0) {
    uint64_t anchor = xToTime(static_cast<int>(event->position().x()));
    zoomAround(dy > 0 ? 0.75 : 1.333, anchor);
  }
  event->accept();
}

void WaveformWidget::mousePressEvent(QMouseEvent* event) {
  if (!store_) return;
  int x = static_cast<int>(event->position().x());
  int y = static_cast<int>(event->position().y());

  // Check if user clicked a signal row to select it
  if (y >= kRulerHeight) {
    size_t row = static_cast<size_t>((y - kRulerHeight) / kRowHeight);
    if (row < displayed_.size()) {
      selected_sig_ = displayed_[row];
      emit selectionChanged(selected_sig_);
    }
  }

  if (x >= kLabelWidth && event->button() == Qt::LeftButton) {
    dragging_ = true;
    did_pan_ = false;
    drag_start_x_ = x;
    drag_start_view0_ = view_start_;
    drag_start_view1_ = view_end_;
  }
  update();
}

void WaveformWidget::mouseMoveEvent(QMouseEvent* event) {
  if (!store_ || !dragging_) return;
  int x = static_cast<int>(event->position().x());
  int dx = x - drag_start_x_;
  if (std::abs(dx) > 4) {
    did_pan_ = true;
    int w = waveAreaWidth();
    uint64_t span = drag_start_view1_ - drag_start_view0_;
    int64_t dt = static_cast<int64_t>((static_cast<double>(-dx) / static_cast<double>(w)) *
                                      static_cast<double>(span));
    uint64_t minT = store_->min_time();
    uint64_t maxT = std::max(minT + 10, store_->max_time() + 1);

    int64_t ns = static_cast<int64_t>(drag_start_view0_) + dt;
    if (ns < static_cast<int64_t>(minT)) ns = static_cast<int64_t>(minT);
    uint64_t new_start = static_cast<uint64_t>(ns);
    uint64_t new_end = new_start + span;
    if (new_end > maxT) {
      new_end = maxT;
      new_start = (new_end > span) ? (new_end - span) : minT;
    }
    view_start_ = new_start;
    view_end_ = std::max(view_start_ + 1, new_end);
    emit viewChanged(view_start_, view_end_, minT, maxT);
    update();
  }
}

void WaveformWidget::mouseReleaseEvent(QMouseEvent* event) {
  if (!store_) return;
  if (dragging_ && !did_pan_ && event->button() == Qt::LeftButton) {
    int x = static_cast<int>(event->position().x());
    if (x >= kLabelWidth) {
      cursor_time_ = xToTime(x);
      emit cursorChanged(cursor_time_);
      update();
    }
  }
  dragging_ = false;
  did_pan_ = false;
}

void WaveformWidget::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.fillRect(rect(), QColor(20, 22, 27));

  const int w = waveAreaWidth();
  const int left = kLabelWidth;

  if (!store_) {
    p.setPen(QColor(150, 155, 165));
    p.drawText(rect(), Qt::AlignCenter, "Open a VCD file (Ctrl+O) to inspect waveforms");
    return;
  }

  drawRuler(p, left, w);

  for (size_t i = 0; i < displayed_.size(); ++i) {
    int y = kRulerHeight + static_cast<int>(i) * kRowHeight;
    if (y > height()) break;

    wavescope::SignalId sig = displayed_[i];
    bool is_sel = (sig == selected_sig_);

    // Row background + label pane
    QColor row_bg = is_sel ? QColor(34, 41, 54) : ((i % 2 == 0) ? QColor(24, 26, 32) : QColor(28, 30, 37));
    p.fillRect(0, y, width(), kRowHeight, row_bg);
    p.fillRect(0, y, kLabelWidth - 1, kRowHeight, is_sel ? QColor(38, 48, 64) : QColor(30, 33, 40));

    // Signal name & cursor readout
    auto info = store_->signal_info(sig);
    QString name_str = QString::fromStdString(info.full_name);
    QString val_str = "-";
    if (auto val = query_->value_at(sig, cursor_time_)) {
      val_str = QString::fromStdString(val->to_hex_or_bin());
    }

    p.setPen(is_sel ? QColor(125, 211, 252) : QColor(220, 224, 232));
    p.drawText(QRect(8, y + 2, kLabelWidth - 95, kRowHeight - 4),
               Qt::AlignVCenter | Qt::AlignLeft,
               p.fontMetrics().elidedText(name_str, Qt::ElideLeft, kLabelWidth - 98));

    p.setPen(QColor(163, 230, 53));
    p.drawText(QRect(kLabelWidth - 88, y + 2, 82, kRowHeight - 4),
               Qt::AlignVCenter | Qt::AlignRight,
               p.fontMetrics().elidedText(val_str, Qt::ElideRight, 80));

    if (info.kind == wavescope::SignalKind::Scalar) {
      drawScalarRow(p, sig, y, kRowHeight, left, w);
    } else if (info.kind == wavescope::SignalKind::Vector) {
      drawVectorRow(p, sig, y, kRowHeight, left, w);
    } else {
      drawRealRow(p, sig, y, kRowHeight, left, w);
    }

    p.setPen(QColor(45, 48, 56));
    p.drawLine(0, y + kRowHeight - 1, width(), y + kRowHeight - 1);
  }

  // Divider between label pane and wave canvas
  p.setPen(QColor(65, 70, 82));
  p.drawLine(kLabelWidth - 1, 0, kLabelWidth - 1, height());

  // Cursor line
  if (cursor_time_ >= view_start_ && cursor_time_ <= view_end_) {
    int cx = timeToX(cursor_time_);
    p.setPen(QPen(QColor(250, 204, 21), 1, Qt::DashLine));
    p.drawLine(cx, 0, cx, height());
  }
}

void WaveformWidget::drawRuler(QPainter& p, int left, int width) {
  p.fillRect(0, 0, this->width(), kRulerHeight, QColor(32, 36, 44));
  p.setPen(QColor(150, 160, 175));
  p.drawText(QRect(8, 0, kLabelWidth - 16, kRulerHeight),
             Qt::AlignVCenter | Qt::AlignLeft,
             QString("Signals (%1)  [%2]")
                 .arg(displayed_.size())
                 .arg(QString::fromStdString(store_->timescale())));

  uint64_t span = std::max<uint64_t>(1, view_end_ - view_start_);
  int num_ticks = std::max(2, width / 110);
  for (int i = 0; i <= num_ticks; ++i) {
    int x = left + (width * i) / num_ticks;
    uint64_t t = view_start_ + (span * static_cast<uint64_t>(i)) / static_cast<uint64_t>(num_ticks);
    p.setPen(QColor(70, 76, 90));
    p.drawLine(x, kRulerHeight - 7, x, kRulerHeight);
    p.setPen(QColor(180, 188, 200));
    p.drawText(x + 3, kRulerHeight - 10, QString::number(t));
  }
  p.setPen(QColor(65, 70, 82));
  p.drawLine(0, kRulerHeight - 1, this->width(), kRulerHeight - 1);
}

void WaveformWidget::drawScalarRow(QPainter& p, wavescope::SignalId sig, int y, int row_h,
                                   int left, int width) {
  auto buckets = query_->decimated_view(sig, view_start_, view_end_, static_cast<uint32_t>(width));
  if (buckets.empty()) return;

  const int y_hi = y + 7;
  const int y_lo = y + row_h - 8;
  const int y_mid = (y_hi + y_lo) / 2;

  auto state_y = [&](wavescope::LogicState s) {
    if (s == wavescope::LogicState::One) return y_hi;
    if (s == wavescope::LogicState::Zero) return y_lo;
    return y_mid;
  };
  auto state_color = [](wavescope::LogicState s) {
    if (s == wavescope::LogicState::X) return QColor(239, 68, 68);   // red for X
    if (s == wavescope::LogicState::Z) return QColor(250, 204, 21);  // amber for Z
    return QColor(74, 222, 128);                                     // green for 0/1
  };

  int prev_y = -1;
  bool prev_valid = false;

  for (int px = 0; px < static_cast<int>(buckets.size()); ++px) {
    const auto& bk = buckets[static_cast<size_t>(px)];
    int x = left + px;
    if (!bk.has_value) {
      prev_valid = false;
      continue;
    }

    if (bk.is_dense) {
      // Dense pixel column: draw min/max envelope bar
      QColor col(74, 222, 128, 170);
      if (bk.state_mask & (1u << 2)) col = QColor(239, 68, 68, 190);
      else if (bk.state_mask & (1u << 3)) col = QColor(250, 204, 21, 190);
      p.setPen(col);
      p.drawLine(x, y_hi, x, y_lo);
      prev_y = state_y(bk.last_value.scalar);
      prev_valid = true;
    } else {
      wavescope::LogicState s = bk.last_value.scalar;
      int cur_y = state_y(s);
      p.setPen(QPen(state_color(s), 1.5));
      if (prev_valid && prev_y != cur_y) {
        p.drawLine(x, prev_y, x, cur_y);
      }
      p.drawPoint(x, cur_y);
      prev_y = cur_y;
      prev_valid = true;
    }
  }
}

void WaveformWidget::drawVectorRow(QPainter& p, wavescope::SignalId sig, int y, int row_h,
                                   int left, int width) {
  auto buckets = query_->decimated_view(sig, view_start_, view_end_, static_cast<uint32_t>(width));
  if (buckets.empty()) return;

  const int y_top = y + 6;
  const int y_bot = y + row_h - 7;
  const int box_h = y_bot - y_top;

  // Group contiguous stable spans so hex bus labels render cleanly inside wide buckets
  int px = 0;
  const int n = static_cast<int>(buckets.size());
  while (px < n) {
    const auto& bk = buckets[static_cast<size_t>(px)];
    if (!bk.has_value) {
      ++px;
      continue;
    }
    if (bk.is_dense) {
      int start_px = px;
      uint8_t mask = bk.state_mask;
      while (px < n && buckets[static_cast<size_t>(px)].is_dense) {
        mask |= buckets[static_cast<size_t>(px)].state_mask;
        ++px;
      }
      int x0 = left + start_px;
      int w_px = px - start_px;
      QColor fill = (mask & (1u << 2)) ? QColor(239, 68, 68, 120)
                  : (mask & (1u << 3)) ? QColor(250, 204, 21, 110)
                                       : QColor(56, 189, 248, 85);
      p.fillRect(x0, y_top, w_px, box_h, fill);
      p.setPen(QColor(56, 189, 248));
      p.drawLine(x0, y_top, x0 + w_px, y_top);
      p.drawLine(x0, y_bot, x0 + w_px, y_bot);
      continue;
    }

    int start_px = px;
    wavescope::SignalValue val = bk.last_value;
    ++px;
    while (px < n && !buckets[static_cast<size_t>(px)].is_dense &&
           buckets[static_cast<size_t>(px)].has_value &&
           buckets[static_cast<size_t>(px)].transition_count == 0 &&
           buckets[static_cast<size_t>(px)].last_value == val) {
      ++px;
    }

    int x0 = left + start_px;
    int x1 = left + px;
    int seg_w = x1 - x0;

    bool has_x = (val.vector_bits.find('x') != std::string::npos);
    bool has_z = (val.vector_bits.find('z') != std::string::npos);
    QColor border = has_x ? QColor(239, 68, 68)
                  : has_z ? QColor(250, 204, 21)
                          : QColor(56, 189, 248);
    QColor fill = border;
    fill.setAlpha(35);

    p.fillRect(x0, y_top, seg_w, box_h, fill);
    p.setPen(border);
    p.drawLine(x0, y_top, x1, y_top);
    p.drawLine(x0, y_bot, x1, y_bot);
    p.drawLine(x0, y_top, x0, y_bot);

    if (seg_w >= 28) {
      QString label = QString::fromStdString(val.to_hex_or_bin());
      p.setPen(QColor(230, 236, 245));
      p.drawText(QRect(x0 + 4, y_top, seg_w - 6, box_h),
                 Qt::AlignVCenter | Qt::AlignLeft,
                 p.fontMetrics().elidedText(label, Qt::ElideRight, seg_w - 6));
    }
  }
}

void WaveformWidget::drawRealRow(QPainter& p, wavescope::SignalId sig, int y, int row_h,
                                 int left, int width) {
  auto buckets = query_->decimated_view(sig, view_start_, view_end_, static_cast<uint32_t>(width));
  if (buckets.empty()) return;

  double gmin = std::numeric_limits<double>::infinity();
  double gmax = -std::numeric_limits<double>::infinity();
  for (const auto& bk : buckets) {
    if (!bk.has_value) continue;
    gmin = std::min(gmin, bk.min_real);
    gmax = std::max(gmax, bk.max_real);
  }
  if (!std::isfinite(gmin) || !std::isfinite(gmax)) return;
  if (gmax <= gmin) gmax = gmin + 1.0;

  const int y_top = y + 6;
  const int y_bot = y + row_h - 7;
  auto val_to_y = [&](double v) {
    double norm = (v - gmin) / (gmax - gmin);
    return y_bot - static_cast<int>(norm * static_cast<double>(y_bot - y_top));
  };

  p.setPen(QColor(192, 132, 252));
  int prev_y = -1;
  bool prev_valid = false;
  for (int px = 0; px < static_cast<int>(buckets.size()); ++px) {
    const auto& bk = buckets[static_cast<size_t>(px)];
    if (!bk.has_value) {
      prev_valid = false;
      continue;
    }
    int x = left + px;
    int y_min = val_to_y(bk.max_real);
    int y_max = val_to_y(bk.min_real);
    int y_last = val_to_y(bk.last_value.real_val);
    if (bk.is_dense) {
      p.drawLine(x, y_min, x, y_max);
    } else {
      if (prev_valid) {
        p.drawLine(x, prev_y, x, y_last);
      } else {
        p.drawPoint(x, y_last);
      }
    }
    prev_y = y_last;
    prev_valid = true;
  }
}
