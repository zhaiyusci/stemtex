#include "stemtex_renderer.h"
#include "luatex_backend.h"
#include "installed_engines.h"

#include <QApplication>
#include <QByteArray>
#include <QClipboard>
#include <QColor>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QMetaObject>
#include <QPdfDocument>
#include <QProcess>
#include <QImage>
#include <QImageWriter>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QComboBox>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QString>
#include <QStringList>
#include <QTextBrowser>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

#ifndef QSCINTILLA_DLL
#define QSCINTILLA_DLL
#endif
#include <Qsci/qscilexertex.h>
#include <Qsci/qsciscintilla.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>

namespace {

constexpr double kWidthSliderScale = 10.0;
constexpr double kDefaultFontSizePt = 10.0;

std::mutex gRendererLifecycleMutex;

int widthToSliderValue(double widthPt) {
  return qRound(widthPt * kWidthSliderScale);
}

double sliderValueToWidth(int value) {
  return value / kWidthSliderScale;
}

QString appResourceRoot() {
  return QDir::cleanPath(QCoreApplication::applicationDirPath());
}

QString defaultRuntimeRoot() {
  QDir appDir(QCoreApplication::applicationDirPath());
  QString installedRuntime = appDir.filePath("../runtime");
  return QDir::cleanPath(QDir(installedRuntime).absolutePath());
}

QString normalizeRuntimeRoot(const QString &path) {
  QDir dir(QDir::cleanPath(QDir(path).absolutePath()));
  return QDir::cleanPath(dir.absolutePath());
}

QString normalizeTexmfRoot(const QString &path) {
  return QDir::cleanPath(QDir(path).absolutePath());
}

QString defaultTexmfRoot(const QString &runtimeRoot) {
  return normalizeTexmfRoot(runtimeRoot);
}

using stemtex::findLuaTexmfRoot;

QString findLuaEngine(const QString &repoRoot, const QString &runtimeRoot, const QString &explicitPath) {
  if (!explicitPath.isEmpty()) return QFileInfo(explicitPath).absoluteFilePath();
  const QStringList candidates{
      QDir(runtimeRoot).filePath("bin/luatex/luahbtex.exe"),
      QDir(repoRoot).filePath("build/luahbtex-mingw/bin/luahbtex.exe")};
  for (const QString &candidate : candidates)
    if (QFileInfo::exists(candidate)) return QDir::cleanPath(candidate);
  return QDir::cleanPath(candidates.first());
}

QString luaProfileRoot(const QString &repoRoot) {
  const QString bundled = QDir(QCoreApplication::applicationDirPath()).filePath("profiles/unicodemath");
  if (QFileInfo::exists(QDir(bundled).filePath("preamble.tex"))) return QDir::cleanPath(bundled);
  return QDir(repoRoot).filePath("gui/profiles/unicodemath");
}

QString userProfilesRoot() {
  QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
  return QDir::cleanPath(QDir(data).filePath("StemTeX/profiles"));
}

struct ProfileEntry {
  QString name;
  QString path;
};

bool rendererProfileInfo(const QString &profileRoot, ProfileEntry *entry, QString *errorText) {
  QByteArray profile = QDir::cleanPath(profileRoot).toUtf8();
  StemTeXErrorCode code = STEMTEX_OK;
  char *error = nullptr;
  char *json = stemtex_renderer_profile_info_json(profile.constData(), &code, &error);
  if (!json) {
    if (errorText) *errorText = error ? QString::fromUtf8(error) : QString("profile scan failed");
    stemtex_renderer_free_string(error);
    return false;
  }
  QJsonParseError parseError{};
  QJsonDocument doc = QJsonDocument::fromJson(QByteArray(json), &parseError);
  stemtex_renderer_free_string(json);
  stemtex_renderer_free_string(error);
  if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
    if (errorText) *errorText = QString("profile parser returned invalid JSON");
    return false;
  }
  QJsonObject obj = doc.object();
  if (!obj.value("valid").toBool()) return false;
  QString path = obj.value("path").toString();
  if (path.isEmpty()) return false;
  QString name = obj.value("name").toString();
  if (name.isEmpty()) name = QFileInfo(path).fileName();
  if (entry) *entry = {name, QDir::cleanPath(path)};
  return true;
}

bool profileSupportsEngine(const QString &profileRoot, const QString &repoRoot, bool lua) {
  QFile manifest(QDir(profileRoot).filePath("profile.json"));
  if (manifest.exists()) {
    if (!manifest.open(QIODevice::ReadOnly)) return false;
    QJsonParseError error{};
    const auto document = QJsonDocument::fromJson(manifest.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return false;
    const auto object = document.object();
    if (object.contains("engine"))
      return object.value("engine").toString() == (lua ? "luahbtex" : "xetex");
  }
  // Historical and hand-written profiles target XeTeX unless explicitly
  // marked. The maintained minimal unicode-math profile works in both.
  return !lua || QDir(profileRoot).absolutePath().compare(
                     QDir(luaProfileRoot(repoRoot)).absolutePath(), Qt::CaseInsensitive) == 0;
}

QVector<ProfileEntry> profileRoots(const QString &repoRoot, QString *errorText, bool lua = false) {
  QVector<ProfileEntry> profiles;
  QDir appDir(QCoreApplication::applicationDirPath());
  QStringList roots{appDir.filePath("profiles"), userProfilesRoot()};
  for (const QString &root : roots) {
    QDir dir(root);
    if (!dir.exists()) {
      continue;
    }
    for (const QFileInfo &candidate : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
      ProfileEntry profile;
      QString candidateError;
      if (!rendererProfileInfo(candidate.absoluteFilePath(), &profile, &candidateError)) continue;
      if (!profileSupportsEngine(profile.path, repoRoot, lua)) continue;
      bool duplicate = false;
      for (const ProfileEntry &existing : profiles) {
        if (QDir::cleanPath(existing.path).compare(QDir::cleanPath(profile.path), Qt::CaseInsensitive) == 0) {
          duplicate = true;
          break;
        }
      }
      if (!duplicate) {
        const QString bundledDefault = QDir::cleanPath(appDir.filePath("profiles/unicodemath"));
        if (profile.path.compare(bundledDefault, Qt::CaseInsensitive) == 0) profiles.prepend(profile);
        else profiles.push_back(profile);
      }
    }
  }
  if (profiles.isEmpty() && errorText) {
    *errorText = QString("no valid profiles found; searched: %1").arg(roots.join("; "));
  }
  return profiles;
}

QString defaultSnippet() {
  return QString::fromUtf8(
      "StemTeX Renderer GUI: inline mathematics $E=mc^2$.\n\n"
      "\\[\n"
      "  \\int_0^1 x^2\\,dx = \\frac{1}{3},\\quad \\langle\\psi,\\phi\\rangle\n"
      "\\]\n");
}

void configureRendererDllSearch(const QString &runtimeRoot) {
  QString appDir = QCoreApplication::applicationDirPath();
  QString sdkDir = QDir(runtimeRoot).filePath("bin/sdk");
  std::wstring appDirWide = QDir::toNativeSeparators(QDir::cleanPath(appDir)).toStdWString();
  std::wstring sdkDirWide = QDir::toNativeSeparators(QDir::cleanPath(sdkDir)).toStdWString();
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_USER_DIRS);
  AddDllDirectory(appDirWide.c_str());
  AddDllDirectory(sdkDirWide.c_str());
}

QString oneLineJsonMetric(const QString &summaryJson) {
  QJsonParseError err{};
  QJsonDocument doc = QJsonDocument::fromJson(summaryJson.toUtf8(), &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) return summaryJson;
  QJsonObject obj = doc.object();
  QString format = obj.value("outputFormat").toString("pdf").toUpper();
  QString backend = obj.value("backend").toString(format == "SVG" ? "dvisvgmdaemon" : "xdvipdfmxdaemon");
  int totalMs = obj.value("requestToOutputMs").toInt(
      obj.value(format == "SVG" ? "requestToSvgMs" : "requestToPdfMs").toInt());
  int convertMs = format == "SVG" ? obj.value("dvisvgmMs").toInt(obj.value("convertMs").toInt())
                                  : obj.value("xdvipdfmxMs").toInt(obj.value("convertMs").toInt());
  int finalizeMs = obj.value("finalizeDviMs").toInt(obj.value("finalizeXdvMs").toInt());
  int outputBytes = obj.value("outputBytes").toInt(format == "SVG" ? obj.value("svgBytes").toInt()
                                                                    : obj.value("pdfBytes").toInt());
  int typesetMs = obj.value("typesetMs").toInt(qMax(0, totalMs - finalizeMs - convertMs));
  QString typesetLabel = obj.value("engine").toString() == "LuaHBTeX"
                            ? "LuaHBTeX --output-format=dvi" : "XeTeX --no-pdf";
  double widthPt = obj.value("widthPt").toDouble();
  double fontSizePt = obj.value("fontSizePt").toDouble(kDefaultFontSizePt);
  return QString("Output: %1 via %2\n"
                 "%11 time: %3 ms\n"
                 "conversion time: %4 ms\n"
                 "Total time until %1 complete: %5 ms\n"
                 "Layout: %6 pt width, %7 pt font\n"
                 "%1: %8 bytes, spare: %9/%10")
      .arg(format)
      .arg(backend)
      .arg(typesetMs)
      .arg(convertMs)
      .arg(totalMs)
      .arg(widthPt, 0, 'f', 1)
      .arg(fontSizePt, 0, 'f', 1)
      .arg(outputBytes)
      .arg(obj.value("spareReady").toInt())
      .arg(obj.value("spareTarget").toInt())
      .arg(typesetLabel);
}

std::optional<QByteArray> encodeWithCodePage(const QString &text, UINT codePage) {
  std::wstring wide = text.toStdWString();
  if (wide.empty()) return QByteArray();
  BOOL usedDefault = FALSE;
  const int length = static_cast<int>(wide.size());
  const int size = WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, wide.data(), length,
                                       nullptr, 0, nullptr, &usedDefault);
  if (size <= 0 || usedDefault) return std::nullopt;
  QByteArray bytes(size, Qt::Uninitialized);
  const int written = WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, wide.data(), length,
                                          bytes.data(), size, nullptr, &usedDefault);
  if (written != size || usedDefault) return std::nullopt;
  return bytes;
}

std::optional<QByteArray> encodeSnippetForTeX(const QString &text, const QString &encoding) {
  if (encoding != "GBK" && encoding != "Big5") return text.toUtf8();
  auto encoded = encodeWithCodePage(text, encoding == "GBK" ? 936 : 950);
  if (!encoded) return std::nullopt;
  return QByteArray("\\XeTeXinputencoding \"") + encoding.toLatin1() + "\"\n" + *encoded;
}

struct CroppedPreview {
  QImage image;
  QSize displaySize;
};

QSize displaySizeForRenderedPixels(const QSize &pixels, double pixelsPerPoint) {
  constexpr double screenPixelsPerPoint = 96.0 / 72.0;
  return QSize(qMax(1, static_cast<int>(std::ceil(pixels.width() / pixelsPerPoint * screenPixelsPerPoint))),
               qMax(1, static_cast<int>(std::ceil(pixels.height() / pixelsPerPoint * screenPixelsPerPoint))));
}

CroppedPreview padRenderedPreview(const QImage &source, int dpi, double paddingPt) {
  if (source.isNull()) return {};
  double pixelsPerPoint = qMax(1.0, static_cast<double>(dpi) / 72.0);
  // The page includes the block's logical first/last line metrics. Ink cropping
  // would discard those metrics and make the preview shorter than the output.
  int pad = qMax(0, qRound(paddingPt * pixelsPerPoint));
  QImage white(source.width() + pad * 2, source.height() + pad * 2, QImage::Format_RGB32);
  white.fill(Qt::white);
  QPainter painter(&white);
  painter.drawImage(pad, pad, source);
  painter.end();
  return {white, displaySizeForRenderedPixels(white.size(), pixelsPerPoint)};
}

