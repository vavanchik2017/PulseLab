#pragma once
#include <QtWidgets>
#include <array>
#include <cmath>

struct Plot : QWidget {
  QVector<quint16> raw;
  QString path;
  int rows = 0, first = 0, span = 0, hover = -1, dragStart = 0, origin = 0,
      focus = -1;
  bool separate = false, dragging = false;
  std::array<bool, 9> enabled;
  QVector<QRectF> rects;
  QVector<QPair<QRectF, int>> hits;
  bool dark = false;
  std::array<QColor, 3> colors;
  void setDark(bool on) {
    dark = on;
    colors = on ? std::array<QColor, 3>{"#ff807a", "#6aafff", "#4dddb3"}
                : std::array<QColor, 3>{"#ae3938", "#235c9d", "#087960"};
    layer = QPixmap();
    update();
  }
  Plot() {
    setDark(false);
    setAttribute(Qt::WA_OpaquePaintEvent);
    enabled.fill(true);
    setMouseTracking(true);
    setMinimumSize(780, 345);
    setFocusPolicy(Qt::StrongFocus);
  }
  int v(int i, int c) const { return raw.at(i * 9 + c); }
  QString readDat(const QString &name) {
    QFile f(name);
    if (!f.open(QIODevice::ReadOnly))
      return f.errorString();
    if (f.size() > 12000000)
      return "Файл больше 12 МБ.";
    auto bytes = f.readAll();
    if (f.error() != QFile::NoError)
      return f.errorString();
    if (bytes.startsWith("\xef\xbb\xbf"))
      bytes.remove(0, 3);
    QVector<quint16> a;
    for (auto &line : bytes.split('\n')) {
      auto t = line.trimmed();
      if (t.isEmpty())
        continue;
      bool ok = false;
      uint x = t.toUInt(&ok);
      if (!ok || x > 65535)
        return QString("Ошибка в значении №%1. Ожидается целое число 0…65535.")
            .arg(a.size() + 1);
      a.append(x);
    }
    if (a.size() < 18 || a.size() % 9)
      return QString("В файле %1 значений. Нужны полные группы по 9.")
          .arg(a.size());
    raw.swap(a);
    layer = QPixmap();
    path = name;
    rows = raw.size() / 9;
    rects.clear();
    hits.clear();
    enabled.fill(true);
    resetView();
    return {};
  }
  void resetView() {
    first = 0;
    span = rows;
    hover = focus = -1;
    dragging = false;
    update();
  }
  void zoom(double factor, double fraction = .5) {
    if (rows < 2)
      return;
    int n = std::clamp(qRound(span * factor), qMin(rows, 12), rows);
    first = std::clamp(first + qRound((span - n) * fraction), 0, rows - n);
    span = n;
    hover = -1;
    update();
  }
  int panel(QPointF pt) const {
    for (int j = 0; j < rects.size(); j++)
      if (rects[j].contains(pt))
        return j;
    return -1;
  }
  void wheelEvent(QWheelEvent *e) override {
    int j = panel(e->position());
    if (j < 0)
      return;
    double delta = e->angleDelta().y();
    if (!delta)
      delta = e->pixelDelta().y();
    zoom(std::pow(.8, std::clamp(delta / 120., -4., 4.)),
         (e->position().x() - rects[j].x()) / rects[j].width());
    e->accept();
  }
  void mousePressEvent(QMouseEvent *e) override {
    if (e->button() == Qt::RightButton) {
      resetView();
      return;
    }
    if (e->button() != Qt::LeftButton)
      return;
    for (auto h : hits)
      if (h.first.contains(e->position())) {
        int c = h.second;
        enabled[c] = !enabled[c];
        update();
        return;
      }
    if (panel(e->position()) >= 0) {
      dragging = true;
      dragStart = e->position().x();
      origin = first;
      setCursor(Qt::ClosedHandCursor);
    }
  }
  void mouseDoubleClickEvent(QMouseEvent *e) override {
    int j = panel(e->position());
    if (j < 0)
      return;
    focus = focus < 0 ? j : -1;
    hover = -1;
    dragging = false;
    update();
  }
  void mouseReleaseEvent(QMouseEvent *) override {
    dragging = false;
    unsetCursor();
  }
  // Only immutable parts of the scene live in the backing pixmap.
  struct Axis {
    int low = 0, high = 0;
    QString range;
  };
  QVector<Axis> axes;
  QPixmap layer;
  struct View {
    int first, span, focus;
    bool separate;
    std::array<bool, 9> enabled;
    QSize size;
    qreal scale;
    QFont font;
    bool operator==(const View &) const = default;
  } cached{};
  View view() const {
    return {first, span, focus, separate, enabled, size(), devicePixelRatioF(),
            font()};
  }
  double cursorX(QRectF a, int index) const {
    return a.left() + a.width() * (index - first) / (span - 1);
  }
  void repaintCursor(int previous) {
    if (previous == hover)
      return;
    if (layer.isNull() || !(cached == view())) {
      update();
      return;
    }
    QRegion dirty;
    for (auto a : rects) {
      dirty += QRectF(a.left() - 53, a.top() - 36, a.width() + 72, 35)
                   .toAlignedRect();
      for (int index : {previous, hover})
        if (index >= first && index < first + span)
          dirty +=
              QRectF(cursorX(a, index) - 7, a.top() - 7, 14, a.height() + 14)
                  .toAlignedRect();
    }
    update(dirty);
  }
  void mouseMoveEvent(QMouseEvent *e) override {
    if (!rows || rects.isEmpty())
      return;
    QPointF pt = e->position();
    int previous = hover;
    if (dragging) {
      int old = first;
      first = std::clamp(
          origin + qRound((dragStart - pt.x()) * (span - 1) / rects[0].width()),
          0, rows - span);
      hover = -1;
      if (first != old) {
        update();
        return;
      }
    } else {
      int j = panel(pt);
      hover = j < 0 ? -1
                    : first + qRound((pt.x() - rects[j].x()) * (span - 1) /
                                     rects[j].width());
      auto shape = j < 0 ? Qt::ArrowCursor : Qt::CrossCursor;
      if (j < 0)
        for (const auto &h : std::as_const(hits))
          if (h.first.contains(pt)) {
            shape = Qt::PointingHandCursor;
            break;
          }
      if (cursor().shape() != shape)
        setCursor(shape);
    }
    repaintCursor(previous);
  }
  void leaveEvent(QEvent *) override {
    int prev = hover;
    hover = -1;
    repaintCursor(prev);
  }
  void overlay(QPainter &p) {
    if (!rows)
      return;
    p.setRenderHint(QPainter::Antialiasing);
    auto f = font();
    f.setPixelSize(12);
    f.setBold(false);
    p.setFont(f);
    bool active = hover >= first && hover < first + span;
    for (int j = 0; j < rects.size(); j++) {
      const auto a = rects.at(j);
      const auto &axis = axes.at(j);
      if (axis.range.isEmpty())
        continue;
      double y = a.top() - 38;
      p.setPen(QColor((dark ? "#aec2d8" : "#48535e")));
      p.drawText(QRectF(a.right() - 123, y, 129, 32),
                 Qt::AlignVCenter | Qt::AlignRight,
                 active ? QString("i = %1").arg(hover) : axis.range);
      if (!active)
        continue;
      double x = cursorX(a, hover);
      p.setPen(QPen(QColor((dark ? "#e2f0ff" : "#3e4955")), 1, Qt::DashLine));
      p.drawLine(QPointF(x, a.top()), QPointF(x, a.bottom()));
      int idx = focus < 0 ? j : focus;
      for (int k = 0; k < (separate ? 1 : 3); k++) {
        int c = separate ? idx : idx + 3 * k;
        if (!enabled[c])
          continue;
        int value = v(hover, c);
        p.setPen(QColor((dark ? "#eef5ff" : "#121b22")));
        p.drawText(
            QRectF(a.left() + 11 + (separate ? 0 : 104) + 109 * k, y, 48, 32),
            Qt::AlignVCenter | Qt::AlignLeft, QString::number(value));
        p.setBrush(colors[c / 3]);
        p.setPen(QPen(dark ? QColor("#152130") : QColor(Qt::white), 1.1));
        p.drawEllipse(QPointF(x, a.bottom() - a.height() * (value - axis.low) /
                                                  (axis.high - axis.low)),
                      4, 4);
      }
    }
  }
  void paintEvent(QPaintEvent *) override {
    auto key = view();
    if (layer.isNull() || !(key == cached)) {
      cached = key;
      layer = QPixmap(
          QSize(qCeil(width() * key.scale), qCeil(height() * key.scale)));
      layer.setDevicePixelRatio(key.scale);
      QPainter background(&layer);
      drawScene(background);
    }
    QPainter p(this);
    p.drawPixmap(0, 0, layer);
    overlay(p);
  }
  void exportPlot(QImage &out) {
    QPainter painter(&out);
    drawScene(painter);
    overlay(painter);
  }
  void drawScene(QPainter &p) {
    axes.clear();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), (dark ? "#0e151f" : "#f3f4f5"));
    rects.clear();
    hits.clear();
    auto label = [&](QRectF r, QString s, QColor color, int sz = 12,
                     int align = Qt::AlignLeft | Qt::AlignVCenter,
                     bool bold = false) {
      auto f = font();
      f.setPixelSize(sz);
      f.setBold(bold);
      p.setFont(f);
      p.setPen(color);
      p.drawText(r, align, s);
    };
    if (!rows) {
      label(rect().translated(0, -20),
            "Откройте запись .dat или получите данные с платы",
            (dark ? "#e2edf7" : "#242b33"), 19, Qt::AlignCenter, true);
      label(rect().translated(0, 16),
            "Графики появятся автоматически после приёма 12 блоков.",
            (dark ? "#9db2c9" : "#596470"), 14, Qt::AlignCenter);
      return;
    }
    int cols = separate && focus < 0 ? 3 : 1, n = focus < 0 ? cols * 3 : 1;
    double gap = 9, W = (width() - gap * (cols - 1)) / cols,
           H = (height() - gap * (n / cols - 1)) / (n / cols);
    int mid = Qt::AlignCenter, right = Qt::AlignVCenter | Qt::AlignRight;
    for (int j = 0; j < n; j++) {
      int idx = focus < 0 ? j : focus;
      QRectF card((j % cols) * (W + gap), (j / cols) * (H + gap), W, H);
      p.setPen(QColor((dark ? "#293849" : "#c8cdd2")));
      p.setBrush(QColor((dark ? "#152130" : "#ffffff")));
      p.drawRoundedRect(card.adjusted(1, 1, -1, -1), 4, 4);
      QRectF area = card.adjusted(55, 38, -22, -25);
      rects << area;
      double x = card.left() + 13, y = card.top();
      int channels = separate ? 1 : 3;
      if (!separate) {
        label({x, y, 115, 34}, QString("ГРУППА  0%1").arg(idx + 1),
              (dark ? "#9bb2cb" : "#48525c"), 11,
              Qt::AlignLeft | Qt::AlignVCenter, true);
        x += 104;
      }
      int min = 65536, max = -1;
      for (int k = 0; k < channels; k++) {
        int c = separate ? idx : idx + 3 * k;
        if (enabled[c])
          for (int i = first; i < first + span; i++) {
            min = qMin(min, v(i, c));
            max = qMax(max, v(i, c));
          }
        auto color =
            enabled[c] ? colors[c / 3] : QColor((dark ? "#627287" : "#90989e"));
        QRectF tag(x, y + 5, 96, 24);
        hits.append({tag, c});
        p.setBrush(color);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(x, y + 13, 14, 4), 2, 2);
        label({x + 20, y, 85, 32}, QString("К%1").arg(c + 1, 2, 10, QChar('0')),
              color, 13, Qt::AlignVCenter | Qt::AlignLeft, true);
        x += 109;
      }
      axes.append(Axis{});
      if (max < 0) {
        label(area, "Кривые скрыты", (dark ? "#879bb0" : "#616974"), 12, mid);
        continue;
      }
      axes.last().range = QString("%1 – %2").arg(min).arg(max);
      int pad = qMax(2, qRound((max - min) * .065));
      min = qMax(0, min - pad);
      max += pad;
      axes.last().low = min;
      axes.last().high = max;
      auto Y = [&](double value) {
        return area.bottom() - area.height() * (value - min) / (max - min);
      };
      auto X = [&](int i) {
        return area.left() + area.width() * (i - first) / (span - 1);
      };
      int grids = area.height() < 78 || max - min < 4 ? 2 : 4,
          xt = cols == 1 ? 6 : 2;
      for (int z = 0; z <= grids; z++) {
        int val = qRound(min + (max - min) * double(z) / grids);
        double py = Y(val);
        p.setPen(QColor((dark ? "#29394c" : "#dce0e4")));
        p.drawLine(QPointF(area.left(), py), QPointF(area.right(), py));
        label({card.left(), py - 9, 46, 18}, QString::number(val),
              (dark ? "#93abc3" : "#515962"), 11, right);
      }
      for (int z = 0; z <= xt; z++) {
        int val = first + qRound((span - 1) * double(z) / xt);
        double px = X(val);
        p.setPen(QColor((dark ? "#263749" : "#e1e4e6")));
        p.drawLine(QPointF(px, area.top()), QPointF(px, area.bottom()));
        label({px - 28, area.bottom() + 2, 56, 20}, QString::number(val),
              (dark ? "#93abc3" : "#515962"), 11, mid);
      }
      p.setPen(QPen(QColor(dark ? "#435569" : "#9da6ae"), 1));
      p.drawLine(area.topLeft(), area.bottomLeft());
      p.drawLine(area.bottomLeft(), area.bottomRight());
      for (int k = 0; k < channels; k++) {
        int c = separate ? idx : idx + 3 * k;
        if (!enabled[c])
          continue;
        QPolygonF points;
        points.reserve(span);
        for (int i = first; i < first + span; i++)
          points << QPointF(X(i), Y(v(i, c)));
        p.setPen(QPen(colors[c / 3], 1.0, Qt::SolidLine, Qt::FlatCap,
                      Qt::BevelJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(points);
      }
    }
  }
};
