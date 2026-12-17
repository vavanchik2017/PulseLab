#include "window.h"
int selfTest(Window &w, QStringList args) {
  auto check = [](bool pass, const char *msg) {
    if (!pass)
      qFatal("%s", msg);
  };
  auto until = [&](auto condition) {
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 4000) {
      QCoreApplication::processEvents();
      QThread::msleep(1);
    }
    check(condition(), "timeout");
  };
  check(w.configuration().left(44) ==
            QByteArray::fromHex("070000000500200004001000080101000f022000060040"
                                "00090102000b0202000c0204000100020000000000"),
        "Windows config mismatch");
#ifndef Q_OS_WIN
  int pair[2];
  check(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, pair) == 0,
        "socketpair");
  w.board = "TEST";
  w.attach(pair[0]);
#else
  w.board = "TEST";
  w.attach(0);
#endif
  auto readCmd = [&](QByteArray b) {
    until([&] { return !w.busy; });
#ifndef Q_OS_WIN
    char r[128];
    check(read(pair[1], r, sizeof r) == 102 &&
              QByteArray(r, 102) == QByteArray(1, 0) + b,
          "TX mismatch");
#else
    check(w.simulatedTx == QByteArray(1, 0) + b, "TX mismatch");
    w.simulatedTx.clear();
#endif
  };
  for (int m = 0; m < 16; m++) {
    auto b = cmd(1);
    for (int j = 0; j < 4; j++) {
      b[4 + j] = (m >> j) & 1;
      w.leds[j]->setChecked(b[4 + j]);
    }
    w.hw.first()->click();
    readCmd(b);
  }
  w.save();
  w.choices[0]->setCurrentIndex(0);
  w.load();
  check(w.choices[0]->currentText() == "PA5", "settings");
  QByteArray expected;
  for (int k = 0; k < 12; k++) {
    QByteArray block(8100, 0);
    for (int i = 0; i < 4050; i++) {
      int v = (i + k * 4050) % 4096;
      qToLittleEndian<quint16>(v, block.data() + 2 * i);
      expected += QByteArray::number(v) + "\n";
    }
#ifndef Q_OS_WIN
    check(write(pair[1], block.data(), 8100) == 8100, "mock");
#else
    w.receiveBlock(block.constData(), block.size());
#endif
    until([&] { return w.rx == k + 1; });
    if (k < 11)
      readCmd(cmd(8, k + 1));
  }
  check(readFile(w.data.fileName()) == expected && w.zeros == 12 &&
            w.hi == 4095 && w.lo == 0,
        "DAT mismatch");
  check(w.plot->rows == 5400 && w.plot->v(0, 8) == 8 &&
            w.plot->v(5399, 8) == 48599 % 4096,
        "Plot decode");
  w.plot->zoom(.5);
  check(w.plot->span == 2700, "zoom");
  for (int mode : {1, 0}) {
    w.theme->setCurrentIndex(mode);
    QCoreApplication::processEvents();
    auto bg = QColor(mode ? "#0e151f" : "#f3f4f5");
    check(w.plot->grab().toImage().pixelColor(0, 0) == bg &&
              w.plot->span == 2700,
          "theme cache");
    QImage out(w.plot->size(), QImage::Format_RGB32);
    w.plot->exportPlot(out);
    check(out.pixelColor(0, 0) == bg, "theme PNG");
    check(QSettings(w.dir + "/theme.ini", QSettings::IniFormat)
                  .value("dark")
                  .toBool() == bool(mode),
          "theme saved");
    if (mode && args.size() > 2)
      w.grab().save(args[2] + "dark.png");
  }
  w.plot->resetView();
  if (args.size() > 2) {
    if (args.size() > 3)
      w.showFile(args[3]);
    auto tabs = w.tabs;
    for (int i = 0; i < 3; i++) {
      tabs->setCurrentIndex(i);
      QCoreApplication::processEvents();
      w.grab().save(args[2] + QString::number(i) + ".png");
    }
  }
  w.tabs->setCurrentIndex(0);
  w.findChild<QComboBox *>("viewMode")->setCurrentIndex(1);
  w.plot->update();
  QCoreApplication::processEvents();
  check(w.plot->rects.size() == 9, "nine panels");
  if (args.size() > 2)
    w.grab().save(args[2] + "9.png");
  w.plot->focus = 7;
  w.plot->zoom(0.25);
  w.plot->hover = w.plot->first + 3;
  QImage png(w.plot->size() * 2, QImage::Format_RGB32);
  png.setDevicePixelRatio(2);
  w.plot->exportPlot(png);
  check(w.plot->rects.size() == 1, "focus");
  check(png.save(w.dir + "/check.png"), "export");
  w.tabs->setCurrentIndex(1);
  QCoreApplication::processEvents();
  check(w.log->isVisible(), "toggle");
#ifndef Q_OS_WIN
  check(write(pair[1], "short", 5) == 5, "mock");
  until([&] { return w.fd < 0; });
  ::close(pair[1]);
#else
  w.receiveBlock("short", 5);
  check(w.fd < 0, "short report");
#endif
  QTemporaryDir old;
  check(old.isValid(), "legacy temp");
  QTemporaryDir recent;
  check(recent.isValid(), "recent temp");
  w.legacyDirs = {recent.path(), old.path()};
  check(QFile::copy(w.data.fileName(), recent.filePath("recent.dat")),
        "recent copy");
  for (auto *folder : {&recent, &old})
    check(QFile::copy(w.data.fileName(), folder->filePath("shared.dat")),
          "shared copy");
  check(w.inputPath("shared.dat") == recent.filePath("shared.dat"),
        "archive priority");
  check(QFile::copy(w.data.fileName(), old.filePath("legacy.dat")),
        "legacy copy");
  check(QFile::copy(w.dir + "/settings.txt", old.filePath("settings.txt")),
        "legacy config");
  w.populateHistory();
  check(w.history->findData(recent.filePath("recent.dat")) > 0,
        "recent history");
  check(w.history->findData(old.filePath("legacy.dat")) > 0, "legacy history");
  check(w.inputPath("settings.txt") == w.dir + "/settings.txt",
        "local settings priority");
  check(w.inputPath("legacy.dat") == old.filePath("legacy.dat"),
        "legacy fallback");
  puts("PASS: archive compatibility, both themes, PNG, config, settings, LED "
       "x16, HID TX/RX, 48600 "
       "samples, "
       "invalid length");
  return 0;
}