CroppedPreview renderPdfPreview(const QString &pdfPath, int dpi, double paddingPt) {
  QPdfDocument source;
  QPdfDocument::Error error = source.load(pdfPath);
  if (error != QPdfDocument::Error::None || source.pageCount() <= 0) return {};

  double pixelsPerPoint = qMax(1.0, static_cast<double>(dpi) / 72.0);
  QSizeF points = source.pagePointSize(0);
  QSize imageSize(qMax(1, static_cast<int>(std::ceil(points.width() * pixelsPerPoint))),
                  qMax(1, static_cast<int>(std::ceil(points.height() * pixelsPerPoint))));
  QImage page = source.render(0, imageSize);
  return padRenderedPreview(page, dpi, paddingPt);
}

double svgLengthPt(const QString &svg, const QString &attribute) {
  QString single = attribute + "='";
  QString dbl = attribute + "=\"";
  int start = svg.indexOf(single);
  int quoteLen = single.size();
  if (start < 0) {
    start = svg.indexOf(dbl);
    quoteLen = dbl.size();
  }
  if (start < 0) return 0.0;
  start += quoteLen;
  int end = svg.indexOf(svg.at(start - 1), start);
  if (end <= start) return 0.0;
  QString value = svg.mid(start, end - start).trimmed();
  if (value.endsWith("pt", Qt::CaseInsensitive)) value.chop(2);
  bool ok = false;
  double number = value.toDouble(&ok);
  return ok ? number : 0.0;
}

QSizeF svgPointSize(const QString &svgPath) {
  QFile file(svgPath);
  if (!file.open(QIODevice::ReadOnly)) return {};
  QString head = QString::fromUtf8(file.read(4096));
  double widthPt = svgLengthPt(head, "width");
  double heightPt = svgLengthPt(head, "height");
  return widthPt > 0.0 && heightPt > 0.0 ? QSizeF(widthPt, heightPt) : QSizeF();
}

CroppedPreview renderSvgPreview(const QString &svgPath, int dpi, double paddingPt) {
  QSvgRenderer renderer(svgPath);
  if (!renderer.isValid()) return {};

  QSizeF points = svgPointSize(svgPath);
  if (!points.isValid() || points.isEmpty()) {
    QSizeF viewBox = renderer.viewBoxF().size();
    if (viewBox.isValid() && !viewBox.isEmpty()) {
      points = viewBox;
    } else {
      QSize defaultSize = renderer.defaultSize();
      points = QSizeF(defaultSize.width() * 72.0 / 96.0, defaultSize.height() * 72.0 / 96.0);
    }
  }
  if (!points.isValid() || points.isEmpty()) return {};

  double pixelsPerPoint = qMax(1.0, static_cast<double>(dpi) / 72.0);
  QSize imageSize(qMax(1, static_cast<int>(std::ceil(points.width() * pixelsPerPoint))),
                  qMax(1, static_cast<int>(std::ceil(points.height() * pixelsPerPoint))));
  QImage image(imageSize, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  QPainter painter(&image);
  renderer.render(&painter, QRectF(0, 0, imageSize.width(), imageSize.height()));
  painter.end();

  return padRenderedPreview(image, dpi, paddingPt);
}

int runSmoke(const QString &repoRoot, const QString &runtimeRoot, const QString &profileRoot, const QString &texmfRoot) {
  QDir(QDir(repoRoot).filePath("build")).mkpath(".");
  QFile smokeLog(QDir(repoRoot).filePath("build/gui-smoke.log"));
  (void)smokeLog.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append);
  QTextStream log(&smokeLog);
  auto logLine = [&](const QString &text) {
    if (!smokeLog.isOpen()) return;
    log << text << '\n';
    log.flush();
  };
  QByteArray repo = QDir::cleanPath(repoRoot).toUtf8();
  QByteArray runtime = QDir::cleanPath(runtimeRoot).toUtf8();
  QByteArray texmf = QDir::cleanPath(texmfRoot).toUtf8();
  QByteArray profile = QDir::cleanPath(profileRoot).toUtf8();
  QDir runtimeDir(QString::fromUtf8(runtime));
  printf("repoRoot=%s\nruntimeRoot=%s\ntexmfRoot=%s\nprofileRoot=%s\nruntimeHasWorkerHost=%d runtimeHasXetexdaemon=%d runtimeHasDvipdfmxDll=%d runtimeHasDvisvgmDll=%d profileHasWarmup=%d\n",
         repo.constData(), runtime.constData(), texmf.constData(), profile.constData(),
         QFileInfo::exists(runtimeDir.filePath("bin/windows/stemtex-worker-host.exe")) ? 1 : 0,
         QFileInfo::exists(runtimeDir.filePath("bin/windows/xetexdaemon.exe")) ? 1 : 0,
         QFileInfo::exists(runtimeDir.filePath("bin/windows/dvipdfmxdaemon.dll")) ? 1 : 0,
         QFileInfo::exists(runtimeDir.filePath("bin/windows/dvisvgmdaemon.dll")) ? 1 : 0,
         QFileInfo::exists(QDir(QString::fromUtf8(profile)).filePath("warmup.tex")) ? 1 : 0);
  logLine(QString("repoRoot=%1").arg(QString::fromUtf8(repo)));
  logLine(QString("runtimeRoot=%1").arg(QString::fromUtf8(runtime)));
  logLine(QString("texmfRoot=%1").arg(QString::fromUtf8(texmf)));
  logLine(QString("profileRoot=%1").arg(QString::fromUtf8(profile)));
  StemTeXConfig cfg{};
  cfg.repo_root_utf8 = repo.constData();
  cfg.runtime_root_utf8 = runtime.constData();
  cfg.texmf_root_utf8 = texmf.constData();
  cfg.profile_root_utf8 = profile.constData();
  cfg.request_timeout_ms = 90000;
  cfg.xdvipdfmx_timeout_ms = 90000;
  cfg.spare_worker_count = 0;

  StemTeXErrorCode code = STEMTEX_OK;
  char *error = nullptr;
  StemTeXRenderer *renderer = stemtex_renderer_create(&cfg, &code, &error);
  if (!renderer) {
    fprintf(stderr, "create failed code=%d: %s\n", (int)code, error ? error : "");
    logLine(QString("create failed code=%1: %2").arg((int)code).arg(error ? QString::fromUtf8(error) : QString()));
    stemtex_renderer_free_string(error);
    return 1;
  }
  logLine(QString("renderer version=%1 abi=%2").arg(stemtex_renderer_version(), stemtex_renderer_abi_version()));

  QByteArray snippet = defaultSnippet().toUtf8();
  StemTeXRenderOutputResult pdfResult{};
  int ok = stemtex_renderer_render_block(renderer, snippet.constData(), 360.5, kDefaultFontSizePt, STEMTEX_OUTPUT_PDF, &pdfResult,
                                          &code, &error);
  if (!ok) {
    fprintf(stderr, "PDF render failed code=%d: %s\n", (int)code, error ? error : "");
    logLine(QString("PDF render failed code=%1: %2").arg((int)code).arg(error ? QString::fromUtf8(error) : QString()));
    stemtex_renderer_free_string(error);
    stemtex_renderer_destroy(renderer);
    return 1;
  }

  QString pdfPath = QString::fromUtf8(pdfResult.output_path_utf8);
  QString summary = QString::fromUtf8(pdfResult.summary_json_utf8);
  QPdfDocument pdf;
  QPdfDocument::Error pdfError = pdf.load(pdfPath);
  int pages = pdf.pageCount();
  QSizeF pageSize = pages > 0 ? pdf.pagePointSize(0) : QSizeF();
  CroppedPreview cropped = renderPdfPreview(pdfPath, 300, 8.0);
  printf("pdf=%s\nsummary=%s\nqtPdfError=%d pages=%d pagePoints=%.2fx%.2f croppedPixels=%dx%d\n",
         pdfPath.toUtf8().constData(), summary.toUtf8().constData(),
         (int)pdfError, pages, pageSize.width(), pageSize.height(), cropped.image.width(), cropped.image.height());
  logLine(QString("pdf=%1").arg(pdfPath));
  logLine(QString("summary=%1").arg(summary));
  logLine(QString("qtPdfError=%1 pages=%2 pagePoints=%3x%4 croppedPixels=%5x%6")
              .arg((int)pdfError)
              .arg(pages)
              .arg(pageSize.width())
              .arg(pageSize.height())
              .arg(cropped.image.width())
              .arg(cropped.image.height()));
  if (!summary.contains("\"xdvipdfmxMode\":\"daemon-dll\"") &&
      !summary.contains("\"xdvipdfmxMode\":\"dll\"") &&
      !summary.contains("\"xdvipdfmxMode\":\"process-isolated\"")) {
    fprintf(stderr, "expected a supported xdvipdfmxMode, got summary=%s\n", summary.toUtf8().constData());
    logLine(QString("expected supported xdvipdfmxMode"));
    stemtex_renderer_free_output_result(&pdfResult);
    stemtex_renderer_destroy(renderer);
    return 1;
  }

  StemTeXRenderOutputResult svgResult{};
  ok = stemtex_renderer_render_block(renderer, snippet.constData(), 360.5, kDefaultFontSizePt, STEMTEX_OUTPUT_SVG, &svgResult, &code,
                                      &error);
  if (!ok) {
    fprintf(stderr, "SVG render failed code=%d: %s\n", (int)code, error ? error : "");
    logLine(QString("SVG render failed code=%1: %2").arg((int)code).arg(error ? QString::fromUtf8(error) : QString()));
    stemtex_renderer_free_string(error);
    stemtex_renderer_free_output_result(&pdfResult);
    stemtex_renderer_destroy(renderer);
    return 1;
  }
  QString svgPath = QString::fromUtf8(svgResult.output_path_utf8);
  QString svgSummary = QString::fromUtf8(svgResult.summary_json_utf8);
  QSizeF svgSize = svgPointSize(svgPath);
  CroppedPreview svgPreview = renderSvgPreview(svgPath, 300, 8.0);
  printf("svg=%s\nsummary=%s\nsvgPreviewPixels=%dx%d\n", svgPath.toUtf8().constData(),
         svgSummary.toUtf8().constData(), svgPreview.image.width(), svgPreview.image.height());
  logLine(QString("svg=%1").arg(svgPath));
  logLine(QString("svgSummary=%1").arg(svgSummary));
  logLine(QString("svgPoints=%1x%2 svgPreviewPixels=%3x%4")
              .arg(svgSize.width())
              .arg(svgSize.height())
              .arg(svgPreview.image.width())
              .arg(svgPreview.image.height()));
  if (!svgSummary.contains("\"dvisvgmMode\":\"daemon-dll\"") || svgPreview.image.isNull()) {
    fprintf(stderr, "expected dvisvgm SVG output, got summary=%s\n", svgSummary.toUtf8().constData());
    logLine(QString("expected dvisvgm SVG output"));
    stemtex_renderer_free_output_result(&svgResult);
    stemtex_renderer_free_output_result(&pdfResult);
    stemtex_renderer_destroy(renderer);
    return 1;
  }
  if (pageSize.isValid() && svgSize.isValid() &&
      (std::abs(pageSize.width() - svgSize.width()) > 0.25 ||
       std::abs(pageSize.height() - svgSize.height()) > 0.25)) {
    fprintf(stderr, "SVG page size %.3fx%.3f does not match PDF page size %.3fx%.3f\n",
            svgSize.width(), svgSize.height(), pageSize.width(), pageSize.height());
    logLine(QString("SVG page size mismatch svg=%1x%2 pdf=%3x%4")
                .arg(svgSize.width())
                .arg(svgSize.height())
                .arg(pageSize.width())
                .arg(pageSize.height()));
    stemtex_renderer_free_output_result(&svgResult);
    stemtex_renderer_free_output_result(&pdfResult);
    stemtex_renderer_destroy(renderer);
    return 1;
  }
  const int expectedPreviewHeight = static_cast<int>(std::ceil(pageSize.height() * 300.0 / 72.0))
                                    + 2 * qRound(8.0 * 300.0 / 72.0);
  if (cropped.image.height() != expectedPreviewHeight) {
    logLine(QString("preview lost logical page height: expected=%1 actual=%2")
                .arg(expectedPreviewHeight).arg(cropped.image.height()));
    stemtex_renderer_free_output_result(&svgResult);
    stemtex_renderer_free_output_result(&pdfResult);
    stemtex_renderer_destroy(renderer);
    return 1;
  }
  if (!cropped.image.isNull() && !svgPreview.image.isNull() &&
      (std::abs(cropped.image.width() - svgPreview.image.width()) > 8 ||
       std::abs(cropped.image.height() - svgPreview.image.height()) > 8)) {
    fprintf(stderr, "SVG preview crop %dx%d does not match PDF preview crop %dx%d\n",
            svgPreview.image.width(), svgPreview.image.height(), cropped.image.width(), cropped.image.height());
    logLine(QString("SVG preview crop mismatch svg=%1x%2 pdf=%3x%4")
                .arg(svgPreview.image.width())
                .arg(svgPreview.image.height())
                .arg(cropped.image.width())
                .arg(cropped.image.height()));
    stemtex_renderer_free_output_result(&svgResult);
    stemtex_renderer_free_output_result(&pdfResult);
    stemtex_renderer_destroy(renderer);
    return 1;
  }
  stemtex_renderer_free_output_result(&svgResult);
  stemtex_renderer_free_output_result(&pdfResult);
  stemtex_renderer_destroy(renderer);
  return pdfError == QPdfDocument::Error::None && pages > 0 && !svgPreview.image.isNull() ? 0 : 1;
}

