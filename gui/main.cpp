#include "main_window.hpp"

#include <QApplication>

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  app.setApplicationName("WaveScope");

  MainWindow win;
  win.show();

  if (argc >= 2) {
    win.openFile(QString::fromLocal8Bit(argv[1]));
  }

  return app.exec();
}
