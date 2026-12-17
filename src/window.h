#pragma once
#include "hid/device.h"
#include "plots.h"
#include "protocol.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QtEndian>
#include <QtWidgets>
#include <cstdio>
#ifndef Q_OS_WIN
#include <fcntl.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
inline QString stamp() {
  return QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
}
struct Window : QWidget {
  QString dir;
  QStringList legacyDirs;
  QFile journal, data;
  QPlainTextEdit *log = new QPlainTextEdit;
  QLabel *state = new QLabel, *result = new QLabel("Ожидание данных");
  QPushButton *accessBtn, *retry;
  QProgressBar *progress = new QProgressBar;
  QList<QPushButton *> hw;
  QList<QComboBox *> choices;
  QList<QCheckBox *> leds;
  QStringList keys;
  int fd = -1, part = 0, zeros = 0, lo = 65535, hi = 0;
  bool busy = false;
  int generation = 0, rx = 0;
#ifndef Q_OS_WIN
  QSocketNotifier *notifier = nullptr;
#else
  Handle handle;
  QTimer poll;
  QByteArray simulatedTx;
#endif
  QTimer wait;
  QString board;
  void note(QString s) {
    QString line = QTime::currentTime().toString("HH:mm:ss.zzz") + "  " + s;
    log->appendPlainText(line);
    if (journal.isOpen() &&
        (journal.write((line + "\n").toUtf8()) < 0 || !journal.flush())) {
      journal.close();
      log->appendPlainText("Ошибка записи журнала");
    }
  }
  void refresh() {
    for (auto b : hw)
      b->setEnabled(fd >= 0 && !busy && !part);
    retry->setEnabled(!busy && !part);
  }
  void drop(QString msg) {
    ++generation;
    wait.stop();
    busy = false;
#ifndef Q_OS_WIN
    if (notifier) {
      notifier->setEnabled(false);
      notifier->deleteLater();
      notifier = nullptr;
    }
    if (fd >= 0) {
      ::close(fd);
      fd = -1;
    }
#else
    poll.stop();
    handle.reset();
    fd = -1;
#endif
    if (data.isOpen()) {
      data.close();
      note("Неполная запись: " + data.fileName());
    }
    part = 0;
    footer();
    updateStateColor();
    state->setText("●  Нет связи");
    note(msg);
    refresh();
  }
  void attach(int f) {
    fd = f;
    updateStateColor();
    state->setText("●  Подключено    " + board);
    note("OPEN  " + board + "  0483:2109   IN 8100   OUT 101 + ID");
#ifndef Q_OS_WIN
    notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, [this] { receive(); });
#else
    if (handle)
      poll.start(10);
#endif
    progress->setValue(0);
    result->setText("Ожидание данных");
    refresh();
  }
  void scan() {
    if (fd >= 0)
      drop("Закрыт предыдущий сеанс");
    accessBtn->hide();
    auto dev = findBoards();
    if (dev.size() != 1) {
      drop(dev.isEmpty()
               ? "Плата MY! не найдена. Проверьте USB и нажмите «Найти плату»."
               : "Обнаружено несколько плат MY! Оставьте одну.");
      return;
    }
    board = dev.first();
    QString err;
#ifndef Q_OS_WIN
    int f = openBoard(board, err);
    if (f < 0) {
#else
    handle = openBoard(board, err);
    if (!handle) {
#endif
      drop("OPEN  " + board + "  " + err);
#ifndef Q_OS_WIN
      if (QFile::exists(board) &&
          ::access(qPrintable(board), R_OK | W_OK) != 0) {
        state->setText("●  Нужен доступ к " + board);
        accessBtn->show();
        note("Нажмите «Дать доступ» или выполните в терминале: sudo setfacl -m "
             "u:" +
             QString::number(getuid()) + ":rw " + board);
      }
#endif
      return;
    }
#ifndef Q_OS_WIN
    attach(f);
#else
    note(board);
    board = "MY!";
    attach(0);
#endif
  }
  void authorize() {
#ifndef Q_OS_WIN
    if (fd >= 0 || findBoards() != QStringList{board}) {
      scan();
      return;
    }
    if (QMessageBox::question(
            this, "Доступ к устройству",
            "Разрешить текущему пользователю чтение и запись " + board +
                " до отключения платы? Для setfacl потребуется системная "
                "авторизация.",
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) != QMessageBox::Yes)
      return;
    if (findBoards() != QStringList{board}) {
      scan();
      return;
    }
    accessBtn->setEnabled(false);
    retry->setEnabled(false);
    auto p = new QProcess(this);
    connect(p, &QProcess::finished, this,
            [this, p](int code, QProcess::ExitStatus) {
              if (code)
                note("ACL  " +
                     QString::fromLocal8Bit(p->readAllStandardError()) +
                     "  код " + QString::number(code));
              accessBtn->setEnabled(true);
              p->deleteLater();
              scan();
            });
    connect(p, &QProcess::errorOccurred, this, [this, p](auto e) {
      if (e == QProcess::FailedToStart) {
        note(p->errorString());
        accessBtn->setEnabled(true);
        refresh();
        p->deleteLater();
      }
    });
    p->start("/usr/bin/pkexec",
             {"/usr/bin/setfacl", "-m",
              "u:" + QString::number(getuid()) + ":rw", board});
#endif
  }
  // hidraw uses a leading zero on write only for devices without numbered
  // reports.
  void sendPacket(QByteArray b) {
    if (fd < 0 || busy || b.size() != 101)
      return;
    int id = qFromLittleEndian<quint32>(b.constData());
    note("TX  " + commands.value(id, "configAdc (structPin)") + "  " +
         QString::fromLatin1(b.left(id == 7 ? 44 : 8).toHex(' ')));
#ifndef Q_OS_WIN
    int copy = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (copy < 0) {
      drop("Ошибка дескриптора HID");
      return;
    }
#else
    auto copy = handle;
    if (!copy) {
      simulatedTx = QByteArray(1, 0) + b;
      return;
    }
#endif
    busy = true;
    refresh();
#ifndef Q_OS_WIN
    notifier->setEnabled(false);
#endif
    auto w = new QFutureWatcher<QString>(this);
    connect(w, &QFutureWatcher<QString>::finished, this,
            [this, w, g = generation, id, b] {
              QString error = w->result();
              w->deleteLater();
              if (g != generation)
                return;
              busy = false;
              if (!error.isEmpty()) {
                drop("TX  " + error);
                return;
              }
              note("TX  Запись в HID выполнена");
#ifndef Q_OS_WIN
              notifier->setEnabled(true);
#endif
              refresh();
              if (id == 8 || id == 11 || id == 10 ||
                  ((id == 9 || id == 4) && b[4]))
                wait.start();
            });
    w->setFuture(QtConcurrent::run([copy, b] {
      auto bytes = QByteArray(1, 0) + b;
#ifndef Q_OS_WIN
      ssize_t n;
      do {
        n = ::write(copy, bytes.constData(), bytes.size());
      } while (n < 0 && errno == EINTR);
      int err = errno;
      ::close(copy);
      if (n < 0)
        return QString::fromLocal8Bit(strerror(err));
#else
      int n =
          hid_write(copy.get(),
                    reinterpret_cast<const unsigned char *>(bytes.constData()),
                    bytes.size());
      if (n < 0)
        return QString::fromWCharArray(hid_error(copy.get()));
#endif
      return n == bytes.size() ? QString()
                               : QString("Неполная запись: %1 байт").arg(n);
    }));
  }
  void receive() {
    if (fd < 0 || busy)
      return;
    char buf[16384];
#ifndef Q_OS_WIN
    ssize_t size = ::read(fd, buf, sizeof(buf));
    if (size < 0 && (errno == EINTR || errno == EAGAIN))
      return;
    if (size <= 0) {
      drop("USB  " + (size < 0 ? QString::fromLocal8Bit(strerror(errno))
                               : QString("Устройство отключено")));
      return;
    }
#else
    int size = hid_read_timeout(
        handle.get(), reinterpret_cast<unsigned char *>(buf), sizeof(buf), 0);
    if (size == 0)
      return;
    if (size < 0) {
      drop("USB  " + QString::fromWCharArray(hid_error(handle.get())));
      return;
    }
#endif
    receiveBlock(buf, size);
  }
  void receiveBlock(const char *buf, int size) {
    wait.stop();
    note(QString("RX  %1/12   %2 байт").arg(part + 1).arg(size));
    if (size != 8100) {
      drop("Неверная длина входящего блока");
      return;
    }
    if (!part) {
      data.setFileName(dir + "/math_" + stamp() + ".dat.part");
      if (!data.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        drop(data.errorString());
        return;
      }
      zeros = 0;
      lo = 65535;
      hi = 0;
      note("FILE  " + data.fileName());
    }
    QByteArray text;
    for (int i = 0; i < size; i += 2) {
      int v = qFromLittleEndian<quint16>(buf + i);
      zeros += v == 0;
      lo = qMin(lo, v);
      hi = qMax(hi, v);
      text += QByteArray::number(v);
      text += '\n';
    }
    if (data.write(text) != text.size() || !data.flush()) {
      drop("FILE  " + data.errorString());
      return;
    }
    ++part;
    footer();
    ++rx;
    progress->setValue(part);
    result->setText(
        QString("Мин. %1    Макс. %2    Нулей %3").arg(lo).arg(hi).arg(zeros));
    if (part < 12) {
      sendPacket(cmd(8, part));
      return;
    }
    data.close();
    QString target = data.fileName().chopped(5);
    if (!data.rename(target)) {
      drop("Ошибка переименования: " + data.errorString());
      return;
    }
    note("Готово  48 600 значений   " + result->text() + "   " + target);
    part = 0;
    refresh();
    showFile(target);
  }
  QPushButton *button(QBoxLayout *l, QString text, std::function<void()> fn,
                      bool requiresDevice = true) {
    auto b = new QPushButton(text);
    l->addWidget(b);
    connect(b, &QPushButton::clicked, this, [fn] { fn(); });
    if (requiresDevice)
      hw << b;
    return b;
  }
  QComboBox *choice(QString key, QStringList options, int def) {
    auto c = new QComboBox;
    c->addItems(options);
    c->setCurrentIndex(def);
    choices << c;
    keys << key;
    return c;
  }
  QByteArray configuration() {
    auto b = cmd(7);
    for (int i = 0; i < 9; i++)
      b.replace(4 + 4 * i, 4, pin(choices[i]->currentText()));
    for (int i = 0; i < 3; i++)
      b[40 + i] = choices[9 + i]->currentIndex();
    return b;
  }
  void save() {
    QSaveFile f(dir + "/settings.txt");
    if (!f.open(QIODevice::WriteOnly)) {
      note(f.errorString());
      return;
    }
    for (int i = 0; i < keys.size(); i++)
      f.write((keys[i] + "\n" + choices[i]->currentText() + "\n").toUtf8());
    note(f.commit() ? "Настройки сохранены локально" : f.errorString());
  }
  QString inputPath(const QString &name) const {
    QString current = dir + "/" + name;
    if (!QFileInfo::exists(current))
      for (const auto &folder : legacyDirs) {
        const auto candidate = folder + "/" + name;
        if (QFileInfo::exists(candidate))
          return candidate;
      }
    return current;
  }
  void load() {
    auto lines = QString::fromUtf8(readFile(inputPath("settings.txt")))
                     .remove('\r')
                     .split('\n');
    for (int i = 0; i + 1 < lines.size(); i += 2) {
      int k = keys.indexOf(lines[i]);
      if (k < 0)
        continue;
      if (choices[k]->findText(lines[i + 1]) >= 0)
        choices[k]->setCurrentText(lines[i + 1]);
      else
        note("Пропущено: " + lines[i]);
    }
  }
  QVBoxLayout *section(QBoxLayout *row, QString title) {
    auto box = new QGroupBox(title);
    row->addWidget(box, 1);
    return new QVBoxLayout(box);
  }
  QWidget *trying() {
    auto w = new QWidget;
    auto row = new QHBoxLayout(w);
    auto led = section(row, "Светодиоды");
    auto g = new QGridLayout;
    led->addLayout(g);
    int pos[] = {1, 3, 5, 7};
    for (int i = 0; i < 4; i++) {
      auto c = new QCheckBox(QString::number(i + 1));
      leds << c;
      g->addWidget(c, pos[i] / 3, pos[i] % 3);
    }
    button(led, "Отправить LED", [this] {
      auto b = cmd(1);
      for (int i = 0; i < 4; i++)
        b[4 + i] = leds[i]->isChecked();
      sendPacket(b);
    });
    button(led, "Снять все и отправить", [this] {
      for (auto c : leds)
        c->setChecked(false);
      sendPacket(cmd(1));
    });
    auto lcd = section(row, "Экран");
    button(lcd, "Включить экран", [this] { sendPacket(cmd(2)); });
    auto text = new QLineEdit;
    text->setPlaceholderText("1–3 символа ASCII");
    text->setMaxLength(3);
    lcd->addWidget(text);
    button(lcd, "Отправить текст", [this, text] {
      auto str = text->text();
      if (!QRegularExpression("^[ -~]{1,3}$").match(str).hasMatch()) {
        note("Введите 1–3 символа ASCII");
        return;
      }
      auto b = cmd(3);
      b.replace(4, str.size(), str.toLatin1());
      sendPacket(b);
    });
    auto adc = section(row, "ADC / GPIO");
    button(adc, "Настроить ADC", [this] { sendPacket(cmd(5)); });
    button(adc, "Включить ADC", [this] { sendPacket(cmd(4, 1)); });
    button(adc, "Выключить ADC", [this] { sendPacket(cmd(4)); });
    auto sub = new QHBoxLayout;
    adc->addLayout(sub);
    auto gpio = new QComboBox;
    gpio->addItems(pins);
    gpio->setCurrentIndex(-1);
    sub->addWidget(gpio);
    button(sub, "configAdc", [this, gpio] {
      if (gpio->currentIndex() < 0) {
        note("Выберите вывод GPIO");
        return;
      }
      if (QMessageBox::question(this, "configAdc",
                                "Исходный клиент отправляет структуру без "
                                "номера команды. Отправить " +
                                    gpio->currentText() + "?",
                                QMessageBox::Yes | QMessageBox::No,
                                QMessageBox::No) == QMessageBox::Yes) {
        auto b = cmd(0);
        b.replace(0, 4, pin(gpio->currentText()));
        sendPacket(b);
      }
    });
    auto sys = section(row, "Системные команды");
    button(sys, "Запустить SysTick", [this] { sendPacket(cmd(9, 1)); });
    button(sys, "Остановить SysTick", [this] { sendPacket(cmd(9)); });
    button(sys, "Ждать нажатия кнопки", [this] { sendPacket(cmd(10, 1)); });
    return w;
  }
  QWidget *adcTab() {
    auto w = new QWidget;
    auto v = new QVBoxLayout(w);
    auto row = new QHBoxLayout;
    v->addLayout(row);
    QStringList defaults =
        QString("PA5 PA4 PB0 PC5 PA6 PB1 PC1 PC2 PA1").split(' ');
    for (int i = 0; i < 3; i++) {
      auto l = section(row, "ADC" + QString::number(i + 1));
      auto options = i == 2 ? third : pins;
      for (QString s : QStringList{"first", "second", "third"})
        l->addWidget(choice("adc" + QString::number(i + 1) + s, options,
                            options.indexOf(defaults.takeFirst())));
    }
    auto mode = section(row, "DMA / биты / такты");
    mode->addWidget(
        choice("dmaMode", {"DMA_Mode_Circular", "DMA_Mode_Normal"}, 0));
    mode->addWidget(choice("adcResolution", {"_12b", "_10b", "_8b", "_6b"}, 0));
    mode->addWidget(
        choice("adcSample",
               {"_3cycles", "_15cycles", "_28cycles", "_56cycles", "_84cycles",
                "_112cycles", "_144cycles", "_480cycles"},
               0));
    auto bar = new QHBoxLayout;
    v->addLayout(bar);
    button(bar, "Сохранить", [this] { save(); }, false);
    button(bar, "ConfigureTriple", [this] { sendPacket(configuration()); });
    button(bar, "Start", [this] { sendPacket(cmd(4, 1)); });
    button(bar, "Запись до нажатия кнопки", [this] { sendPacket(cmd(11, 1)); });
    return w;
  }
  QTabWidget *tabs = new QTabWidget;
  Plot *plot = new Plot;
  QComboBox *history = new QComboBox;
  QLabel *count = new QLabel;
  QLabel *stats = new QLabel("Нет открытой записи");
  void footer() {
    bool viewing = tabs->currentIndex() == 0 && !part;
    stats->setVisible(viewing);
    result->setVisible(!viewing);
    progress->setVisible(!viewing);
  }
  void populateHistory() {
    history->clear();
    QDir current(dir);
    for (auto name : current.entryList({"*.dat"}, QDir::Files, QDir::Time))
      history->addItem(name, current.absoluteFilePath(name));
    for (const auto &folder : legacyDirs) {
      QDir previous(folder);
      for (auto name : previous.entryList({"*.dat"}, QDir::Files, QDir::Time))
        history->addItem(name + " (архив " + previous.dirName() + ")",
                         previous.absoluteFilePath(name));
    }
  }
  void showFile(QString file, bool manual = true) {
    if (file.isEmpty())
      return;
    auto err = plot->readDat(file);
    if (!err.isEmpty()) {
      note("DAT  " + err);
      if (manual)
        QMessageBox::warning(this, "Ошибка чтения", err);
      history->setCurrentIndex(history->findData(plot->path));
      return;
    }
    int i = history->findData(file);
    if (i < 0) {
      history->insertItem(0, QFileInfo(file).fileName(), file);
      i = 0;
    }
    history->setCurrentIndex(i);
    history->setToolTip(file);
    count->setText(QString("%1 отсч. × 9").arg(plot->rows));
    auto mm = std::minmax_element(plot->raw.cbegin(), plot->raw.cend());
    stats->setText(
        QString("Весь файл     •     Мин. %1     Макс. %2     Нулей %3 из %4")
            .arg(*mm.first)
            .arg(*mm.second)
            .arg(plot->raw.count(0))
            .arg(plot->raw.size()));
    footer();
    note("Графики  " + file);
    if (manual)
      tabs->setCurrentIndex(0);
  }
  QWidget *graphs() {
    auto page = new QWidget;
    auto box = new QVBoxLayout(page);
    box->setContentsMargins(0, 12, 0, 0);
    auto tools = new QHBoxLayout;
    box->addLayout(tools);
    button(
        tools, "Открыть DAT",
        [this] {
          showFile(QFileDialog::getOpenFileName(
              this, "Выберите запись", dir,
              "Данные (*.dat *.DAT);;Все файлы (*)"));
        },
        false)
        ->setShortcut(QKeySequence::Open);
    tools->itemAt(0)->widget()->setObjectName("primary");
    history->setMinimumWidth(195);
    history->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    history->setPlaceholderText("Выберите запись");
    tools->addWidget(history, 1);
    connect(history, &QComboBox::activated, this,
            [this](int i) { showFile(history->itemData(i).toString()); });
    tools->addWidget(count);
    tools->addSpacing(8);
    auto modes = new QComboBox;
    modes->setObjectName("viewMode");
    modes->addItems({"Mathcad · 3 × 3", "9 графиков"});
    tools->addWidget(modes);
    connect(modes, &QComboBox::currentIndexChanged, this, [this](int i) {
      plot->separate = i;
      plot->focus = -1;
      plot->update();
    });
    button(tools, "−", [this] { plot->zoom(1.6); }, false);
    button(tools, "+", [this] { plot->zoom(.625); }, false);
    button(
        tools, "Сброс",
        [this] {
          plot->enabled.fill(true);
          plot->resetView();
        },
        false);
    button(
        tools, "PNG",
        [this] {
          if (plot->path.isEmpty())
            return;
          auto name = QFileDialog::getSaveFileName(
              this, "Сохранить графики",
              dir + "/" + QFileInfo(plot->path).completeBaseName() + ".png",
              "PNG (*.png)");
          if (name.isEmpty())
            return;
          if (!name.endsWith(".png", Qt::CaseInsensitive))
            name += ".png";
          QImage out(plot->size() * 2, QImage::Format_RGB32);
          out.setDevicePixelRatio(2);
          plot->exportPlot(out);
          if (!out.save(name, "PNG"))
            QMessageBox::warning(this, "Ошибка", "Не удалось сохранить PNG");
          else
            note("PNG  " + name);
        },
        false);
    box->addWidget(plot, 1);
    auto help =
        new QLabel("X  Номер отсчёта     Y  Код АЦП     •     Колесо — масштаб "
                   "    •     Перетаскивание — сдвиг     •     Двойной щелчок "
                   "— развернуть     •     Клик по К01…К09 — скрыть");
    help->setObjectName("hint");
    help->setWordWrap(true);
    box->addWidget(help);
    return page;
  }
  QComboBox *theme = new QComboBox;
  void updateStateColor() {
    bool dark = theme->currentIndex() == 1;
    state->setStyleSheet(fd >= 0 ? (dark ? "color:#58dec0" : "color:#176250")
                                 : (dark ? "color:#ffbc83" : "color:#87461c"));
  }
  void applyTheme() {
    bool dark = theme->currentIndex() == 1;
    QPalette palette = qApp->style()->standardPalette();
    palette.setColor(QPalette::Window,
                     dark ? QColor("#0e151f") : QColor("#f3f4f5"));
    palette.setColor(QPalette::Base, dark ? QColor("#152130") : Qt::white);
    palette.setColor(QPalette::Button,
                     dark ? QColor("#1b2b3c") : QColor("#f6f7f8"));
    for (auto role :
         {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
      palette.setColor(role, dark ? QColor("#dce7f3") : QColor("#272e36"));
    palette.setColor(QPalette::Highlight,
                     dark ? QColor("#175c58") : QColor("#435469"));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    qApp->setPalette(palette);
    setStyleSheet(dark ? R"(
    QWidget {background:#0e151f;color:#dce7f3;font-size:14px;}
    QTabWidget::pane{border:0;border-top:1px solid #293849;}
    QTabBar::tab{padding:12px 19px;color:#93a9bf;font-weight:600;border-bottom:3px solid transparent;}
    QTabBar::tab:selected{color:#56e3bf;border-bottom:3px solid #56e3bf;}
    QTabBar::tab:hover{background:#152130;}
    QGroupBox{border:1px solid #2c4156;border-radius:10px;margin-top:12px;padding:13px 6px 6px;font-weight:bold;}
    QGroupBox::title{subcontrol-origin:margin;left:12px;color:#91caff;}
    QPushButton,QLineEdit,QComboBox{background:#1b2b3c;border:1px solid #35495d;border-radius:6px;padding:7px 11px;}
    QComboBox{padding-right:22px;}
    QPushButton:hover,QComboBox:hover{background:#243c50;border-color:#6292aa;}
    QPushButton:pressed{background:#315961;}
    QPushButton:disabled{color:#728395;background:#141e2b;border-color:#263447;}
    QPushButton#primary{background:#58dec0;color:#09241f;font-weight:600;border:1px solid #58dec0;}
    QPushButton#primary:hover{background:#80edd4;}
    QLabel#hint{color:#99afc4;font-size:12px;}
    QProgressBar{border:1px solid #35495d;border-radius:5px;text-align:center;background:#152130;min-height:21px;}
    QProgressBar::chunk{background:#13675c;border-radius:4px;}
    QPlainTextEdit{background:#121f2c;color:#b9dbe5;padding:10px;border:1px solid #293849;border-radius:8px;font-size:13px;}
    QAbstractItemView{selection-background-color:#175c58;selection-color:white;}
    )"
                       : R"(
    QWidget {background:#f3f4f5;color:#272e36;font-size:14px;selection-background-color:#435469;selection-color:white;}
    QTabWidget::pane{border:0;border-top:1px solid #c5cbd0;}
    QTabBar::tab{padding:12px 19px;color:#565e68;font-weight:600;border-bottom:3px solid transparent;}
    QTabBar::tab:hover{background:#e8ebee;}
    QTabBar::tab:selected{color:#202a35;border-bottom:3px solid #42505e;}
    QGroupBox{border:1px solid #c6cdd3;border-radius:4px;margin-top:12px;padding:13px 6px 6px;font-weight:bold;}
    QGroupBox::title{subcontrol-origin:margin;left:12px;color:#354352;}
    QPushButton,QLineEdit,QComboBox{background:white;border:1px solid #bcc4cb;border-radius:4px;padding:7px 11px;}
    QComboBox{padding-right:22px;}
    QPushButton:hover,QComboBox:hover{background:#e9edf0;border-color:#788795;}
    QLineEdit:focus,QComboBox:focus,QPushButton:focus{border-color:#63768a;}
    QPushButton:pressed{background:#d4dce4;}
    QPushButton:disabled{color:#777f89;background:#eaecef;border-color:#d6dbe0;}
    QPushButton#primary{background:#384553;color:white;font-weight:600;border:1px solid #384553;}
    QPushButton#primary:hover{background:#4b5e70;}
    QLabel#hint{color:#525d69;font-size:12px;}
    QProgressBar{border:1px solid #c5cbd0;border-radius:3px;text-align:center;background:white;min-height:21px;}
    QProgressBar::chunk{background:#bbcbd6;border-radius:2px;}
    QPlainTextEdit{background:white;color:#24313c;padding:10px;border:1px solid #c5cbd0;border-radius:4px;font-size:13px;}
    QAbstractItemView{background:white;selection-background-color:#435469;selection-color:white;}
    QToolTip{background:#fff;color:#20242a;border:1px solid #aeb6be;}
    )");
    plot->setDark(dark);
    updateStateColor();
  }
  Window(bool testing = false, QString testDir = {}) {
    dir = testing ? testDir
                  : QStandardPaths::writableLocation(
                        QStandardPaths::AppLocalDataLocation);
    if (!testing)
      for (const auto &name : {"STMGraph", "Version1.Debug"})
        legacyDirs << QDir::cleanPath(dir + "/../" + name);
    setWindowTitle("PulseLab");
    resize(1140, 800);
    QDir().mkpath(dir);
    journal.setFileName(dir + "/session_" + stamp() + ".log");
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(17, 12, 17, 12);
    root->setSpacing(10);
    root->addWidget(tabs, 1);
    auto corner = new QWidget;
    auto head = new QHBoxLayout(corner);
    head->setContentsMargins(0, 0, 0, 3);
    head->addWidget(state);
    accessBtn = button(head, "Дать доступ", [this] { authorize(); }, false);
    accessBtn->hide();
    retry = button(head, "Найти плату", [this] { scan(); }, false);
    theme->addItems({"Светлая", "Тёмная"});
    theme->setAccessibleName("Тема");
    theme->setToolTip("Тема интерфейса и графиков");
    head->addWidget(theme);
    tabs->setCornerWidget(corner);
    tabs->addTab(graphs(), "Графики");
    auto debug = trying();
    auto adc = adcTab();
    auto controls = new QWidget;
    auto col = new QVBoxLayout(controls);
    col->setContentsMargins(0, 10, 0, 0);
    auto sub = new QStackedWidget;
    sub->addWidget(adc);
    sub->addWidget(debug);
    col->addWidget(sub);
    sub->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    auto logs = new QHBoxLayout;
    logs->addWidget(new QLabel("Журнал обмена"));
    logs->addStretch();
    button(
        logs, "Копировать журнал",
        [this] { QApplication::clipboard()->setText(log->toPlainText()); },
        false);
    col->addLayout(logs);
    log->setReadOnly(true);
    log->setMaximumBlockCount(3000);
    log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    col->addWidget(log, 1);
    auto wrapper = new QWidget;
    auto wrap = new QVBoxLayout(wrapper);
    wrap->setContentsMargins(0, 0, 0, 0);
    wrap->addWidget(controls);
    tabs->addTab(wrapper, "Измерения");
    auto extra = new QWidget;
    auto stretch = new QVBoxLayout(extra);
    stretch->setContentsMargins(0, 0, 0, 0);
    tabs->addTab(extra, "Отладка");
    connect(tabs, &QTabWidget::currentChanged, this, [=, this](int idx) {
      footer();
      if (idx == 0)
        return;
      if (idx == 2)
        stretch->addWidget(controls);
      else if (controls->parentWidget() == extra) {
        wrap->addWidget(controls);
      }
      sub->setCurrentIndex(idx - 1);
      controls->show();
    });
    auto line = new QHBoxLayout;
    root->addLayout(line);
    progress->setRange(0, 12);
    progress->setValue(0);
    progress->setFormat("%v / 12");
    progress->setFixedWidth(148);
    line->addWidget(stats);
    line->addWidget(progress);
    line->addWidget(result);
    line->addStretch();
    button(
        line, "Папка данных",
        [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); }, false);
    theme->setCurrentIndex(
        QSettings(inputPath("theme.ini"), QSettings::IniFormat)
                .value("dark", false)
                .toBool()
            ? 1
            : 0);
    applyTheme();
    connect(theme, &QComboBox::currentIndexChanged, this, [this](int i) {
      applyTheme();
      QSettings settings(dir + "/theme.ini", QSettings::IniFormat);
      settings.setValue("dark", i == 1);
      settings.sync();
      if (settings.status() != QSettings::NoError)
        note("Не удалось сохранить тему");
    });
#ifdef Q_OS_WIN
    connect(&poll, &QTimer::timeout, this, [this] {
      if (handle)
        receive();
    });
#endif
    wait.setSingleShot(true);
    wait.setInterval(5000);
    connect(&wait, &QTimer::timeout, this, [this] {
      note("WAIT  5 секунд без отчёта. Чтение продолжается.");
    });
    if (!journal.open(QIODevice::WriteOnly | QIODevice::NewOnly))
      note("Нет файла журнала: " + journal.errorString());
    note("Журнал: " + journal.fileName());
    load();
    footer();
    refresh();
    if (!testing) {
      populateHistory();
      if (history->count())
        showFile(history->itemData(0).toString(), false);
      scan();
    }
  }
  ~Window() {
#ifndef Q_OS_WIN
    if (fd >= 0)
      ::close(fd);
#endif
  }
};
