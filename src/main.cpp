#include "window.h"
int selfTest(Window &, QStringList);
int main(int argc, char **argv) {
  if (argc == 2 && QString(argv[1]) == "--probe") {
    auto boards = findBoards();
    if (boards.size() != 1) {
      fprintf(stderr, "Detected %lld compatible boards, expected 1\n",
              (long long)boards.size());
      return 1;
    }
    QString error;
#ifndef Q_OS_WIN
    int f = openBoard(boards.first(), error);
    if (f < 0) {
#else
    auto h = openBoard(boards.first(), error);
    if (!h) {
#endif
      fprintf(stderr, "%s: %s\n", qPrintable(boards.first()),
              qPrintable(error));
      return 2;
    }
#ifndef Q_OS_WIN
    ::close(f);
#endif
    printf("OK %s 0483:2109 descriptor verified, no writes\n",
           qPrintable(boards.first()));
    return 0;
  }
#ifndef Q_OS_WIN
  if (argc > 1 && QString(argv[1]) == "--self-test") {
    qputenv("QT_QPA_PLATFORMTHEME", "none");
    qputenv("QT_QPA_PLATFORM", "offscreen");
  }
#endif
  QApplication app(argc, argv);
  app.setStyle("Fusion");
  app.setApplicationName("PulseLab");
  bool test = app.arguments().contains("--self-test");
  QTemporaryDir tmp;
  if (test) {
    if (!tmp.isValid())
      return 9;
    qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
  }
  Window w(test, tmp.path());
  if (!test && argc == 2)
    w.showFile(QFileInfo(app.arguments()[1]).absoluteFilePath());
  w.show();
  if (test)
    return selfTest(w, app.arguments());
  return app.exec();
}
