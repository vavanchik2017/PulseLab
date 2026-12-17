#include "plots.h"
int main(int argc, char **argv) {
  qputenv("QT_QPA_PLATFORMTHEME", "none");
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  if (argc != 3) {
    fprintf(stderr, "Usage: plot-bench FILE.dat OUTPUT_PREFIX\n");
    return 1;
  }
  Plot p;
  p.resize(1106, 602);
  if (!p.readDat(argv[1]).isEmpty())
    return 2;
  p.show();
  for (bool mode : {false, true}) {
    p.separate = mode;
    p.update();
    app.processEvents();
    auto a = p.rects[0];
    std::vector<double> times;
    for (int i = 0; i < 65; i++) {
      QPointF pt(a.x() + a.width() * (i + 1) / 70., a.center().y());
      QMouseEvent ev(QEvent::MouseMove, pt, p.mapToGlobal(pt), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
      QElapsedTimer timer;
      timer.start();
      app.sendEvent(&p, &ev);
      app.processEvents();
      if (i > 4)
        times.push_back(timer.nsecsElapsed() * 1e-6);
      if (p.hover != qRound((i + 1) / 70. * (p.span - 1)))
        return 3;
    }
    std::sort(times.begin(), times.end());
    printf("panels %d median %.3f ms p95 %.3f ms\n", mode ? 9 : 3, times[30],
           times[56]);
    fflush(stdout);
    p.grab().save(QString(argv[2]) + QString::number(mode) + ".png");
  }
}
