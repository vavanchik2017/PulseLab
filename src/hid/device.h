#pragma once
#include <QtCore>
QStringList findBoards();
QByteArray readFile(QString path);
#ifndef Q_OS_WIN
int openBoard(QString path, QString &error);
#else
#include <hidapi.h>
using Handle = std::shared_ptr<hid_device>;
Handle openBoard(QString path, QString &error);
#endif