int runLuaSmoke(const stemtex::LuaBackendConfig &config) {
  qInfo().noquote() << "LuaHBTeX texmfRoot =" << config.texmfRoot;
  stemtex::LuaBackend backend(config);
  QString error;
  if (!backend.initialize({}, &error)) {
    qCritical().noquote() << error;
    return 1;
  }
  for (const bool svg : {false, true}) {
    const auto result = backend.render(defaultSnippet().toUtf8(), 360.5, kDefaultFontSizePt, svg);
    if (!result.ok) {
      qCritical().noquote() << result.error;
      return 1;
    }
    const auto preview = svg ? renderSvgPreview(result.outputPath, 300, 8.0)
                             : renderPdfPreview(result.outputPath, 300, 8.0);
    if (preview.image.isNull()) {
      qCritical().noquote() << "Cannot preview" << result.outputPath;
      return 1;
    }
    qInfo().noquote() << result.summary;
  }
  return 0;
}

}  // namespace

class MainWindow : public QMainWindow {
 public:
  MainWindow(QString repoRoot, QString runtimeRoot, QString texmfRoot, stemtex::InstalledEngines engines,
             bool startWithLua, QString luaEnginePath, QString initialProfileRoot)
      : repo_root_(std::move(repoRoot)),
        runtime_root_(normalizeRuntimeRoot(runtimeRoot)),
        texmf_root_(texmfRoot.isEmpty() ? defaultTexmfRoot(runtime_root_) : normalizeTexmfRoot(texmfRoot)),
        lua_engine_path_(std::move(luaEnginePath)) {
    xetex_texmf_root_ = texmf_root_;
    if (engines.luahbtex) {
      const bool useProvidedTree = startWithLua || stemtex::hasLuaLatexTree(texmfRoot);
      lua_texmf_root_ = findLuaTexmfRoot(runtime_root_, useProvidedTree ? texmfRoot : QString());
    }
    if (QDir(xetex_texmf_root_) == QDir(stemtex::bundledLuaTexmfRoot(runtime_root_))) xetex_texmf_root_ = runtime_root_;
    if (startWithLua) texmf_root_ = lua_texmf_root_;
    setWindowTitle("StemTeX Renderer GUI");
    resize(1180, 760);

    auto *central = new QWidget(this);
    auto *rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(10, 10, 10, 10);
    rootLayout->setSpacing(8);

    auto *toolbar = new QVBoxLayout();
    toolbar->setSpacing(6);
    auto *layoutRow = new QHBoxLayout();
    layoutRow->setSpacing(8);
    auto *runtimeRow = new QHBoxLayout();
    runtimeRow->setSpacing(8);
    auto *actionRow = new QHBoxLayout();
    actionRow->setSpacing(8);
    engineCombo_ = new QComboBox(central);
    if (engines.xetex) engineCombo_->addItem("XeTeX", false);
    if (engines.luahbtex) engineCombo_->addItem(QStringLiteral("LuaHBTeX（实验）"), true);
    engineCombo_->setCurrentIndex(engineCombo_->findData(startWithLua));
    auto *widthLabel = new QLabel("版心宽度", central);
    widthSlider_ = new QSlider(Qt::Horizontal, central);
    widthSlider_->setRange(widthToSliderValue(30.0), widthToSliderValue(450.0));
    widthSlider_->setSingleStep(widthToSliderValue(0.5));
    widthSlider_->setPageStep(widthToSliderValue(10.0));
    widthSlider_->setValue(widthToSliderValue(360.0));
    widthSpin_ = new QDoubleSpinBox(central);
    widthSpin_->setRange(30.0, 450.0);
    widthSpin_->setSingleStep(0.5);
    widthSpin_->setDecimals(1);
    widthSpin_->setSuffix(" pt");
    widthSpin_->setValue(360.0);
    fontSizeSpin_ = new QDoubleSpinBox(central);
    fontSizeSpin_->setRange(1.0, 200.0);
    fontSizeSpin_->setSingleStep(0.5);
    fontSizeSpin_->setDecimals(1);
    fontSizeSpin_->setSuffix(" pt");
    fontSizeSpin_->setValue(kDefaultFontSizePt);
    dpiSpin_ = new QSpinBox(central);
    dpiSpin_->setRange(72, 1152);
    dpiSpin_->setSingleStep(24);
    dpiSpin_->setSuffix(" dpi");
    dpiSpin_->setValue(300);
    paddingSpin_ = new QDoubleSpinBox(central);
    paddingSpin_->setRange(0.0, 24.0);
    paddingSpin_->setSingleStep(0.5);
    paddingSpin_->setDecimals(1);
    paddingSpin_->setSuffix(" pt");
    paddingSpin_->setValue(8.0);
    texmfLabel_ = new QLabel(QFileInfo(texmf_root_).fileName(), central);
    texmfLabel_->setToolTip(texmf_root_);
    texmfButton_ = new QPushButton("TeXLive...", central);
    profileCombo_ = new QComboBox(central);
    reloadProfiles();
    if (!initialProfileRoot.isEmpty()) {
      ProfileEntry initial;
      if (rendererProfileInfo(initialProfileRoot, &initial, nullptr) &&
          profileSupportsEngine(initial.path, repo_root_, usingLua())) {
        int index = profileCombo_->findData(initial.path);
        if (index < 0) {
          profileCombo_->addItem(initial.name, initial.path);
          index = profileCombo_->count() - 1;
        }
        profileCombo_->setCurrentIndex(index);
      }
    }
    profileCreatorButton_ = new QPushButton(QStringLiteral("Profile..."), central);
    clearXdvButton_ = new QPushButton(QStringLiteral("清空 XDV"), central);
    clearXdvButton_->setToolTip(QStringLiteral("删除当前 Profile 的 XDV 与字体缓存并重新生成"));
    encodingCombo_ = new QComboBox(central);
    encodingCombo_->addItems({"UTF-8", "GBK", "Big5"});
    encodingCombo_->setCurrentText("UTF-8");
    outputCombo_ = new QComboBox(central);
    outputCombo_->addItem("PDF", STEMTEX_OUTPUT_PDF);
    outputCombo_->addItem("SVG", STEMTEX_OUTPUT_SVG);
    outputCombo_->setCurrentIndex(0);
    renderButton_ = new QPushButton("排版", central);
    copyImageButton_ = new QPushButton("复制图像", central);
    copyImageButton_->setEnabled(false);
    saveImageButton_ = new QPushButton("保存图像", central);
    saveImageButton_->setEnabled(false);
    openButton_ = new QPushButton("打开 PDF", central);
    openButton_->setEnabled(false);
    layoutRow->addWidget(widthLabel);
    layoutRow->addWidget(widthSlider_, 1);
    layoutRow->addWidget(widthSpin_);
    layoutRow->addWidget(new QLabel("字号", central));
    layoutRow->addWidget(fontSizeSpin_);
    layoutRow->addWidget(new QLabel("DPI", central));
    layoutRow->addWidget(dpiSpin_);
    layoutRow->addWidget(new QLabel("裁切余量", central));
    layoutRow->addWidget(paddingSpin_);
    toolbar->addLayout(layoutRow);

    runtimeRow->addWidget(new QLabel(QStringLiteral("引擎"), central));
    runtimeRow->addWidget(engineCombo_);
    runtimeRow->addWidget(new QLabel("TeXLive", central));
    runtimeRow->addWidget(texmfLabel_);
    runtimeRow->addWidget(texmfButton_);
    runtimeRow->addWidget(new QLabel("Profile", central));
    runtimeRow->addWidget(profileCombo_);
    runtimeRow->addWidget(profileCreatorButton_);
    runtimeRow->addWidget(clearXdvButton_);
    runtimeRow->addStretch(1);
    toolbar->addLayout(runtimeRow);
    actionRow->addWidget(new QLabel("输入编码", central));
    actionRow->addWidget(encodingCombo_);
    actionRow->addWidget(new QLabel("Output", central));
    actionRow->addWidget(outputCombo_);
    actionRow->addStretch(1);
    actionRow->addWidget(renderButton_);
    actionRow->addWidget(copyImageButton_);
    actionRow->addWidget(saveImageButton_);
    actionRow->addWidget(openButton_);
    toolbar->addLayout(actionRow);
    rootLayout->addLayout(toolbar);

    auto *splitter = new QSplitter(Qt::Horizontal, central);
    editor_ = new QsciScintilla(splitter);
    editor_->setUtf8(true);
    editor_->setText(defaultSnippet());
    editor_->setWrapMode(QsciScintilla::WrapWord);
    editor_->setMarginLineNumbers(0, true);
    editor_->setMarginWidth(0, "0000");
    editor_->setBraceMatching(QsciScintilla::SloppyBraceMatch);
    editor_->setCaretLineVisible(true);
    editor_->setCaretLineBackgroundColor(QColor(245, 248, 255));
    editor_->setAutoIndent(true);
    editor_->setIndentationsUseTabs(false);
    editor_->setIndentationWidth(2);
    editor_->setTabWidth(2);
    editor_->setFolding(QsciScintilla::BoxedTreeFoldStyle);
    QFont editorFont("Consolas", 11);
    editor_->setFont(editorFont);
    auto *lexer = new QsciLexerTeX(editor_);
    lexer->setDefaultFont(editorFont);
    lexer->setColor(QColor(34, 34, 34), QsciLexerTeX::Default);
    lexer->setColor(QColor(0, 92, 175), QsciLexerTeX::Command);
    lexer->setColor(QColor(105, 58, 8), QsciLexerTeX::Special);
    lexer->setColor(QColor(100, 70, 160), QsciLexerTeX::Group);
    lexer->setColor(QColor(20, 120, 70), QsciLexerTeX::Symbol);
    lexer->setColor(QColor(34, 34, 34), QsciLexerTeX::Text);
    editor_->setLexer(lexer);

    auto *previewShell = new QWidget(splitter);
    auto *previewLayout = new QVBoxLayout(previewShell);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    previewLayout->setSpacing(6);
    croppedPreview_ = new QLabel(previewShell);
    croppedPreview_->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    croppedPreview_->setMinimumSize(240, 240);
    croppedPreview_->setStyleSheet("QLabel { background: #808080; border: 1px solid #606060; padding: 12px; }");
    previewWarning_ = new QLabel("!", croppedPreview_);
    previewWarning_->setAlignment(Qt::AlignCenter);
    previewWarning_->setFixedSize(28, 28);
    previewWarning_->setStyleSheet(
        "QLabel { background: #b3261e; color: white; border: 1px solid #7f1d1d; border-radius: 14px; "
        "font-weight: 700; padding: 0; }");
    previewWarning_->hide();
    details_ = new QTextBrowser(previewShell);
    details_->setMaximumHeight(110);
    previewLayout->addWidget(croppedPreview_, 1);
    previewLayout->addWidget(details_);

    splitter->addWidget(editor_);
    splitter->addWidget(previewShell);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    rootLayout->addWidget(splitter, 1);
    setCentralWidget(central);
    engineStatusLabel_ = new QLabel(this);
    engineStatusLabel_->setTextFormat(Qt::RichText);
    engineStatusLabel_->setMinimumWidth(180);
    startupProgress_ = new QProgressBar(this);
    startupProgress_->setRange(0, 0);
    startupProgress_->setTextVisible(false);
    startupProgress_->setFixedWidth(120);
    startupProgress_->hide();
    startupTimingLabel_ = new QLabel(this);
    startupTimingLabel_->setTextFormat(Qt::PlainText);
    startupTimingLabel_->setMinimumWidth(420);
    statusBar()->addWidget(startupProgress_);
    statusBar()->addWidget(engineStatusLabel_);
    statusBar()->addWidget(startupTimingLabel_, 1);
    startupTimingTimer_ = new QTimer(this);
    startupTimingTimer_->setInterval(100);
    connect(startupTimingTimer_, &QTimer::timeout, this, [this]() { updateStartupTimingDisplay(); });
    enginePollTimer_ = new QTimer(this);
    enginePollTimer_->setInterval(500);
    connect(enginePollTimer_, &QTimer::timeout, this, [this]() { refreshEngineStatus(); });
    autoRenderTimer_ = new QTimer(this);
    autoRenderTimer_->setSingleShot(true);
    autoRenderTimer_->setInterval(250);
    connect(autoRenderTimer_, &QTimer::timeout, this, [this]() { renderSnippet(); });
    connect(editor_, &QsciScintilla::textChanged, this, [this]() { scheduleAutoRender(); });

    connect(widthSlider_, &QSlider::valueChanged, this, [this](int value) {
      QSignalBlocker blocker(widthSpin_);
      widthSpin_->setValue(sliderValueToWidth(value));
      updatePreviewMinimumWidth(widthSpin_->value());
      scheduleAutoRender();
    });
    connect(widthSpin_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
      QSignalBlocker blocker(widthSlider_);
      widthSlider_->setValue(widthToSliderValue(value));
      updatePreviewMinimumWidth(value);
      scheduleAutoRender();
    });
    connect(fontSizeSpin_, &QDoubleSpinBox::valueChanged, this, [this](double) { scheduleAutoRender(); });
    connect(dpiSpin_, &QSpinBox::valueChanged, this, [this](int) { rerenderLastPreview(); });
    connect(paddingSpin_, &QDoubleSpinBox::valueChanged, this, [this](double) { rerenderLastPreview(); });
    connect(encodingCombo_, &QComboBox::currentTextChanged, this, [this](const QString &) { scheduleAutoRender(); });
    connect(outputCombo_, &QComboBox::currentIndexChanged, this, [this](int) { scheduleAutoRender(); });
    connect(texmfButton_, &QPushButton::clicked, this, [this]() { chooseTexmfRoot(); });
    connect(engineCombo_, &QComboBox::currentIndexChanged, this, [this](int) { switchEngine(); });
    connect(profileCombo_, &QComboBox::currentIndexChanged, this, [this](int) { switchProfile(); });
    connect(profileCreatorButton_, &QPushButton::clicked, this, [this]() { openProfileCreator(); });
    connect(clearXdvButton_, &QPushButton::clicked, this, [this]() { clearProfileXdvCache(); });
    connect(renderButton_, &QPushButton::clicked, this, [this]() {
      if (autoRenderTimer_) autoRenderTimer_->stop();
      renderSnippet();
    });
    connect(copyImageButton_, &QPushButton::clicked, this, [this]() { copyPreviewImage(); });
    connect(saveImageButton_, &QPushButton::clicked, this, [this]() { savePreviewImage(); });
    connect(openButton_, &QPushButton::clicked, this, [this]() {
      if (!hasCurrentOutput()) return;
      const auto output = lastOutput_;
      if (QDesktopServices::openUrl(QUrl::fromLocalFile(output->path)))
        output->opened = true;
      else
        statusBar()->showMessage(QStringLiteral("无法打开当前排版结果。"), 5000);
    });

