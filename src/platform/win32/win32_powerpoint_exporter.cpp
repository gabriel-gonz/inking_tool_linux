#include "platform/win32/win32_powerpoint_exporter.hpp"

#ifdef _WIN32

#define NOMINMAX
#include <windows.h>
#include <oleauto.h>

#include <exception>
#include <filesystem>
#include <iomanip>
#include <algorithm>
#include <sstream>
#include <thread>
#include <vector>

namespace mint_ink {
namespace {

class DispatchPtr {
public:
    DispatchPtr() = default;
    explicit DispatchPtr(IDispatch* value) : value_(value) {}
    ~DispatchPtr() { if (value_) value_->Release(); }

    DispatchPtr(const DispatchPtr&) = delete;
    DispatchPtr& operator=(const DispatchPtr&) = delete;

    IDispatch* get() const { return value_; }
    IDispatch** put() {
        if (value_) {
            value_->Release();
            value_ = nullptr;
        }
        return &value_;
    }

private:
    IDispatch* value_ = nullptr;
};

std::string hresult_message(const char* operation, HRESULT hr) {
    std::ostringstream out;
    out << operation << " (HRESULT 0x" << std::hex << std::uppercase
        << static_cast<unsigned long>(hr) << ").";
    return out.str();
}

HRESULT get_dispid(IDispatch* object, const wchar_t* name, DISPID& id) {
    LPOLESTR mutable_name = const_cast<LPOLESTR>(name);
    return object->GetIDsOfNames(IID_NULL, &mutable_name, 1,
                                 LOCALE_USER_DEFAULT, &id);
}

HRESULT get_dispatch_property(IDispatch* object, const wchar_t* name,
                              DispatchPtr& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(object, name, id);
    if (FAILED(hr)) return hr;

    DISPPARAMS params{};
    VARIANT value;
    VariantInit(&value);
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET,
                        &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt == VT_DISPATCH && value.pdispVal) {
            *result.put() = value.pdispVal;
            value.vt = VT_EMPTY;
        } else if (value.vt == VT_UNKNOWN && value.punkVal) {
            hr = value.punkVal->QueryInterface(IID_IDispatch,
                                               reinterpret_cast<void**>(result.put()));
        } else {
            hr = DISP_E_TYPEMISMATCH;
        }
    }
    VariantClear(&value);
    return hr;
}

HRESULT get_long_property(IDispatch* object, const wchar_t* name, long& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(object, name, id);
    if (FAILED(hr)) return hr;

    DISPPARAMS params{};
    VARIANT value;
    VariantInit(&value);
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET,
                        &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt == VT_I4) result = value.lVal;
        else hr = VariantChangeType(&value, &value, 0, VT_I4);
        if (SUCCEEDED(hr) && value.vt == VT_I4) result = value.lVal;
    }
    VariantClear(&value);
    return hr;
}

HRESULT get_string_property(IDispatch* object, const wchar_t* name,
                            std::wstring& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(object, name, id);
    if (FAILED(hr)) return hr;

    DISPPARAMS params{};
    VARIANT value;
    VariantInit(&value);
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET,
                        &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt != VT_BSTR) hr = VariantChangeType(&value, &value, 0, VT_BSTR);
        if (SUCCEEDED(hr) && value.vt == VT_BSTR && value.bstrVal) {
            result.assign(value.bstrVal, SysStringLen(value.bstrVal));
        } else if (SUCCEEDED(hr)) {
            hr = DISP_E_TYPEMISMATCH;
        }
    }
    VariantClear(&value);
    return hr;
}

HRESULT get_presentation_item(IDispatch* presentations, long index,
                              DispatchPtr& presentation) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(presentations, L"Item", id);
    if (FAILED(hr)) return hr;

    VARIANT argument;
    VariantInit(&argument);
    argument.vt = VT_I4;
    argument.lVal = index;
    DISPPARAMS params{&argument, nullptr, 1, 0};
    VARIANT value;
    VariantInit(&value);
    hr = presentations->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT,
                               DISPATCH_METHOD | DISPATCH_PROPERTYGET,
                               &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt == VT_DISPATCH && value.pdispVal) {
            *presentation.put() = value.pdispVal;
            value.vt = VT_EMPTY;
        } else {
            hr = DISP_E_TYPEMISMATCH;
        }
    }
    VariantClear(&value);
    return hr;
}

std::wstring normalized_path(const std::filesystem::path& path) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(path, ec);
    if (ec) absolute = path;
    return absolute.lexically_normal().wstring();
}

bool same_path(const std::wstring& left, const std::wstring& right) {
    return !left.empty() && !right.empty() &&
           CompareStringOrdinal(left.c_str(), static_cast<int>(left.size()),
                                right.c_str(), static_cast<int>(right.size()),
                                TRUE) == CSTR_EQUAL;
}


HRESULT get_slide_item(IDispatch* slides, long index, DispatchPtr& slide) {
    return get_presentation_item(slides, index, slide);
}

