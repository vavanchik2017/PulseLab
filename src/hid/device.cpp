#include "device.h"
#ifndef Q_OS_WIN
#include <fcntl.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <hidapi.h>
extern "C" int compatible_reports(hid_device *);

#endif

const auto descriptor = QByteArray::fromHex(
    "0600ff0901a10175089565150026ff0009019102750896a41f150026ff0009018102c0");
QByteArray readFile(QString path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
#ifndef Q_OS_WIN
QStringList findBoards() {
  QStringList found;
  for (auto n : QDir("/sys/class/hidraw").entryList({"hidraw*"}, QDir::Dirs)) {
    QString path = "/sys/class/hidraw/" + n + "/device/";
    if (readFile(path + "uevent")
            .split('\n')
            .contains("HID_ID=0003:00000483:00002109") &&
        readFile(path + "report_descriptor") == descriptor)
      found << "/dev/" + n;
  }
  return found;
}
int openBoard(QString path, QString &error) {
  int fd = ::open(QFile::encodeName(path).constData(),
                  O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0) {
    error = QString::fromLocal8Bit(strerror(errno));
    return -1;
  }
  hidraw_devinfo info{};
  hidraw_report_descriptor desc{};
  int length = 0;
  desc.size = descriptor.size();
  if (ioctl(fd, HIDIOCGRAWINFO, &info) < 0 || info.bustype != BUS_USB ||
      info.vendor != 0x483 || info.product != 0x2109 ||
      ioctl(fd, HIDIOCGRDESCSIZE, &length) < 0 || length != descriptor.size() ||
      ioctl(fd, HIDIOCGRDESC, &desc) < 0 ||
      memcmp(desc.value, descriptor.constData(), descriptor.size())) {
    error = "Несовпадение HID-дескриптора";
    ::close(fd);
    return -1;
  }
  if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
    error = "Устройство занято";
    ::close(fd);
    return -1;
  }
  return fd;
}
#else
QStringList findBoards() {
  QStringList found;
  auto list = hid_enumerate(0x0483, 0x2109);
  for (auto p = list; p; p = p->next)
    if (p->usage_page == 0xff00 && p->usage == 1 && p->path)
      found << QString::fromUtf8(p->path);
  hid_free_enumeration(list);
  return found;
}
Handle openBoard(QString path, QString &error) {
  Handle h(hid_open_path(path.toUtf8().constData()), hid_close);
  if (!h)
    error = QString::fromWCharArray(hid_error(nullptr));
  else if (!compatible_reports(h.get())) {
    error = "Несовместимый размер отчётов HID";
    h.reset();
  }
  return h;
}
#endif
