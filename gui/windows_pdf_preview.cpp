#include "windows_pdf_preview.h"

#include <QByteArray>
#include <QFile>
#include <QScopeGuard>

#include <d3d11.h>
#include <windows.data.pdf.interop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Storage.Streams.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>

namespace stemtex {

QImage renderWindowsPdfPage(const QString &path, int dpi, QString *error) {
  using namespace winrt::Windows::Data::Pdf;
  using namespace winrt::Windows::Storage;
  using winrt::Windows::Foundation::AsyncStatus;

  if (error) error->clear();
  const auto fail = [error](const QString &message) -> QImage {
    if (error) *error = message;
    return {};
  };
  if (path.isEmpty() || dpi <= 0)
    return fail(QStringLiteral("The PDF path or preview resolution is invalid."));

  try {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    const auto apartment = qScopeGuard([] { winrt::uninit_apartment(); });

    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(10);
    const auto complete = [deadline](const auto &operation) {
      const auto remaining = qMax(milliseconds::zero(),
                                   duration_cast<milliseconds>(deadline - steady_clock::now()));
      if (operation.wait_for(remaining) == AsyncStatus::Started) {
        operation.Cancel();
        throw std::runtime_error("Windows PDF preview timed out.");
      }
      return operation.GetResults();
    };

    Streams::InMemoryRandomAccessStream contents;
    {
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly))
        return fail(file.errorString());
      constexpr qint64 maxPdfBytes = 64 * 1024 * 1024;
      const qint64 size = file.size();
      if (size <= 0 || size > maxPdfBytes)
        return fail(QStringLiteral("The PDF file is empty or too large to preview."));
      const QByteArray bytes = file.read(size);
      if (bytes.size() != size)
        return fail(QStringLiteral("The PDF could not be read completely."));
      file.close();

      Streams::DataWriter writer(contents);
      writer.WriteBytes(winrt::array_view<const uint8_t>(
          reinterpret_cast<const uint8_t *>(bytes.constData()), static_cast<uint32_t>(size)));
      if (complete(writer.StoreAsync()) != size)
        return fail(QStringLiteral("The PDF preview stream is incomplete."));
      writer.DetachStream();
    }
    contents.Seek(0);
    const auto document = complete(PdfDocument::LoadFromStreamAsync(contents));
    if (document.PageCount() == 0)
      return fail(QStringLiteral("The PDF contains no pages."));

    const auto page = document.GetPage(0);
    const auto size = page.Size();
    // WinRT reports page units at 96 DPI. Match SVG's minimum of one pixel per point.
    const double pixelsPerDip = qMax(dpi, 72) / 96.0;
    const auto pixelSize = [pixelsPerDip](float dips) {
      const double pixels = dips * pixelsPerDip;
      // Allow for float round-off when converting an integral pixel boundary.
      return std::ceil(pixels - std::abs(pixels) * std::numeric_limits<float>::epsilon());
    };
    const double width = pixelSize(size.Width);
    const double height = pixelSize(size.Height);
    constexpr uint32_t maxPreviewPixels = 32 * 1024 * 1024;
    constexpr uint32_t maxPreviewSide = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0)
      return fail(QStringLiteral("The PDF page size is invalid."));
    if (width > maxPreviewSide || height > maxPreviewSide || width * height > maxPreviewPixels)
      return fail(QStringLiteral("The PDF page is too large to preview at this resolution."));

    // WARP keeps PDF rasterization independent of the installed GPU driver.
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
        device.put(), nullptr, context.put()));
    winrt::com_ptr<IPdfRendererNative> renderer;
    winrt::check_hresult(PdfCreateRenderer(device.as<IDXGIDevice>().get(), renderer.put()));

    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = static_cast<UINT>(width);
    texture.Height = static_cast<UINT>(height);
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    winrt::com_ptr<ID3D11Texture2D> target;
    winrt::check_hresult(device->CreateTexture2D(&texture, nullptr, target.put()));

    auto params = PdfRenderParams(sc_PdfRenderParamsDefaultSrcRect, texture.Width, texture.Height);
    winrt::check_hresult(renderer->RenderPageToSurface(page.as<::IUnknown>().get(),
        target.as<IDXGISurface>().get(), POINT{}, &params));

    texture.Usage = D3D11_USAGE_STAGING;
    texture.BindFlags = 0;
    texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> readback;
    winrt::check_hresult(device->CreateTexture2D(&texture, nullptr, readback.put()));
    context->CopyResource(readback.get(), target.get());

    QImage image(static_cast<int>(width), static_cast<int>(height), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
      return fail(QStringLiteral("There is not enough memory to preview the PDF."));
    D3D11_MAPPED_SUBRESOURCE mapped{};
    winrt::check_hresult(context->Map(readback.get(), 0, D3D11_MAP_READ, 0, &mapped));
    const auto mapping = qScopeGuard([&] { context->Unmap(readback.get(), 0); });
    const auto *pixels = static_cast<const uchar *>(mapped.pData);
    for (int row = 0; row < image.height(); ++row)
      std::memcpy(image.scanLine(row), pixels + size_t(row) * mapped.RowPitch, image.bytesPerLine());
    return image;
  } catch (const winrt::hresult_error &failure) {
    const auto message = failure.message();
    return fail(QString::fromWCharArray(message.c_str(), message.size()));
  } catch (const std::bad_alloc &) {
    return fail(QStringLiteral("There is not enough memory to preview the PDF."));
  } catch (const std::runtime_error &failure) {
    return fail(QString::fromUtf8(failure.what()));
  }
}

}
