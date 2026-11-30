#pragma once

#include <QDir>
#include <QImage>
#include <QProcess>
#include <QRegularExpression>
#include <QSizeF>
#include <QStandardPaths>

#include <stdexcept>

namespace stemtex::smoke {

// The optional smoke tests use Poppler as an independent reader for the
// generated files. The application and its installed --smoke entry do not.
inline const QProcessEnvironment &pdfToolEnvironment() {
  static const auto environment = [] {
    auto original = QProcessEnvironment::systemEnvironment();
    original.insert("LC_ALL", "C");
    return original;
  }();
  return environment;
}

inline QByteArray runPdfTool(const QString &program, const QStringList &arguments) {
  const auto &environment = pdfToolEnvironment();
  const auto paths = environment.value("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
  const auto executable = QStandardPaths::findExecutable(program, paths);
  if (executable.isEmpty()) {
    throw std::runtime_error(QString("%1 is required on PATH for this smoke test")
                                 .arg(program).toUtf8().constData());
  }
  QProcess process;
  process.setProcessEnvironment(environment);
  process.start(executable, arguments);
  if (!process.waitForStarted()) {
    throw std::runtime_error(QString("%1 is required for this smoke test: %2")
                                 .arg(program, process.errorString()).toUtf8().constData());
  }
  if (!process.waitForFinished(30000)) {
    process.kill();
    process.waitForFinished();
    throw std::runtime_error(QString("%1 did not finish").arg(program).toUtf8().constData());
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    throw std::runtime_error(QString("%1 failed: %2")
                                 .arg(program, QString::fromUtf8(process.readAllStandardError()))
                                 .toUtf8().constData());
  }
  return process.readAllStandardOutput();
}

inline QSizeF singlePdfPageSize(const QString &path) {
  const auto info = QString::fromUtf8(runPdfTool("pdfinfo", {path}));
  static const QRegularExpression pages(R"(^Pages:[ \t]+1[ \t]*\r?$)",
                                        QRegularExpression::MultilineOption);
  static const QRegularExpression size(R"(^Page size:[ \t]+([0-9.]+) x ([0-9.]+) pts\b)",
                                       QRegularExpression::MultilineOption);
  const auto match = size.match(info);
  const QSizeF points(match.captured(1).toDouble(), match.captured(2).toDouble());
  if (!pages.match(info).hasMatch() || !match.hasMatch() || points.isEmpty()) {
    throw std::runtime_error(QString("Expected a single PDF page with positive dimensions: %1")
                                 .arg(path).toUtf8().constData());
  }
  return points;
}

inline QString pdfPageText(const QString &path) {
  return QString::fromUtf8(runPdfTool("pdftotext", {"-enc", "UTF-8", "-f", "1", "-l", "1", path, "-"}));
}

inline QImage rasterizePdfPage(const QString &path, const QSize &size) {
  const auto data = runPdfTool("pdftoppm",
      {"-f", "1", "-l", "1", "-singlefile", "-png",
       "-scale-to-x", QString::number(size.width()), "-scale-to-y", QString::number(size.height()), path});
  const auto image = QImage::fromData(data, "PNG");
  if (image.isNull()) {
    throw std::runtime_error(QString("Cannot rasterize PDF page: %1").arg(path).toUtf8().constData());
  }
  return image;
}

}  // namespace stemtex::smoke
