#pragma once

#include <QImage>
#include <QString>

namespace stemtex {

// The Windows PDF renderer waits for WinRT operations on a background thread.
QImage renderWindowsPdfPage(const QString &path, int dpi, QString *error);

}
