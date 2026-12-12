#pragma once

#include "wavescope/signal_store.hpp"

#include <QObject>
#include <QString>
#include <memory>

// Runs VCD parsing on a background QThread so the Qt event loop stays responsive.
class LoadWorker : public QObject {
  Q_OBJECT
public:
  explicit LoadWorker(QObject* parent = nullptr) : QObject(parent) {}

public slots:
  void loadFile(const QString& path, unsigned int threads);

signals:
  void finished(std::shared_ptr<wavescope::SignalStore> store, QString path, double elapsedSec);
  void failed(QString message);
};