    updateEngineStatus(false, spareReady_, spareTarget_);
    setUiReady(true);
    updatePreviewMinimumWidth(widthSpin_->value());
    startBackgroundWorker();
    initializeRenderer(true);
  }

  ~MainWindow() override {
    shuttingDown_.store(true);
    stopRenderer(false);
    stopBackgroundWorker();
  }

 private:
  struct PreviewOutput {
    PreviewOutput(QString path, QString format, uint64_t requestId)
        : path(std::move(path)), format(std::move(format)), requestId(requestId) {}

    ~PreviewOutput() {
      // An external viewer may still be using a path handed off by Open.
      if (!opened && !path.isEmpty()) QFile::remove(path);
    }

    QString path;
    QString format;
    uint64_t requestId;
    bool opened = false;
  };

  struct StartupProgressContext {
    MainWindow *window = nullptr;
    uint64_t generation = 0;
  };

  struct StartupTimingEntry {
    QString label;
    qint64 durationMs = 0;
  };

  static void startupProgressCallback(StemTeXStartupStage stage, const char *message_utf8, void *user_data) {
    auto *context = static_cast<StartupProgressContext *>(user_data);
    if (!context || !context->window) return;
    MainWindow *window = context->window;
    const uint64_t generation = context->generation;
    const QString message = message_utf8 ? QString::fromUtf8(message_utf8) : QString();
    QMetaObject::invokeMethod(window, [window, generation, stage, message]() {
      if (window->shuttingDown_.load() || generation != window->rendererGeneration_.load()) return;
      window->showStartupProgress(stage, message);
    }, Qt::QueuedConnection);
  }

  QString startupStageLabel(StemTeXStartupStage stage) const {
    switch (stage) {
      case STEMTEX_STARTUP_VALIDATING:
        return QStringLiteral("配置");
      case STEMTEX_STARTUP_CHECKING_FORMAT:
        return QStringLiteral("format");
      case STEMTEX_STARTUP_GENERATING_FORMAT:
        return QStringLiteral("生成 format");
      case STEMTEX_STARTUP_GENERATING_PROFILE_XDV:
        return QStringLiteral("生成 Profile XDV");
      case STEMTEX_STARTUP_LOADING_PROFILE:
        return QStringLiteral("Profile/转换器");
      case STEMTEX_STARTUP_STARTING_WORKER:
        return usingLua() ? QStringLiteral("LuaHBTeX worker") : QStringLiteral("XeTeX worker");
      case STEMTEX_STARTUP_READY:
      default:
        return QStringLiteral("完成");
    }
  }

  QString startupDuration(qint64 durationMs) const {
    return QStringLiteral("%1s").arg(qMax<qint64>(0, durationMs) / 1000.0, 0, 'f', 2);
  }

  QString completedStartupTimeline(qint64 totalMs = -1) const {
    QStringList parts;
    for (const StartupTimingEntry &entry : startupTimingEntries_) {
      parts.push_back(QStringLiteral("%1 %2").arg(entry.label, startupDuration(entry.durationMs)));
    }
    if (totalMs >= 0) parts.push_back(QStringLiteral("总计 %1").arg(startupDuration(totalMs)));
    return parts.join(QStringLiteral("  ·  "));
  }

  void completeCurrentStartupStage(qint64 nowMs) {
    if (!startupTimingActive_) return;
    startupTimingEntries_.push_back(
        {startupStageLabel(currentStartupStage_), qMax<qint64>(0, nowMs - currentStartupStageStartedMs_)});
  }

  void updateStartupTimingDisplay() {
    if (!startupTimingLabel_ || !startupTimingActive_ || !startupClock_.isValid()) return;
    const qint64 nowMs = startupClock_.elapsed();
    QString timeline = completedStartupTimeline();
    const QString current = QStringLiteral("%1 %2…")
                                .arg(startupStageLabel(currentStartupStage_),
                                     startupDuration(nowMs - currentStartupStageStartedMs_));
    if (!timeline.isEmpty()) timeline += QStringLiteral("  ·  ");
    timeline += current;
    startupTimingLabel_->setText(timeline);
    startupTimingLabel_->setToolTip(currentStartupDetail_.isEmpty()
                                        ? timeline
                                        : currentStartupDetail_ + QStringLiteral("\n") + timeline);
  }

  void beginStartupProgress() {
    startupTimingEntries_.clear();
    startupFinalTimeline_.clear();
    currentStartupDetail_.clear();
    startupClock_.start();
    startupTimingActive_ = true;
    currentStartupStage_ = STEMTEX_STARTUP_VALIDATING;
    currentStartupStageStartedMs_ = 0;
    if (startupProgress_) startupProgress_->show();
    if (startupTimingTimer_) startupTimingTimer_->start();
    updateEngineStatus(false, 0, spareTarget_);
    updateStartupTimingDisplay();
  }

  void finishStartupProgress() {
    if (!startupTimingActive_ || !startupClock_.isValid()) return;
    const qint64 totalMs = startupClock_.elapsed();
    completeCurrentStartupStage(totalMs);
    startupTimingActive_ = false;
    if (startupTimingTimer_) startupTimingTimer_->stop();
    if (startupProgress_) startupProgress_->hide();
    startupFinalTimeline_ = completedStartupTimeline(totalMs);
    if (startupTimingLabel_) {
      startupTimingLabel_->setText(startupFinalTimeline_);
      startupTimingLabel_->setToolTip(startupFinalTimeline_);
    }
  }

  void cancelStartupProgress() {
    startupTimingActive_ = false;
    startupTimingEntries_.clear();
    startupFinalTimeline_.clear();
    currentStartupDetail_.clear();
    if (startupTimingTimer_) startupTimingTimer_->stop();
    if (startupProgress_) startupProgress_->hide();
    if (startupTimingLabel_) {
      startupTimingLabel_->clear();
      startupTimingLabel_->setToolTip(QString());
    }
  }

  void showStartupProgress(StemTeXStartupStage stage, const QString &detail = QString()) {
    if (stage == STEMTEX_STARTUP_READY) {
      finishStartupProgress();
      return;
    }
    if (!startupTimingActive_) beginStartupProgress();
    if (stage == STEMTEX_STARTUP_GENERATING_FORMAT && currentStartupStage_ != stage) {
      startupTimingEntries_.clear();
      startupFinalTimeline_.clear();
      startupClock_.restart();
      currentStartupStage_ = stage;
      currentStartupStageStartedMs_ = 0;
      currentStartupDetail_ = detail;
      if (startupProgress_) startupProgress_->show();
      updateStartupTimingDisplay();
      return;
    }
    const qint64 nowMs = startupClock_.elapsed();
    if (stage != currentStartupStage_) {
      completeCurrentStartupStage(nowMs);
      currentStartupStage_ = stage;
      currentStartupStageStartedMs_ = nowMs;
    }
    currentStartupDetail_ = detail;
    if (startupProgress_) startupProgress_->show();
    updateStartupTimingDisplay();
  }

  void startBackgroundWorker() {
    backgroundWorker_ = std::thread([this]() { backgroundLoop(); });
  }

  bool postBackground(std::function<void()> task) {
    {
      std::lock_guard<std::mutex> lock(backgroundMutex_);
      if (backgroundStop_) return false;
      backgroundQueue_.push_back(std::move(task));
    }
    backgroundCv_.notify_one();
    return true;
  }

  void backgroundLoop() {
    while (true) {
      std::function<void()> task;
      {
        std::unique_lock<std::mutex> lock(backgroundMutex_);
        backgroundCv_.wait(lock, [this]() { return backgroundStop_ || !backgroundQueue_.empty(); });
        if (backgroundStop_ && backgroundQueue_.empty()) return;
        task = std::move(backgroundQueue_.front());
        backgroundQueue_.pop_front();
      }
      task();
    }
  }

  void stopBackgroundWorker() {
    {
      std::lock_guard<std::mutex> lock(backgroundMutex_);
      backgroundStop_ = true;
    }
    backgroundCv_.notify_all();
    if (backgroundWorker_.joinable()) backgroundWorker_.join();
  }

  void setUiReady(bool ready) {
    bool lua = usingLua();
    bool hasProfile = profileCombo_ && profileCombo_->currentIndex() >= 0;
    renderButton_->setEnabled(hasProfile);
    if (clearXdvButton_) clearXdvButton_->setEnabled(!lua && ready && hasProfile);
    if (profileCombo_) profileCombo_->setEnabled(profileCombo_->count() > 0);
    if (profileCreatorButton_) profileCreatorButton_->setEnabled(!profileCreatorProcess_);
    if (encodingCombo_) {
      if (lua) encodingCombo_->setCurrentText("UTF-8");
      encodingCombo_->setEnabled(!lua);
    }
    if (outputCombo_) outputCombo_->setEnabled(true);
  }

  bool hasCurrentOutput() const {
    return lastOutput_ && !lastOutput_->path.isEmpty() && lastOutput_->requestId == latestUiRequestId_.load();
  }

  void updateOutputActions() {
    const bool current = hasCurrentOutput();
    const bool ready = current && !lastPreview_.isNull();
    copyImageButton_->setEnabled(ready);
    saveImageButton_->setEnabled(ready);
    openButton_->setEnabled(current);
    const QString format = current ? lastOutput_->format.toUpper() : selectedOutputFormatText();
    openButton_->setText(QString("打开 %1").arg(format));
    croppedPreview_->setToolTip(!current && !lastPreview_.isNull()
        ? QStringLiteral("这是上一次的预览。当前内容排版成功后可保存、复制或打开。") : QString());
  }

  uint64_t invalidateCurrentOutput() {
    const uint64_t requestId = ++latestUiRequestId_;
    updateOutputActions();
    return requestId;
  }

  void scheduleAutoRender() {
    if (shuttingDown_.load() || !autoRenderTimer_) return;
    invalidateCurrentOutput();
    if (!profileCombo_ || profileCombo_->currentIndex() < 0) return;
    if (!hasRenderer()) {
      pendingStartupRender_ = true;
      return;
    }
    autoRenderTimer_->start();
  }

  StemTeXOutputFormat selectedOutputFormat() const {
    int value = outputCombo_ ? outputCombo_->currentData().toInt() : STEMTEX_OUTPUT_PDF;
    return value == STEMTEX_OUTPUT_SVG ? STEMTEX_OUTPUT_SVG : STEMTEX_OUTPUT_PDF;
  }

  QString selectedOutputFormatText() const {
    return selectedOutputFormat() == STEMTEX_OUTPUT_SVG ? "SVG" : "PDF";
  }

  QString lightHtml(bool ok) const {
    return QString("<span style=\"color:%1;font-size:14px;\">&#9679;</span>").arg(ok ? "#179c48" : "#c62828");
  }

  void updateEngineStatus(bool primaryOk, int spareReady, int spareTarget, const QString &note = QString()) {
    spareReady_ = qMax(0, spareReady);
    spareTarget_ = qMax(0, spareTarget);
    QString engineText = primaryOk ? "primary ready" : (startupTimingActive_ ? "renderer initializing" : "primary unavailable");
    if (usingLua() && luaRendering_.load()) engineText = "rendering";
    engineText.prepend(usingLua() ? "LuaHBTeX · " : "XeTeX · ");
    QString text = lightHtml(primaryOk);
    text += QString(" <span style=\"color:#333;\">%1</span>").arg(engineText);
    if (!usingLua()) text += QString(" <span style=\"color:#777;\">spares %1/%2</span>").arg(spareReady_).arg(spareTarget_);
    text += " ";
    for (int i = 0; i < spareTarget_; ++i) {
      text += lightHtml(i < spareReady_);
    }
    QString shownNote = note;
    if (!shownNote.isEmpty()) {
      engineNote_ = shownNote;
      text += QString(" <span style=\"color:#555;\">%1</span>").arg(shownNote.toHtmlEscaped());
    } else {
      engineNote_.clear();
    }
    engineStatusLabel_->setText(text);
  }

  QString snapshotNote(const StemTeXEngineSnapshot &snapshot, const QString &overrideNote = QString()) const {
    if (!overrideNote.isEmpty()) return overrideNote;
    QString note;
    switch (snapshot.stage) {
      case STEMTEX_STAGE_QUEUED: note = "latest request queued"; break;
      case STEMTEX_STAGE_TYPESETTING: note = "XeTeX typesetting"; break;
      case STEMTEX_STAGE_CONVERTING: note = "converting output"; break;
      case STEMTEX_STAGE_REBUILDING: note = "worker rebuilding"; break;
      case STEMTEX_STAGE_STOPPING: note = "renderer stopping"; break;
      case STEMTEX_STAGE_IDLE:
      default: note = "idle"; break;
    }
    if (snapshot.async_running) {
      note += QString(", running job %1").arg(QString::number(static_cast<qulonglong>(snapshot.running_job_id)));
    }
    if (snapshot.async_pending) {
      note += QString(", pending job %1").arg(QString::number(static_cast<qulonglong>(snapshot.pending_job_id)));
    }
    if (snapshot.spare_rebuilding) {
      note += ", rebuilding spare";
    }
    return note;
  }

  void refreshEngineStatus(const QString &overrideNote = QString()) {
    std::lock_guard<std::mutex> lock(rendererMutex_);
    if (usingLua()) {
      const bool ready = luaRenderer_ && luaRenderer_->ready();
      QString note = overrideNote;
      if (note.isEmpty() && luaRenderer_)
        note = QString("PID %1 · %2").arg(luaRenderer_->workerPid())
                   .arg(luaRendering_.load() ? QStringLiteral("正在排版/转换")
                                            : (ready ? QStringLiteral("等待输入") : QStringLiteral("下次排版将重启")));
      updateEngineStatus(ready, 0, 0, note);
      return;
    }
    if (!renderer_) return;
    StemTeXEngineSnapshot snapshot{};
    if (!stemtex_renderer_engine_snapshot(renderer_, &snapshot)) return;
    updateEngineStatus(snapshot.primary_ready != 0, snapshot.spare_ready, snapshot.spare_target,
                       snapshotNote(snapshot, overrideNote));
  }

  QString selectedProfileRoot() const {
    return profileCombo_ && profileCombo_->currentIndex() >= 0 ? profileCombo_->currentData().toString() : QString();
  }

  bool usingLua() const {
    return engineCombo_ && engineCombo_->currentData().toBool();
  }

  void reloadProfiles() {
    QString oldProfile = profileCombo_->currentData().toString();
    QString profileError;
    bool oldSignals = profileCombo_->blockSignals(true);
    profileCombo_->clear();
    for (const ProfileEntry &profile : profileRoots(repo_root_, &profileError, usingLua())) {
      profileCombo_->addItem(profile.name, profile.path);
    }
    if (!oldProfile.isEmpty() && profileCombo_->findData(oldProfile) < 0 &&
        profileSupportsEngine(oldProfile, repo_root_, usingLua())) {
      ProfileEntry active;
      if (rendererProfileInfo(oldProfile, &active, nullptr))
        profileCombo_->addItem(active.name, active.path);
    }
    int oldIndex = profileCombo_->findData(oldProfile);
    if (usingLua() && profileCombo_->findData(luaProfileRoot(repo_root_)) < 0 &&
        profileSupportsEngine(luaProfileRoot(repo_root_), repo_root_, true) &&
        QFileInfo::exists(QDir(luaProfileRoot(repo_root_)).filePath("preamble.tex"))) {
      profileCombo_->insertItem(0, "unicode-math", luaProfileRoot(repo_root_));
      if (oldIndex >= 0) ++oldIndex;
    }
    if (oldIndex >= 0) profileCombo_->setCurrentIndex(oldIndex);
    profileCombo_->blockSignals(oldSignals);
    profileCombo_->setToolTip(profileCombo_->count() == 0 ? profileError
        : QStringLiteral("只显示与当前引擎兼容的 Profile"));
    QString shown = QFileInfo(texmf_root_).fileName();
    if (shown.isEmpty()) shown = texmf_root_;
    texmfLabel_->setText(shown);
    texmfLabel_->setToolTip(QString("TeXLive package/font tree: %1\nDaemon runtime: %2").arg(texmf_root_, runtime_root_) +
        (usingLua() ? QString("\nLuaHBTeX: %1").arg(lua_engine_path_) : QString()));
  }

  void openProfileCreator() {
    QString executable = QDir(QCoreApplication::applicationDirPath()).filePath("stemtex-profile-creator.exe");
    if (!QFileInfo(executable).isExecutable()) {
      updateEngineStatus(hasRenderer(), spareReady_, spareTarget_,
                         QString("Profile Creator not found: %1").arg(executable));
      return;
    }
    if (profileCreatorProcess_ && profileCreatorProcess_->state() != QProcess::NotRunning) return;
    if (profileCreatorProcess_) profileCreatorProcess_->deleteLater();
    profileCreatorProcess_ = new QProcess(this);
    profileCreatorButton_->setEnabled(false);
    connect(profileCreatorProcess_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
      const QString previousProfile = selectedProfileRoot();
      reloadProfiles();
      profileCreatorProcess_->deleteLater();
      profileCreatorProcess_ = nullptr;
      setUiReady(hasRenderer());
      if (previousProfile != selectedProfileRoot()) switchProfile();
      else updateEngineStatus(hasRenderer(), spareReady_, spareTarget_, QString("Profile list refreshed"));
    });
    connect(profileCreatorProcess_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
      profileCreatorButton_->setEnabled(true);
      updateEngineStatus(hasRenderer(), spareReady_, spareTarget_,
                         QString("Cannot start Profile Creator: %1").arg(profileCreatorProcess_->errorString()));
    });
    profileCreatorProcess_->setProgram(executable);
    profileCreatorProcess_->setArguments({"--runtime", runtime_root_, "--texmf", texmf_root_,
                                          "--profiles", userProfilesRoot(),
                                          "--engine", usingLua() ? "luahbtex" : "xetex"});
    profileCreatorProcess_->setWorkingDirectory(QCoreApplication::applicationDirPath());
    profileCreatorProcess_->start();
  }

  void clearProfileXdvCache() {
    const QString profileRoot = selectedProfileRoot();
    if (profileRoot.isEmpty()) return;

    stopRenderer(true);
    clearProfileOutput();
    setUiReady(false);
    updateEngineStatus(false, 0, spareTarget_, QStringLiteral("正在清空 Profile XDV 与字体缓存"));
    const uint64_t generation = rendererGeneration_.load();
    const QString runtimeRoot = runtime_root_;
    const QString texmfRoot = texmf_root_;
    if (!postBackground([this, runtimeRoot, texmfRoot, profileRoot, generation]() {
      const QByteArray runtime = QDir::cleanPath(runtimeRoot).toUtf8();
      const QByteArray texmf = QDir::cleanPath(texmfRoot).toUtf8();
      const QByteArray profile = QDir::cleanPath(profileRoot).toUtf8();
      StemTeXConfig cfg{};
      cfg.runtime_root_utf8 = runtime.constData();
      cfg.texmf_root_utf8 = texmf.constData();
      cfg.profile_root_utf8 = profile.constData();
      StemTeXErrorCode code = STEMTEX_OK;
      char *error = nullptr;
      const int ok = stemtex_renderer_clear_profile_caches(&cfg, &code, &error);
      const QString errorText = error ? QString::fromUtf8(error) : QString();
      stemtex_renderer_free_string(error);
      QMetaObject::invokeMethod(this, [this, ok, code, errorText, generation]() {
        if (shuttingDown_.load() || generation != rendererGeneration_.load()) return;
        if (!ok) {
          setUiReady(true);
          updateEngineStatus(false, 0, spareTarget_,
                             QStringLiteral("清空 XDV/字体缓存失败，code %1").arg((int)code));
          details_->setPlainText(errorText);
          return;
        }
        updateEngineStatus(false, 0, spareTarget_, QStringLiteral("XDV 与字体缓存已清空，准备重新生成"));
        initializeRenderer(false);
      }, Qt::QueuedConnection);
    })) {
      setUiReady(true);
      updateEngineStatus(false, 0, spareTarget_, QStringLiteral("无法安排 XDV 清理任务"));
    }
  }

  void destroyRendererLater(StemTeXRenderer *renderer) {
    if (!renderer) return;
    if (postBackground([renderer]() {
      std::lock_guard<std::mutex> lock(gRendererLifecycleMutex);
      stemtex_renderer_destroy(renderer);
    })) {
      return;
    }
    std::lock_guard<std::mutex> lock(gRendererLifecycleMutex);
    stemtex_renderer_destroy(renderer);
  }

  void stopRenderer(bool asyncDestroy = true) {
    ++rendererGeneration_;
    invalidateCurrentOutput();
    enginePollTimer_->stop();
    if (autoRenderTimer_) autoRenderTimer_->stop();
    cancelStartupProgress();
    pendingStartupRender_ = false;
    StemTeXRenderer *renderer = nullptr;
    std::shared_ptr<stemtex::LuaBackend> lua;
    {
      std::lock_guard<std::mutex> lock(rendererMutex_);
      renderer = renderer_;
      renderer_ = nullptr;
      lua = std::move(luaRenderer_);
      luaInstalled_.store(false);
    }
    if (renderer) stemtex_renderer_cancel_current(renderer, nullptr, nullptr);
    if (lua) {
      lua->cancel();
      // QProcess and its owner are always destroyed on the background thread.
      postBackground([lua = std::move(lua)]() mutable {
        std::lock_guard<std::mutex> lifecycleLock(gRendererLifecycleMutex);
        lua.reset();
      });
    }
    if (asyncDestroy) {
      destroyRendererLater(renderer);
    } else if (renderer) {
      std::lock_guard<std::mutex> lifecycleLock(gRendererLifecycleMutex);
      stemtex_renderer_destroy(renderer);
    }
  }

  void clearProfileOutput() {
    lastOutput_.reset();
    lastPreview_ = QImage();
    lastPreviewDisplaySize_ = QSize();
    lastSummaryText_.clear();
    lastOutcomeMessage_.clear();
    lastOutcomeCode_ = STEMTEX_RENDER_OUTCOME_OK;
    lastIssueFlags_ = 0;
    croppedPreview_->clear();
    croppedPreview_->setText(QString());
    setPreviewWarning(STEMTEX_RENDER_OUTCOME_OK, 0, QString());
    details_->clear();
    updateOutputActions();
  }

  bool hasRenderer() const {
    std::lock_guard<std::mutex> lock(rendererMutex_);
    return usingLua() ? luaInstalled_.load() && luaRenderer_ != nullptr : renderer_ != nullptr;
  }

  StemTeXRenderer *currentRenderer() const {
    std::lock_guard<std::mutex> lock(rendererMutex_);
    return renderer_;
  }

  void installRenderer(StemTeXRenderer *renderer) {
    std::lock_guard<std::mutex> lock(rendererMutex_);
    if (renderer_) {
      std::lock_guard<std::mutex> lifecycleLock(gRendererLifecycleMutex);
      stemtex_renderer_destroy(renderer_);
    }
    renderer_ = renderer;
  }

  void chooseTexmfRoot() {
    QString selected = QFileDialog::getExistingDirectory(this, "Select TeXLive package/font tree", texmf_root_);
    if (selected.isEmpty()) return;
    QString normalized = normalizeTexmfRoot(selected);
    if (normalized == texmf_root_) return;
    stopRenderer();
    clearProfileOutput();
    texmf_root_ = normalized;
    if (usingLua()) lua_texmf_root_ = normalized;
    else xetex_texmf_root_ = normalized;
    reloadProfiles();
    setUiReady(true);
    updateEngineStatus(false, 0, spareTarget_, QString("texmf: %1").arg(texmf_root_));
    initializeRenderer(true);
  }

  void switchEngine() {
    stopRenderer(true);
    clearProfileOutput();
    if (usingLua()) {
      xetex_texmf_root_ = texmf_root_;
      xetex_profile_root_ = profileCombo_->currentData().toString();
      texmf_root_ = lua_texmf_root_;
    } else {
      lua_texmf_root_ = texmf_root_;
      lua_profile_root_ = selectedProfileRoot();
      texmf_root_ = xetex_texmf_root_;
    }
    reloadProfiles();
    const QString wantedProfile = usingLua() ? lua_profile_root_ : xetex_profile_root_;
    if (!wantedProfile.isEmpty()) {
      QSignalBlocker blocker(profileCombo_);
      const int index = profileCombo_->findData(wantedProfile);
      if (index >= 0) profileCombo_->setCurrentIndex(index);
    }
    setUiReady(false);
    initializeRenderer(true);
  }

  void switchProfile() {
    QString profileName = profileCombo_->currentText();
    stopRenderer(true);
    clearProfileOutput();
    updateEngineStatus(false, 0, spareTarget_, QString("profile: %1").arg(profileName));
    if (!profileCombo_ || profileCombo_->currentIndex() < 0) {
      setUiReady(true);
      return;
    }
    initializeRenderer(true);
  }

  void initializeRenderer(bool renderAfterInit) {
    if (usingLua()) {
      initializeLuaRenderer(renderAfterInit);
      return;
    }
    QString profileRoot = selectedProfileRoot();
    if (profileRoot.isEmpty()) {
      updateEngineStatus(false, 0, spareTarget_, "choose a profile");
      setUiReady(true);
      return;
    }
    setUiReady(false);
    beginStartupProgress();
    uint64_t generation = ++rendererGeneration_;
    QString repoRoot = repo_root_;
    QString runtimeRoot = runtime_root_;
    QString texmfRoot = texmf_root_;
    postBackground([this, repoRoot, runtimeRoot, texmfRoot, profileRoot, generation, renderAfterInit]() {
      if (shuttingDown_.load() || generation != rendererGeneration_.load()) return;
      QByteArray repo = QDir::cleanPath(repoRoot).toUtf8();
      QByteArray runtime = QDir::cleanPath(runtimeRoot).toUtf8();
      QByteArray texmf = QDir::cleanPath(texmfRoot).toUtf8();
      QByteArray profile = QDir::cleanPath(profileRoot).toUtf8();
      StemTeXConfig cfg{};
      cfg.repo_root_utf8 = repo.constData();
      cfg.runtime_root_utf8 = runtime.constData();
      cfg.texmf_root_utf8 = texmf.constData();
      cfg.profile_root_utf8 = profile.constData();
      cfg.request_timeout_ms = 90000;
      cfg.xdvipdfmx_timeout_ms = 90000;
      cfg.spare_worker_count = 0;
      cfg.delete_intermediates = 1;
      StemTeXErrorCode code = STEMTEX_OK;
      char *error = nullptr;
      StemTeXRenderer *renderer = nullptr;
      StartupProgressContext progressContext{this, generation};
      bool installed = false;
      bool stale = false;
      {
        std::lock_guard<std::mutex> lifecycleLock(gRendererLifecycleMutex);
        renderer = stemtex_renderer_create_with_progress(&cfg, &MainWindow::startupProgressCallback,
                                                         &progressContext, &code, &error);
        stale = shuttingDown_.load() || generation != rendererGeneration_.load();
        if (renderer && !stale) {
          std::lock_guard<std::mutex> rendererLock(rendererMutex_);
          // Switching engines can happen between the first generation check
          // and this lock. Never install a worker for the previous selection.
          stale = shuttingDown_.load() || generation != rendererGeneration_.load();
          if (!stale && !renderer_) {
            renderer_ = renderer;
            renderer = nullptr;
            installed = true;
          } else {
            stale = true;
          }
        }
        if (renderer && stale) {
          stemtex_renderer_destroy(renderer);
          renderer = nullptr;
        }
      }
      QString errorText = error ? QString::fromUtf8(error) : QString();
      stemtex_renderer_free_string(error);
      if (stale && !installed) return;
      QMetaObject::invokeMethod(this, [this, installed, code, errorText, generation, renderAfterInit]() {
        if (shuttingDown_.load() || generation != rendererGeneration_.load()) {
          return;
        }
        if (!installed) {
          finishStartupProgress();
          setUiReady(false);
          QString failure = QString("renderer init failed, code %1").arg((int)code);
          if (!startupFinalTimeline_.isEmpty()) failure += QStringLiteral(" · ") + startupFinalTimeline_;
          updateEngineStatus(false, 0, spareTarget_, failure);
          details_->setPlainText(errorText);
          return;
        }
        finishStartupProgress();
        setUiReady(true);
        refreshEngineStatus();
        enginePollTimer_->start();
        if (pendingStartupRender_) {
          pendingStartupRender_ = false;
          renderSnippet();
        } else if (renderAfterInit) {
          scheduleAutoRender();
        }
      }, Qt::QueuedConnection);
    });
  }

  void initializeLuaRenderer(bool renderAfterInit) {
    if (selectedProfileRoot().isEmpty()) {
      updateEngineStatus(false, 0, 0, "choose a LuaHBTeX profile");
      setUiReady(true);
      return;
    }
    setUiReady(false);
    beginStartupProgress();
    luaInstalled_.store(false);
    const uint64_t generation = ++rendererGeneration_;
    stemtex::LuaBackendConfig config;
    config.repoRoot = repo_root_;
    config.runtimeRoot = runtime_root_;
    config.texmfRoot = texmf_root_;
    config.enginePath = lua_engine_path_;
    config.profileRoot = selectedProfileRoot();
    config.stateRoot = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                           .filePath("StemTeX/lua-gui");
    postBackground([this, config, generation, renderAfterInit]() {
      if (shuttingDown_.load() || generation != rendererGeneration_.load()) return;
      std::lock_guard<std::mutex> lifecycleLock(gRendererLifecycleMutex);
      auto renderer = std::make_shared<stemtex::LuaBackend>(config);
      {
        std::lock_guard<std::mutex> lock(rendererMutex_);
        if (shuttingDown_.load() || generation != rendererGeneration_.load()) return;
        luaRenderer_ = renderer;
      }
      QString error;
      const bool initialized = renderer->initialize([this, generation](const QString &message) {
        QMetaObject::invokeMethod(this, [this, generation, message]() {
          if (shuttingDown_.load() || generation != rendererGeneration_.load()) return;
          showStartupProgress(STEMTEX_STARTUP_STARTING_WORKER, message);
          details_->setPlainText(message);
        }, Qt::QueuedConnection);
      }, &error);
      bool stale = false;
      {
        std::lock_guard<std::mutex> lock(rendererMutex_);
        stale = shuttingDown_.load() || generation != rendererGeneration_.load();
        if (!initialized || stale) {
          if (luaRenderer_ == renderer) luaRenderer_.reset();
        } else {
          luaInstalled_.store(true);
        }
      }
      if (stale) return;
      QMetaObject::invokeMethod(this, [this, initialized, error, generation, renderAfterInit]() {
        if (shuttingDown_.load() || generation != rendererGeneration_.load()) return;
        finishStartupProgress();
        setUiReady(true);
        if (!initialized) {
          pendingStartupRender_ = false;
          updateEngineStatus(false, 0, 0, QStringLiteral("LuaHBTeX 启动失败"));
          details_->setPlainText(error);
          return;
        }
        refreshEngineStatus();
        enginePollTimer_->start();
        if (pendingStartupRender_ || renderAfterInit) {
          pendingStartupRender_ = false;
          scheduleAutoRender();
        }
      }, Qt::QueuedConnection);
    });
  }

  void renderSnippet() {
    if (autoRenderTimer_) autoRenderTimer_->stop();
    const uint64_t requestId = invalidateCurrentOutput();
    uint64_t generation = rendererGeneration_.load();
    if (!hasRenderer()) {
      if (usingLua() && !startupTimingActive_) {
        initializeLuaRenderer(true);
        return;
      }
      pendingStartupRender_ = true;
      updateEngineStatus(false, spareReady_, spareTarget_, "renderer is still starting; this request will run after init");
      details_->clear();
      return;
    }
    if (usingLua()) {
      renderLuaSnippet(generation, requestId);
      return;
    }
    QString snippet = editor_->text();
    QString encoding = encodingCombo_->currentText();
    double width = widthSpin_->value();
    double fontSize = fontSizeSpin_->value();
    StemTeXOutputFormat outputFormat = selectedOutputFormat();
    QString outputLabel = outputFormat == STEMTEX_OUTPUT_SVG ? "SVG" : "PDF";
    auto encoded = encodeSnippetForTeX(snippet, encoding);
    if (!encoded) {
      const QString message = QStringLiteral("%1 无法无损表示当前内容，请切换到 UTF-8 后重试。").arg(encoding);
      setPreviewWarning(STEMTEX_RENDER_OUTCOME_INVALID_ARGUMENT, 0, message);
      refreshEngineStatus(QStringLiteral("输入编码转换失败"));
      details_->setPlainText(message);
      return;
    }
    refreshEngineStatus(QString("render %1 request submitted").arg(outputLabel));
    details_->clear();
    postBackground([this, text = std::move(*encoded), width, fontSize, outputFormat, outputLabel, requestId, generation]() {
      StemTeXErrorCode code = STEMTEX_OK;
      char *error = nullptr;
      StemTeXRenderOutputResult result{};
      int ok = 0;
      if (!shuttingDown_.load() && generation == rendererGeneration_.load() &&
          requestId == latestUiRequestId_.load()) {
        std::lock_guard<std::mutex> lifecycleLock(gRendererLifecycleMutex);
        StemTeXRenderer *renderer = nullptr;
        {
          std::lock_guard<std::mutex> rendererLock(rendererMutex_);
          renderer = renderer_;
        }
        if (renderer && !shuttingDown_.load() && generation == rendererGeneration_.load() &&
            requestId == latestUiRequestId_.load()) {
          ok = stemtex_renderer_render_block(renderer, text.constData(), width, fontSize, outputFormat,
                                                             &result, &code, &error);
        } else {
          code = STEMTEX_ERROR_CANCELLED;
        }
      } else {
        code = STEMTEX_ERROR_CANCELLED;
      }
      QString outputPath = ok && result.output_path_utf8 ? QString::fromUtf8(result.output_path_utf8) : QString();
      QString resultFormat = ok && result.output_format_utf8 ? QString::fromUtf8(result.output_format_utf8)
                                                             : outputLabel.toLower();
      auto output = ok ? std::make_shared<PreviewOutput>(std::move(outputPath), std::move(resultFormat), requestId)
                       : nullptr;
      QString summary = ok && result.summary_json_utf8 ? QString::fromUtf8(result.summary_json_utf8) : QString();
      StemTeXRenderOutcomeCode outcomeCode = ok ? result.outcome_code : STEMTEX_RENDER_OUTCOME_INTERNAL;
      int issueFlags = ok ? result.issue_flags : 0;
      QString outcomeMessage =
          ok && result.outcome_message_utf8 ? QString::fromUtf8(result.outcome_message_utf8) : QString();
      QString errorText = error ? QString::fromUtf8(error) : QString();
      if (!ok && code == STEMTEX_ERROR_CANCELLED && errorText.isEmpty()) {
        errorText = "older request skipped because a newer request was submitted";
      }
      stemtex_renderer_free_string(error);
      stemtex_renderer_free_output_result(&result);
      QMetaObject::invokeMethod(this, [this, requestId, generation, output = std::move(output), code, summary,
                                       outcomeCode, issueFlags, outcomeMessage, errorText]() {
        if (shuttingDown_.load() || generation != rendererGeneration_.load() ||
            requestId != latestUiRequestId_.load()) return;
        if (!output) {
          setPreviewWarning(STEMTEX_RENDER_OUTCOME_INTERNAL, 0, errorText);
          refreshEngineStatus(code == STEMTEX_ERROR_CANCELLED
                                  ? QString("older request skipped because a newer request was submitted")
                                  : QString("render failed, code %1").arg((int)code));
          if (code != STEMTEX_ERROR_CANCELLED) details_->setPlainText(errorText);
          return;
        }
        refreshEngineStatus();
        lastOutput_ = output;
        showOutputPreview(output->path, output->format);
        updateOutputActions();
        lastOutcomeCode_ = outcomeCode;
        lastIssueFlags_ = issueFlags;
        lastOutcomeMessage_ = outcomeMessage;
        setPreviewWarning(outcomeCode, issueFlags, outcomeMessage);
        lastSummaryText_ = QString("renderer request: %1\n").arg(requestId) + oneLineJsonMetric(summary) +
                           "\n\n" + summary;
        updateDetailsText();
      }, Qt::QueuedConnection);
    });
  }

  void renderLuaSnippet(uint64_t generation, uint64_t requestId) {
    const QByteArray snippet = editor_->text().toUtf8();
    const double width = widthSpin_->value();
    const double fontSize = fontSizeSpin_->value();
    const bool svg = selectedOutputFormat() == STEMTEX_OUTPUT_SVG;
    details_->clear();
    refreshEngineStatus(QStringLiteral("正在提交排版"));
    postBackground([this, generation, requestId, snippet, width, fontSize, svg]() {
      if (shuttingDown_.load() || generation != rendererGeneration_.load() ||
          requestId != latestUiRequestId_.load()) return;
      std::lock_guard<std::mutex> lifecycleLock(gRendererLifecycleMutex);
      std::shared_ptr<stemtex::LuaBackend> renderer;
      {
        std::lock_guard<std::mutex> lock(rendererMutex_);
        renderer = luaRenderer_;
      }
      if (!renderer) return;
      luaRendering_.store(true);
      const stemtex::LuaRenderResult result = renderer->render(snippet, width, fontSize, svg);
      luaRendering_.store(false);
      auto output = result.ok ? std::make_shared<PreviewOutput>(result.outputPath, result.outputFormat, requestId)
                              : nullptr;
      QMetaObject::invokeMethod(this, [this, generation, requestId, result, output = std::move(output)]() {
        if (shuttingDown_.load() || generation != rendererGeneration_.load() ||
            requestId != latestUiRequestId_.load()) return;
        if (!output) {
          setPreviewWarning(STEMTEX_RENDER_OUTCOME_TEX_SNIPPET, 0, result.error);
          refreshEngineStatus(QStringLiteral("排版失败；可修正后继续"));
          details_->setPlainText(result.error);
          return;
        }
        refreshEngineStatus();
        lastOutput_ = output;
        showOutputPreview(output->path, output->format);
        updateOutputActions();
        lastOutcomeCode_ = result.recoverable ? STEMTEX_RENDER_OUTCOME_RECOVERABLE : STEMTEX_RENDER_OUTCOME_OK;
        lastIssueFlags_ = result.issueFlags;
        lastOutcomeMessage_ = result.outcomeMessage;
        setPreviewWarning(lastOutcomeCode_, lastIssueFlags_, lastOutcomeMessage_);
        lastSummaryText_ = QString("renderer request: %1\n").arg(requestId) + oneLineJsonMetric(result.summary) +
                           "\n\n" + result.summary;
        updateDetailsText();
      }, Qt::QueuedConnection);
    });
  }

  void showCroppedPreview(const QString &pdfPath) {
    CroppedPreview cropped = renderPdfPreview(pdfPath, dpiSpin_->value(), paddingSpin_->value());
    if (cropped.image.isNull()) {
      lastPreview_ = QImage();
      lastPreviewDisplaySize_ = QSize();
      croppedPreview_->clear();
      croppedPreview_->setText("PDF preview failed");
      return;
    }
    lastPreview_ = cropped.image;
    lastPreviewDisplaySize_ = cropped.displaySize;
    updatePreviewPixmap();
  }

  void showSvgPreview(const QString &svgPath) {
    CroppedPreview preview = renderSvgPreview(svgPath, dpiSpin_->value(), paddingSpin_->value());
    if (preview.image.isNull()) {
      lastPreview_ = QImage();
      lastPreviewDisplaySize_ = QSize();
      croppedPreview_->clear();
      croppedPreview_->setText("SVG preview failed");
      return;
    }
    lastPreview_ = preview.image;
    lastPreviewDisplaySize_ = preview.displaySize;
    updatePreviewPixmap();
  }

  void showOutputPreview(const QString &outputPath, const QString &format) {
    if (format.compare("svg", Qt::CaseInsensitive) == 0) {
      showSvgPreview(outputPath);
    } else {
      showCroppedPreview(outputPath);
    }
  }

  void rerenderLastPreview() {
    if (!hasCurrentOutput()) return;
    showOutputPreview(lastOutput_->path, lastOutput_->format);
    updateOutputActions();
    updateDetailsText();
  }

  void copyPreviewImage() {
    if (!hasCurrentOutput() || lastPreview_.isNull()) return;
    QApplication::clipboard()->setImage(lastPreview_);
    updateEngineStatus(hasRenderer(), spareReady_, spareTarget_);
  }

  void savePreviewImage() {
    if (!hasCurrentOutput() || lastPreview_.isNull()) return;
    const uint64_t requestId = lastOutput_->requestId;
    QStringList filters = {"PNG image (*.png)", "BMP image (*.bmp)"};
    const auto formats = QImageWriter::supportedImageFormats();
    if (formats.contains("jpeg") || formats.contains("jpg")) filters.insert(1, "JPEG image (*.jpg *.jpeg)");
    QString selectedFilter = filters.front();
    const QString path = QFileDialog::getSaveFileName(this, "Save image", QDir::home().filePath("stemtex-snippet.png"),
                                                      filters.join(";;"), &selectedFilter);
    if (path.isEmpty()) return;
    if (!hasCurrentOutput() || lastOutput_->requestId != requestId || lastPreview_.isNull()) {
      statusBar()->showMessage(QStringLiteral("排版结果已更改，未保存图像。"), 5000);
      return;
    }

    QByteArray format = QFileInfo(path).suffix().toLower().toLatin1();
    if (format.isEmpty()) format = selectedFilter.section(' ', 0, 0).toLower().toLatin1();
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
      statusBar()->showMessage(QStringLiteral("保存失败：%1").arg(file.errorString()), 5000);
      return;
    }
    QImageWriter writer(&file, format);
    if (!writer.write(lastPreview_)) {
      statusBar()->showMessage(QStringLiteral("保存失败：%1").arg(writer.errorString()), 5000);
      return;
    }
    if (!file.commit()) {
      statusBar()->showMessage(QStringLiteral("保存失败：%1").arg(file.errorString()), 5000);
      return;
    }
    statusBar()->showMessage(QStringLiteral("图像已保存。"), 3000);
  }

  void updatePreviewPixmap() {
    if (lastPreview_.isNull()) return;
    QSize target(qMax(1, croppedPreview_->width() - 24), qMax(1, croppedPreview_->height() - 24));
    QSize logicalSize = lastPreviewDisplaySize_.isValid() ? lastPreviewDisplaySize_ : lastPreview_.size();
    QSize displaySize = logicalSize;
    if (displaySize.width() > target.width() || displaySize.height() > target.height()) {
      displaySize.scale(target, Qt::KeepAspectRatio);
    }
    double dpr = croppedPreview_->devicePixelRatioF();
    QSize physicalSize(qMax(1, qRound(displaySize.width() * dpr)), qMax(1, qRound(displaySize.height() * dpr)));
    QImage displayImage = lastPreview_.scaled(physicalSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap pixmap = QPixmap::fromImage(displayImage);
    pixmap.setDevicePixelRatio(dpr);
    croppedPreview_->setPixmap(pixmap);
    positionPreviewWarning();
  }

  void positionPreviewWarning() {
    if (!previewWarning_) return;
    previewWarning_->move(qMax(8, croppedPreview_->width() - previewWarning_->width() - 18), 18);
    previewWarning_->raise();
  }

  void setPreviewWarning(StemTeXRenderOutcomeCode outcome, int issueFlags, const QString &message) {
    if (!previewWarning_) return;
    bool warning = outcome != STEMTEX_RENDER_OUTCOME_OK || issueFlags != 0;
    previewWarning_->setVisible(warning);
    previewWarning_->setToolTip(message);
    positionPreviewWarning();
  }

  void updateDetailsText() {
    if (!hasCurrentOutput() || lastPreview_.isNull()) return;
    const QString previewLabel = lastOutput_->format.compare("svg", Qt::CaseInsensitive) == 0 ? "SVG preview raster"
                                                                                               : "PDF preview";
    QString outcomeText;
    if (lastOutcomeCode_ != STEMTEX_RENDER_OUTCOME_OK || lastIssueFlags_ != 0) {
      outcomeText = QString("outcome: %1, issue flags: %2, %3\n")
                        .arg((int)lastOutcomeCode_)
                        .arg(lastIssueFlags_)
                        .arg(lastOutcomeMessage_);
    }
    details_->setPlainText(QString("%1: %2 x %3 px, displayed %4 x %5 px, %6 dpi, %7 pt padding\n")
                               .arg(previewLabel)
                               .arg(lastPreview_.width())
                               .arg(lastPreview_.height())
                               .arg(lastPreviewDisplaySize_.width())
                               .arg(lastPreviewDisplaySize_.height())
                               .arg(dpiSpin_->value())
                               .arg(paddingSpin_->value(), 0, 'f', 1) +
                           outcomeText + lastSummaryText_);
  }

  void updatePreviewMinimumWidth(double widthPt) {
    constexpr double screenPixelsPerPoint = 96.0 / 72.0;
    croppedPreview_->setMinimumWidth(qMax(240, static_cast<int>(std::ceil(widthPt * screenPixelsPerPoint)) + 48));
  }

  void resizeEvent(QResizeEvent *event) override {
    QMainWindow::resizeEvent(event);
    updatePreviewPixmap();
    positionPreviewWarning();
  }

  QString repo_root_;
  QString runtime_root_;
  QString texmf_root_;
  QString xetex_texmf_root_;
  QString lua_texmf_root_;
  QString xetex_profile_root_;
  QString lua_profile_root_;
  QString lua_engine_path_;
  StemTeXRenderer *renderer_ = nullptr;
  std::shared_ptr<stemtex::LuaBackend> luaRenderer_;
  std::atomic<bool> luaInstalled_{false};
  std::atomic<bool> luaRendering_{false};
  mutable std::mutex rendererMutex_;
  std::atomic<bool> shuttingDown_{false};
  std::atomic<uint64_t> rendererGeneration_{0};
  std::shared_ptr<PreviewOutput> lastOutput_;
  QsciScintilla *editor_ = nullptr;
  QSlider *widthSlider_ = nullptr;
  QDoubleSpinBox *widthSpin_ = nullptr;
  QDoubleSpinBox *fontSizeSpin_ = nullptr;
  QSpinBox *dpiSpin_ = nullptr;
  QDoubleSpinBox *paddingSpin_ = nullptr;
  QLabel *texmfLabel_ = nullptr;
  QPushButton *texmfButton_ = nullptr;
  QComboBox *profileCombo_ = nullptr;
  QComboBox *engineCombo_ = nullptr;
  QPushButton *profileCreatorButton_ = nullptr;
  QPushButton *clearXdvButton_ = nullptr;
  QProcess *profileCreatorProcess_ = nullptr;
  QComboBox *encodingCombo_ = nullptr;
  QComboBox *outputCombo_ = nullptr;
  QPushButton *renderButton_ = nullptr;
  QPushButton *copyImageButton_ = nullptr;
  QPushButton *saveImageButton_ = nullptr;
  QPushButton *openButton_ = nullptr;
  QLabel *croppedPreview_ = nullptr;
  QLabel *previewWarning_ = nullptr;
  QImage lastPreview_;
  QSize lastPreviewDisplaySize_;
  QString lastSummaryText_;
  StemTeXRenderOutcomeCode lastOutcomeCode_ = STEMTEX_RENDER_OUTCOME_OK;
  int lastIssueFlags_ = 0;
  QString lastOutcomeMessage_;
  QTextBrowser *details_ = nullptr;
  QLabel *engineStatusLabel_ = nullptr;
  QProgressBar *startupProgress_ = nullptr;
  QLabel *startupTimingLabel_ = nullptr;
  QTimer *startupTimingTimer_ = nullptr;
  QElapsedTimer startupClock_;
  QVector<StartupTimingEntry> startupTimingEntries_;
  QString startupFinalTimeline_;
  QString currentStartupDetail_;
  StemTeXStartupStage currentStartupStage_ = STEMTEX_STARTUP_VALIDATING;
  qint64 currentStartupStageStartedMs_ = 0;
  bool startupTimingActive_ = false;
  QTimer *enginePollTimer_ = nullptr;
  QTimer *autoRenderTimer_ = nullptr;
  std::mutex backgroundMutex_;
  std::condition_variable backgroundCv_;
  std::deque<std::function<void()>> backgroundQueue_;
  std::thread backgroundWorker_;
  bool backgroundStop_ = false;
  int spareReady_ = 0;
  int spareTarget_ = 0;
  QString engineNote_;
  bool pendingStartupRender_ = false;
  std::atomic<uint64_t> latestUiRequestId_{0};
};

