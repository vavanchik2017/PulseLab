#pragma once
#include <QtCore>
inline const QStringList pins =
    QString("PA1 PA2 PA3 PA4 PA5 PA6 PA7 PB0 PB1 PC0 PC1 PC2 PC3 PC4 PC5")
        .split(' ');
inline const QStringList third =
    QString("PA1 PA2 PA3 PC0 PC1 PC2 PC3").split(' ');
inline const QStringList commands =
    QString("setDelay ledControl lcdControl typeText adcControl configureAdc "
            "configAdcGpio configAdcTriple nextPartOfDataRequest sysTick "
            "waitButtonPress startListenInCircular startGenerating40Khz")
        .split(' ');
inline QByteArray cmd(int id, int val = 0) {
  QByteArray b(101, 0);
  qToLittleEndian<quint32>(id, b.data());
  qToLittleEndian<quint32>(val, b.data() + 4);
  return b;
}
inline QByteArray pin(QString p) {
  int port = p[1].unicode() - 'A', n = p[2].digitValue();
  QByteArray b(4, 0);
  b[0] = n + (port == 0 ? 0 : port == 1 ? 8 : 10);
  b[1] = port;
  qToLittleEndian<quint16>(1 << n, b.data() + 2);
  return b;
}
