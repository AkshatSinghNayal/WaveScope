#include "load_worker.hpp"

#include <chrono>

void LoadWorker::loadFile(const QString& path, unsigned int threads) {
  auto t0 = std::chrono::steady_clock::now();
  auto res = wavescope::SignalStore::from_file(path.toStdString(), threads);
  auto t1 = std::chrono::steady_clock::now();

  if (!res.ok()) {
    emit failed(QString("Parse error (line %1): %2")
                    .arg(res.error().line)
                    .arg(QString::fromStdString(res.error().message)));
    return;
  }

  double secs = std::chrono::duration<double>(t1 - t0).count();
  auto ptr = std::make_shared<wavescope::SignalStore>(std::move(res.value()));
  emit finished(std::move(ptr), path, secs);
}