HRESULT export_slide_as_png(IDispatch* slide, const std::filesystem::path& png_path,
                            long width, long height) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(slide, L"Export", id);
    if (FAILED(hr)) return hr;

    const std::wstring destination = png_path.wstring();
    VARIANT arguments[4];
    for (auto& argument : arguments) VariantInit(&argument);

    // IDispatch recibe los argumentos en orden inverso:
    // ScaleHeight, ScaleWidth, FilterName, FileName.
    arguments[0].vt = VT_I4;
    arguments[0].lVal = height;
    arguments[1].vt = VT_I4;
    arguments[1].lVal = width;
    arguments[2].vt = VT_BSTR;
    arguments[2].bstrVal = SysAllocString(L"PNG");
    arguments[3].vt = VT_BSTR;
    arguments[3].bstrVal = SysAllocStringLen(
        destination.data(), static_cast<UINT>(destination.size()));

    if (!arguments[2].bstrVal || !arguments[3].bstrVal) {
        for (auto& argument : arguments) VariantClear(&argument);
        return E_OUTOFMEMORY;
    }

    DISPPARAMS params{arguments, nullptr, 4, 0};
    hr = slide->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
                       &params, nullptr, nullptr, nullptr);
    for (auto& argument : arguments) VariantClear(&argument);
    return hr;
}

bool export_as_pngs(IDispatch* presentation,
                    const std::filesystem::path& output_dir,
                    std::size_t expected_count,
                    std::string& error) {
    DispatchPtr slides;
    HRESULT hr = get_dispatch_property(presentation, L"Slides", slides);
    if (FAILED(hr)) {
        error = hresult_message("No se pudo consultar las diapositivas de PowerPoint", hr);
        return false;
    }

    long count = 0;
    hr = get_long_property(slides.get(), L"Count", count);
    if (FAILED(hr)) {
        error = hresult_message("No se pudo consultar la cantidad de diapositivas", hr);
        return false;
    }
    if (count <= 0 || static_cast<std::size_t>(count) != expected_count) {
        error = "La cantidad de diapositivas de PowerPoint no coincide con la secuencia OOXML.";
        return false;
    }

    DispatchPtr page_setup;
    hr = get_dispatch_property(presentation, L"PageSetup", page_setup);
    if (FAILED(hr)) {
        error = hresult_message("No se pudo consultar el tamaño de diapositiva", hr);
        return false;
    }
    long slide_width_points = 0;
    long slide_height_points = 0;
    hr = get_long_property(page_setup.get(), L"SlideWidth", slide_width_points);
    if (SUCCEEDED(hr)) {
        hr = get_long_property(page_setup.get(), L"SlideHeight", slide_height_points);
    }
    if (FAILED(hr) || slide_width_points <= 0 || slide_height_points <= 0) {
        error = hresult_message("No se pudieron determinar las dimensiones de diapositiva", hr);
        return false;
    }
    constexpr long target_width = 960;
    const long target_height = std::max(
        1L, static_cast<long>((static_cast<double>(target_width) *
                              slide_height_points / slide_width_points) + 0.5));

    for (long index = 1; index <= count; ++index) {
        DispatchPtr slide;
        hr = get_slide_item(slides.get(), index, slide);
        if (FAILED(hr)) {
            error = hresult_message("No se pudo obtener una diapositiva de PowerPoint", hr);
            return false;
        }

        std::ostringstream filename;
        filename << "slide_" << std::setw(6) << std::setfill('0') << index << ".png";
        const auto png_path = output_dir / filename.str();
        hr = export_slide_as_png(slide.get(), png_path, target_width, target_height);
        if (FAILED(hr)) {
            error = hresult_message("PowerPoint no pudo exportar una diapositiva a PNG", hr);
            return false;
        }

        std::error_code ec;
        if (!std::filesystem::is_regular_file(png_path, ec) ||
            std::filesystem::file_size(png_path, ec) == 0) {
            error = "PowerPoint terminó la exportación, pero no generó " + png_path.string();
            return false;
        }
    }
    return true;
}

HRESULT export_as_pdf(IDispatch* presentation, const std::filesystem::path& pdf_path) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(presentation, L"ExportAsFixedFormat", id);
    if (FAILED(hr)) return hr;

    // ExportAsFixedFormat has 16 parameters. PrintRange is required by the
    // type library but accepts Nothing; ExternalExporter is optional.
    VARIANT arguments[16];
    for (auto& argument : arguments) {
        VariantInit(&argument);
        argument.vt = VT_ERROR;
        argument.scode = DISP_E_PARAMNOTFOUND;
    }

    const std::wstring destination = pdf_path.wstring();
    arguments[14].vt = VT_I4;
    arguments[14].lVal = 2;  // ppFixedFormatTypePDF
    arguments[15].vt = VT_BSTR;
    arguments[15].bstrVal = SysAllocStringLen(destination.data(),
                                              static_cast<UINT>(destination.size()));
    if (!arguments[15].bstrVal) {
        VariantClear(&arguments[15]);
        return E_OUTOFMEMORY;
    }
    arguments[8].vt = VT_DISPATCH;
    arguments[8].pdispVal = nullptr;  // PrintRange = Nothing (all slides).
    arguments[10].vt = VT_I4;
    arguments[10].lVal = 1;  // ppPrintOutputSlides.
    arguments[9].vt = VT_BOOL;
    arguments[9].boolVal = VARIANT_TRUE;  // Include hidden slides for index parity.
    arguments[7].vt = VT_I4;
    arguments[7].lVal = 1;  // ppPrintAll.

    DISPPARAMS params{arguments, nullptr, 16, 0};
    hr = presentation->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
                              &params, nullptr, nullptr, nullptr);
    for (auto& argument : arguments) VariantClear(&argument);
    return hr;
}