int main(int argc, char **argv) {
  qputenv("QT_QPA_PLATFORM", "windows");

  QApplication app(argc, argv);
  QApplication::setWindowIcon(QIcon(":/icons/stemtex-renderer-gui.png"));
  QStringList args = app.arguments();
  bool smoke = args.contains("--smoke");
  args.removeAll("--smoke");
  QString optionError;
  auto takeOption = [&args, &optionError](const QString &name) {
    const int index = args.indexOf(name);
    if (index < 0) return QString();
    if (index + 1 >= args.size() || args.at(index + 1).startsWith("--")) {
      optionError = QString("Missing value for %1").arg(name);
      return QString();
    }
    const QString value = args.at(index + 1);
    args.removeAt(index + 1);
    args.removeAt(index);
    return value;
  };
  const QString engine = takeOption("--engine").toLower();
  const QString explicitLuaPath = takeOption("--luatex-engine");
  const QString repoRoot = args.size() > 1 ? args.at(1) : appResourceRoot();
  const QString runtimeRoot = args.size() > 2 ? args.at(2) : defaultRuntimeRoot();
  const QString luaEnginePath = findLuaEngine(repoRoot, runtimeRoot, explicitLuaPath);
  const auto engines = stemtex::installedEngines(runtimeRoot, luaEnginePath);
  const bool useLua = engine.isEmpty() ? !engines.xetex && engines.luahbtex
                                       : engine == "luatex" || engine == "luahbtex";
  if (!engine.isEmpty() && engine != "xetex" && !useLua) {
    optionError = "--engine expects xetex or luatex";
  } else if (optionError.isEmpty() && !(useLua ? engines.luahbtex : engines.xetex)) {
    if (engine.isEmpty()) optionError = QString("No StemTeX engine installed in %1").arg(runtimeRoot);
    else optionError = QString("Cannot find %1: %2").arg(useLua ? "LuaHBTeX" : "XeTeX",
        useLua ? luaEnginePath : QDir(runtimeRoot).filePath("bin/windows/xetexdaemon.exe"));
  }
  if (!optionError.isEmpty()) {
    if (smoke) qCritical().noquote() << optionError;
    else QMessageBox::critical(nullptr, "StemTeX", optionError);
    return 2;
  }
  configureRendererDllSearch(runtimeRoot);
  QString profileError;
  QVector<ProfileEntry> profiles = profileRoots(repoRoot, &profileError, useLua);
  QString profileRoot = args.size() > 3 ? args.at(3) : (profiles.isEmpty() ? QString() : profiles.first().path);
  const QString explicitTexmfRoot = args.size() > 4 ? args.at(4) : QString();
  if (args.size() > 3 && !profileSupportsEngine(profileRoot, repoRoot, useLua)) {
    const QString message = QString("Profile is not compatible with %1: %2")
                                .arg(useLua ? "LuaHBTeX" : "XeTeX", profileRoot);
    if (smoke) qCritical().noquote() << message;
    else QMessageBox::critical(nullptr, "StemTeX", message);
    return 2;
  }
  if (smoke && useLua) {
    stemtex::LuaBackendConfig config;
    config.repoRoot = repoRoot;
    config.runtimeRoot = runtimeRoot;
    config.texmfRoot = findLuaTexmfRoot(runtimeRoot, explicitTexmfRoot);
    config.enginePath = luaEnginePath;
    config.profileRoot = profileRoot;
    config.stateRoot = qEnvironmentVariable("STEMTEX_LUA_SMOKE_STATE");
    config.recordInputs = true;
    return runLuaSmoke(config);
  }
  if (smoke) return runSmoke(repoRoot, runtimeRoot, profileRoot,
                             explicitTexmfRoot.isEmpty() ? defaultTexmfRoot(runtimeRoot) : explicitTexmfRoot);
  MainWindow w(repoRoot, runtimeRoot, explicitTexmfRoot, engines, useLua, luaEnginePath, profileRoot);
  w.show();
  return app.exec();
}