bool export_on_sta_thread(const std::filesystem::path& presentation_path,
                          const std::filesystem::path& output_path,
                          bool export_pngs,
                          std::size_t expected_count,
                          std::string& error) {
    const HRESULT init_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init_hr)) {
        error = hresult_message("No se pudo inicializar COM en el hilo STA", init_hr);
        return false;
    }

    bool success = false;
    CLSID application_clsid{};
    HRESULT hr = CLSIDFromProgID(L"PowerPoint.Application", &application_clsid);
    if (FAILED(hr)) {
        error = hresult_message("No se encontró la clase COM de PowerPoint", hr);
    } else {
        IUnknown* running_application = nullptr;
        hr = GetActiveObject(application_clsid, nullptr, &running_application);
        if (FAILED(hr)) {
            error = "No se encontró una instancia activa de Microsoft PowerPoint. " +
                    hresult_message("GetActiveObject falló", hr);
        } else {
            DispatchPtr application;
            hr = running_application->QueryInterface(
                IID_IDispatch, reinterpret_cast<void**>(application.put()));
            running_application->Release();

            if (FAILED(hr)) {
                error = hresult_message("No se pudo acceder a la automatización de PowerPoint", hr);
            } else {
                DispatchPtr presentations;
                hr = get_dispatch_property(application.get(), L"Presentations", presentations);
                if (FAILED(hr)) {
                    error = hresult_message("No se pudo consultar la colección de presentaciones", hr);
                } else {
                    long count = 0;
                    hr = get_long_property(presentations.get(), L"Count", count);
                    if (FAILED(hr)) {
                        error = hresult_message("No se pudo consultar la cantidad de presentaciones", hr);
                    } else {
                        const std::wstring expected_path = normalized_path(presentation_path);
                        bool found = false;
                        for (long index = 1; index <= count; ++index) {
                            DispatchPtr presentation;
                            hr = get_presentation_item(presentations.get(), index, presentation);
                            if (FAILED(hr)) continue;

                            std::wstring full_name;
                            hr = get_string_property(presentation.get(), L"FullName", full_name);
                            if (FAILED(hr) || !same_path(expected_path, normalized_path(full_name))) {
                                continue;
                            }

                            found = true;
                            if (export_pngs) {
                                success = export_as_pngs(presentation.get(), output_path,
                                                         expected_count, error);
                            } else {
                                hr = export_as_pdf(presentation.get(), output_path);
                                if (FAILED(hr)) {
                                    error = hresult_message("PowerPoint no pudo exportar la presentación a PDF", hr);
                                } else {
                                    std::error_code ec;
                                    if (std::filesystem::is_regular_file(output_path, ec) &&
                                        std::filesystem::file_size(output_path, ec) > 0) {
                                        success = true;
                                    } else {
                                        error = "PowerPoint terminó la exportación, pero no generó un PDF válido.";
                                    }
                                }
                            }
                            break;
                        }

                        if (!found) {
                            error = "La instancia activa de PowerPoint no tiene abierta la presentación "
                                    "que Mint Ink detectó. No se exportó otro documento.";
                        }
                    }
                }
            }
        }
    }

    CoUninitialize();
    return success;
}

}  // namespace

bool export_open_powerpoint_presentation_to_pdf(
    const std::filesystem::path& presentation_path,
    const std::filesystem::path& pdf_path,
    std::string* error_out) {
    std::string error;
    bool success = false;
    try {
        std::thread worker([&]() {
            success = export_on_sta_thread(presentation_path, pdf_path, false, 0, error);
        });
        worker.join();
    } catch (const std::exception& exception) {
        error = std::string("No se pudo iniciar el hilo COM de PowerPoint: ") + exception.what();
    }
    if (!success && error_out) *error_out = error;
    return success;
}

bool export_open_powerpoint_presentation_to_pngs(
    const std::filesystem::path& presentation_path,
    const std::filesystem::path& output_dir,
    std::size_t expected_slide_count,
    std::string* error_out) {
    std::string error;
    bool success = false;
    try {
        std::thread worker([&]() {
            success = export_on_sta_thread(presentation_path, output_dir, true,
                                           expected_slide_count, error);
        });
        worker.join();
    } catch (const std::exception& exception) {
        error = std::string("No se pudo iniciar el hilo COM de PowerPoint: ") + exception.what();
    }
    if (!success && error_out) *error_out = error;
    return success;
}

}  // namespace mint_ink

#endif  // _WIN32
