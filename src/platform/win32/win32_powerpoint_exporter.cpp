#include "platform/win32/win32_powerpoint_exporter.hpp"
#include "core/presentation_session.hpp"
#include "core/slide_sequence_cache.hpp"
#include "graphics/cairo_renderer.hpp"

#ifdef _WIN32

#define NOMINMAX
#include <windows.h>
#include <oleauto.h>

#include <exception>
#include <iostream>
#include <filesystem>
#include <iomanip>
#include <algorithm>
#include <chrono>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>
#include <set>
#include <mutex>

namespace mint_ink {
namespace {

class DispatchPtr {
public:
    DispatchPtr() = default;
    explicit DispatchPtr(IDispatch* value) : value_(value) {}
    ~DispatchPtr() { if (value_) value_->Release(); }

    DispatchPtr(const DispatchPtr&) = delete;
    DispatchPtr& operator=(const DispatchPtr&) = delete;
    DispatchPtr(DispatchPtr&& other) noexcept : value_(other.value_) { other.value_ = nullptr; }
    DispatchPtr& operator=(DispatchPtr&& other) noexcept {
        if (this != &other) {
            if (value_) value_->Release();
            value_ = other.value_;
            other.value_ = nullptr;
        }
        return *this;
    }

    IDispatch* get() const { return value_; }
    void reset() {
        if (value_) {
            value_->Release();
            value_ = nullptr;
        }
    }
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

// El sondeo se repite solo: esperar aquí a PowerPoint solo añadiría retraso.
constexpr int kPollingAttempts = 1;

HRESULT get_active_powerpoint_object(const CLSID& application_clsid,
                                     IUnknown** running_application,
                                     std::string& diagnostics,
                                     int max_attempts = 10) {
    if (!running_application) return E_POINTER;
    *running_application = nullptr;

    constexpr DWORD retry_delay_ms = 200;
    HRESULT hr = MK_E_UNAVAILABLE;
    int attempts = 0;

    for (int attempt = 1; attempt <= max_attempts; ++attempt) {
        attempts = attempt;
        hr = GetActiveObject(application_clsid, nullptr, running_application);
        if (SUCCEEDED(hr) && *running_application) {
            diagnostics = "GetActiveObject: conexión establecida en el intento " +
                          std::to_string(attempts) + "/" +
                          std::to_string(max_attempts) + ".";
            return hr;
        }

        if (SUCCEEDED(hr) && !*running_application) {
            hr = E_UNEXPECTED;
            break;
        }
        if (hr != MK_E_UNAVAILABLE || attempt == max_attempts) break;

        // PowerPoint puede tardar en registrar su instancia en el ROT
        // después de crear la ventana principal. Reintentar solo ese caso.
        Sleep(retry_delay_ms);
    }

    diagnostics = "GetActiveObject: " + std::to_string(attempts) + "/" +
                  std::to_string(max_attempts) + " intentos; " +
                  hresult_message("último resultado", hr);
    return hr;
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

struct ActiveSlide {
    long id{0};
    long index{0};
};

HRESULT read_window_slide(IDispatch* window, ActiveSlide& active) {
    DispatchPtr view;
    HRESULT hr = get_dispatch_property(window, L"View", view);
    if (FAILED(hr)) return hr;
    DispatchPtr slide;
    hr = get_dispatch_property(view.get(), L"Slide", slide);
    if (FAILED(hr)) return hr;
    hr = get_long_property(slide.get(), L"SlideID", active.id);
    if (FAILED(hr)) return hr;
    // Sin índice se relee la secuencia completa; no es un error.
    if (FAILED(get_long_property(slide.get(), L"SlideIndex", active.index))) active.index = 0;
    return S_OK;
}

std::string describe_native_window(std::uintptr_t value) {
    std::ostringstream out;
    out << "hwnd=0x" << std::hex << value << std::dec;
    const HWND hwnd = reinterpret_cast<HWND>(value);
    if (!hwnd || !IsWindow(hwnd)) {
        out << " IsWindow=no";
        return out.str();
    }

    DWORD process_id = 0;
    GetWindowThreadProcessId(hwnd, &process_id);
    wchar_t title[512]{};
    wchar_t class_name[256]{};
    GetWindowTextW(hwnd, title, static_cast<int>(sizeof(title) / sizeof(title[0])));
    GetClassNameW(hwnd, class_name, static_cast<int>(sizeof(class_name) / sizeof(class_name[0])));
    out << " IsWindow=yes pid=" << process_id
        << " root=0x" << std::hex
        << reinterpret_cast<std::uintptr_t>(GetAncestor(hwnd, GA_ROOT))
        << " rootOwner=0x"
        << reinterpret_cast<std::uintptr_t>(GetAncestor(hwnd, GA_ROOTOWNER))
        << std::dec << " title=\"" ;
    for (const wchar_t ch : std::wstring(title)) {
        out << (ch >= 0x20 && ch <= 0x7e ? static_cast<char>(ch) : '?');
    }
    out << "\" class=\"";
    for (const wchar_t ch : std::wstring(class_name)) {
        out << (ch >= 0x20 && ch <= 0x7e ? static_cast<char>(ch) : '?');
    }
    out << "\"";
    return out.str();
}

bool get_native_window_identity(std::uintptr_t value,
                                std::wstring& title,
                                std::wstring& class_name) {
    const HWND hwnd = reinterpret_cast<HWND>(value);
    if (!hwnd || !IsWindow(hwnd)) return false;
    wchar_t title_buffer[512]{};
    wchar_t class_buffer[256]{};
    GetWindowTextW(hwnd, title_buffer,
                   static_cast<int>(sizeof(title_buffer) / sizeof(title_buffer[0])));
    GetClassNameW(hwnd, class_buffer,
                  static_cast<int>(sizeof(class_buffer) / sizeof(class_buffer[0])));
    title = title_buffer;
    class_name = class_buffer;
    return true;
}

bool wide_equals(const std::wstring& left, const std::wstring& right) {
    return !left.empty() && !right.empty() &&
           CompareStringOrdinal(left.c_str(), static_cast<int>(left.size()),
                                right.c_str(), static_cast<int>(right.size()),
                                TRUE) == CSTR_EQUAL;
}

// PowerPoint muestra la extensión en sus títulos si el Explorador la muestra.
bool names_document(const std::wstring& visible_name, const std::wstring& full_name) {
    const std::filesystem::path path(full_name);
    return wide_equals(visible_name, path.stem().wstring()) ||
           wide_equals(visible_name, path.filename().wstring());
}

bool slideshow_title_matches_presentation(const std::wstring& native_title,
                                           const std::wstring& presentation_full_name) {
    const auto open = native_title.rfind(L'[');
    const auto close = native_title.rfind(L']');
    if (open == std::wstring::npos || close == std::wstring::npos || close <= open + 1) {
        return false;
    }
    const std::wstring window_name = native_title.substr(open + 1, close - open - 1);
    return names_document(window_name, presentation_full_name);
}

bool find_document_path_in_window_collection(
    IDispatch* collection, std::uintptr_t expected_window_id,
    std::filesystem::path& presentation_path, std::string& diagnostics,
    const char* collection_name) {
    long count = 0;
    HRESULT hr = get_long_property(collection, L"Count", count);
    if (FAILED(hr)) {
        diagnostics += std::string(collection_name) + ": " +
                       hresult_message("Count", hr) + "\n";
        return false;
    }

    std::wstring native_title;
    std::wstring native_class;
    if (!get_native_window_identity(expected_window_id, native_title,
                                    native_class)) {
        diagnostics += std::string(collection_name) +
                       ": el HWND detectado dejó de ser válido.\n";
        return false;
    }

    diagnostics += std::string(collection_name) + ": Count=" +
                   std::to_string(count) + "; HWND detectado=" +
                   describe_native_window(expected_window_id) + "\n";

    const bool editing_windows =
        std::string(collection_name) == "Application.Windows";
    if (editing_windows) {
        if (!wide_equals(native_class, L"PPTFrameClass")) {
            diagnostics += "La clase nativa no corresponde a una ventana de edición PPTFrameClass.\n";
            return false;
        }

        const std::wstring suffix = L" - PowerPoint";
        std::wstring native_caption = native_title;
        if (native_caption.size() >= suffix.size() &&
            CompareStringOrdinal(native_caption.c_str() + native_caption.size() - suffix.size(),
                                 static_cast<int>(suffix.size()),
                                 suffix.c_str(), static_cast<int>(suffix.size()),
                                 TRUE) == CSTR_EQUAL) {
            native_caption.resize(native_caption.size() - suffix.size());
        }

        std::size_t matches = 0;
        std::filesystem::path matched_path;
        for (long index = 1; index <= count; ++index) {
            DispatchPtr window;
            hr = get_presentation_item(collection, index, window);
            if (FAILED(hr)) {
                diagnostics += std::string(collection_name) + "[" +
                               std::to_string(index) + "]: " +
                               hresult_message("Item", hr) + "\n";
                continue;
            }

            std::wstring caption;
            hr = get_string_property(window.get(), L"Caption", caption);
            if (FAILED(hr)) {
                diagnostics += std::string(collection_name) + "[" +
                               std::to_string(index) + "]: " +
                               hresult_message("Caption", hr) + "\n";
                continue;
            }
            if (!wide_equals(caption, native_caption)) continue;

            DispatchPtr presentation;
            hr = get_dispatch_property(window.get(), L"Presentation", presentation);
            if (FAILED(hr)) continue;
            std::wstring full_name;
            hr = get_string_property(presentation.get(), L"FullName", full_name);
            if (FAILED(hr) || full_name.empty()) continue;
            if (!names_document(caption, full_name)) {
                diagnostics += std::string(collection_name) + "[" +
                               std::to_string(index) +
                               "]: Caption no coincide con el nombre del archivo.\n";
                continue;
            }

            ++matches;
            matched_path = std::filesystem::path(full_name);
            diagnostics += std::string(collection_name) + "[" +
                           std::to_string(index) +
                           "]: Caption coincide y Presentation.FullName disponible.\n";
        }

        if (matches == 1) {
            presentation_path = matched_path;
            diagnostics += "Asociación de edición única confirmada por Caption y FullName.\n";
            return true;
        }
        diagnostics += matches == 0
            ? "No hubo coincidencia de Caption con la ventana nativa.\n"
            : "Coincidencia ambigua: varias ventanas comparten el mismo Caption.\n";
        return false;
    }

    // SlideShowWindow no expone HWND en el modelo COM de PowerPoint.
    // Solo se acepta una asociación si la ventana nativa es screenClass y
    // PowerPoint tiene exactamente una presentación en ejecución.
    if (!wide_equals(native_class, L"screenClass")) {
        diagnostics += "La clase nativa no corresponde a una ventana de presentación screenClass.\n";
        return false;
    }
    if (count != 1) {
        diagnostics += "La asociación de presentación requiere exactamente una SlideShowWindow; "
                       "se rechaza una colección vacía o ambigua.\n";
        return false;
    }

    DispatchPtr window;
    hr = get_presentation_item(collection, 1, window);
    if (FAILED(hr)) {
        diagnostics += hresult_message("SlideShowWindows.Item(1)", hr) + "\n";
        return false;
    }
    DispatchPtr presentation;
    hr = get_dispatch_property(window.get(), L"Presentation", presentation);
    if (FAILED(hr)) {
        diagnostics += hresult_message("SlideShowWindow.Presentation", hr) + "\n";
        return false;
    }
    std::wstring full_name;
    hr = get_string_property(presentation.get(), L"FullName", full_name);
    if (FAILED(hr) || full_name.empty()) {
        diagnostics += hresult_message("SlideShowWindow.Presentation.FullName", hr) + "\n";
        return false;
    }
    if (!slideshow_title_matches_presentation(native_title, full_name)) {
        diagnostics += "El título nativo de la presentación no coincide con el nombre del archivo "
                       "de SlideShowWindow.Presentation.\n";
        return false;
    }

    presentation_path = std::filesystem::path(full_name);
    diagnostics += "Asociación de presentación confirmada: HWND screenClass y única "
                   "SlideShowWindow con Presentation.FullName.\n";
    return true;
}

bool resolve_document_on_sta_thread(std::uintptr_t expected_window_id,
                                    std::filesystem::path& presentation_path,
                                    std::string& error) {
    const HRESULT init_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init_hr)) {
        error = hresult_message("No se pudo inicializar COM en el hilo STA", init_hr);
        return false;
    }

    bool success = false;
    CLSID application_clsid{};
    HRESULT hr = CLSIDFromProgID(L"PowerPoint.Application", &application_clsid);
    IUnknown* running_application = nullptr;
    std::string connection_diagnostics;
    if (SUCCEEDED(hr)) {
        hr = get_active_powerpoint_object(application_clsid, &running_application,
                                          connection_diagnostics, kPollingAttempts);
    }

    DispatchPtr application;
    if (SUCCEEDED(hr) && running_application) {
        hr = running_application->QueryInterface(
            IID_IDispatch, reinterpret_cast<void**>(application.put()));
        running_application->Release();
        running_application = nullptr;
    }

    if (FAILED(hr) || !application.get()) {
        error = hresult_message("No se pudo conectar con la instancia activa de PowerPoint", hr) +
                (connection_diagnostics.empty() ? std::string() : " " + connection_diagnostics);
    } else {
        std::string diagnostics;
        DispatchPtr windows;
        hr = get_dispatch_property(application.get(), L"Windows", windows);
        if (SUCCEEDED(hr)) {
            success = find_document_path_in_window_collection(
                windows.get(), expected_window_id, presentation_path,
                diagnostics, "Application.Windows");
        } else {
            diagnostics += hresult_message("Application.Windows", hr) + "\n";
        }

        if (!success) {
            DispatchPtr slide_show_windows;
            hr = get_dispatch_property(application.get(), L"SlideShowWindows",
                                       slide_show_windows);
            if (SUCCEEDED(hr)) {
                success = find_document_path_in_window_collection(
                    slide_show_windows.get(), expected_window_id, presentation_path,
                    diagnostics, "Application.SlideShowWindows");
            } else {
                diagnostics += hresult_message("Application.SlideShowWindows", hr) + "\n";
            }
        }

        if (!success) {
            error = "No se pudo asociar el HWND detectado con una presentación abierta de PowerPoint.\n" +
                    diagnostics;
        }
    }

    CoUninitialize();
    return success;
}

std::string hwnd_diagnostic(std::uintptr_t value) {
    std::ostringstream out;
    const auto hwnd = reinterpret_cast<HWND>(value);
    out << "0x" << std::hex << std::uppercase << value
        << " (IsWindow=" << (IsWindow(hwnd) ? "yes" : "no");
    if (IsWindow(hwnd)) {
        out << ", root=0x" << reinterpret_cast<std::uintptr_t>(GetAncestor(hwnd, GA_ROOT))
            << ", rootOwner=0x" << reinterpret_cast<std::uintptr_t>(GetAncestor(hwnd, GA_ROOTOWNER));
    }
    out << ")";
    return out.str();
}

HRESULT read_active_window_slide(IDispatch* application,
                                  const std::wstring& expected_path,
                                  ActiveSlide& active,
                                  std::string& diagnostics) {
    DispatchPtr active_window;
    HRESULT hr = get_dispatch_property(application, L"ActiveWindow", active_window);
    if (FAILED(hr)) {
        diagnostics += hresult_message("Application.ActiveWindow", hr) + "\n";
        return hr;
    }

    DispatchPtr active_presentation;
    hr = get_dispatch_property(active_window.get(), L"Presentation", active_presentation);
    if (FAILED(hr)) {
        diagnostics += hresult_message("ActiveWindow.Presentation", hr) + "\n";
        return hr;
    }

    std::wstring actual_path;
    hr = get_string_property(active_presentation.get(), L"FullName", actual_path);
    if (FAILED(hr)) {
        diagnostics += hresult_message("ActiveWindow.Presentation.FullName", hr) + "\n";
        return hr;
    }
    if (!same_path(normalized_path(expected_path), normalized_path(actual_path))) {
        diagnostics += "Application.ActiveWindow corresponde a otro documento de PowerPoint.\n";
        return E_ACCESSDENIED;
    }

    hr = read_window_slide(active_window.get(), active);
    if (FAILED(hr)) {
        diagnostics += hresult_message("ActiveWindow.View.Slide.SlideID", hr) + "\n";
        return hr;
    }

    diagnostics += "Application.ActiveWindow validada mediante Presentation.FullName.\n";
    return S_OK;
}

bool find_window_slide(IDispatch* collection, IDispatch* expected_presentation,
                       std::uintptr_t expected_hwnd, bool verify_presentation,
                       const char* collection_name, ActiveSlide& active,
                       std::string& diagnostics) {
    long count = 0;
    HRESULT hr = get_long_property(collection, L"Count", count);
    if (FAILED(hr)) {
        diagnostics += std::string(collection_name) + ": no se pudo leer Count; " +
                       hresult_message("Count", hr) + "\n";
        return false;
    }

    std::wstring native_title;
    std::wstring native_class;
    if (!get_native_window_identity(expected_hwnd, native_title,
                                    native_class) ||
        !wide_equals(native_class, L"screenClass")) {
        diagnostics += std::string(collection_name) +
                       ": el HWND no corresponde a una ventana de presentación válida.\n";
        return false;
    }
    if (count != 1) {
        diagnostics += std::string(collection_name) +
                       ": se requiere exactamente una SlideShowWindow; Count=" +
                       std::to_string(count) + ".\n";
        return false;
    }

    DispatchPtr window;
    hr = get_presentation_item(collection, 1, window);
    if (FAILED(hr)) {
        diagnostics += hresult_message("SlideShowWindows.Item(1)", hr) + "\n";
        return false;
    }

    if (verify_presentation) {
        DispatchPtr window_presentation;
        hr = get_dispatch_property(window.get(), L"Presentation", window_presentation);
        if (FAILED(hr)) {
            diagnostics += hresult_message("SlideShowWindow.Presentation", hr) + "\n";
            return false;
        }
        std::wstring actual_path;
        std::wstring expected_path;
        if (FAILED(get_string_property(window_presentation.get(), L"FullName", actual_path)) ||
            FAILED(get_string_property(expected_presentation, L"FullName", expected_path)) ||
            !same_path(normalized_path(actual_path), normalized_path(expected_path)) ||
            !slideshow_title_matches_presentation(native_title, actual_path)) {
            diagnostics += "La única SlideShowWindow no coincide con el documento y título detectados.\n";
            return false;
        }
    }

    hr = read_window_slide(window.get(), active);
    if (FAILED(hr)) {
        diagnostics += hresult_message("SlideShowWindow.View.Slide.SlideID", hr) + "\n";
        active = {};
        return false;
    }
    diagnostics += std::string(collection_name) +
                   ": asociación única confirmada por screenClass y Presentation.FullName.\n";
    return true;
}

std::mutex slide_sequence_mutex;

// Sin destruir al salir: un sondeo en segundo plano puede seguir en marcha.
SlideSequenceCache& slide_sequence_cache() {
    static auto* cache = new SlideSequenceCache;
    return *cache;
}

bool query_selection_on_sta_thread(const std::filesystem::path& presentation_path,
                                   std::uintptr_t expected_window_id,
                                   PowerPointSlideSelection& selection,
                                   bool allow_cached_sequence,
                                   std::string& error) {
    const HRESULT init_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init_hr)) {
        error = hresult_message("No se pudo inicializar COM en el hilo STA", init_hr);
        return false;
    }

    bool success = false;
    CLSID application_clsid{};
    HRESULT hr = CLSIDFromProgID(L"PowerPoint.Application", &application_clsid);
    IUnknown* running_application = nullptr;
    std::string connection_diagnostics;
    if (SUCCEEDED(hr)) {
        hr = get_active_powerpoint_object(application_clsid, &running_application,
                                          connection_diagnostics, kPollingAttempts);
    }
    DispatchPtr application;
    if (SUCCEEDED(hr) && running_application) {
        hr = running_application->QueryInterface(
            IID_IDispatch, reinterpret_cast<void**>(application.put()));
        running_application->Release();
    }

    if (FAILED(hr) || !application.get()) {
        error = hresult_message("No se pudo conectar con la instancia activa de PowerPoint", hr) +
                (connection_diagnostics.empty() ? std::string() : " " + connection_diagnostics);
    } else {
        DispatchPtr presentations;
        hr = get_dispatch_property(application.get(), L"Presentations", presentations);
        long count = 0;
        if (SUCCEEDED(hr)) hr = get_long_property(presentations.get(), L"Count", count);
        bool found_presentation = false;

        for (long index = 1; SUCCEEDED(hr) && index <= count; ++index) {
            DispatchPtr presentation;
            if (FAILED(get_presentation_item(presentations.get(), index, presentation))) continue;
            std::wstring full_name;
            if (FAILED(get_string_property(presentation.get(), L"FullName", full_name)) ||
                !same_path(normalized_path(presentation_path), normalized_path(full_name))) {
                continue;
            }
            found_presentation = true;

            DispatchPtr slides;
            hr = get_dispatch_property(presentation.get(), L"Slides", slides);
            long slide_count = 0;
            if (SUCCEEDED(hr)) hr = get_long_property(slides.get(), L"Count", slide_count);
            if (FAILED(hr) || slide_count <= 0) {
                error = hresult_message("No se pudo consultar la secuencia de diapositivas", hr);
                break;
            }

            ActiveSlide active_slide;
            std::string window_diagnostics;
            (void)read_active_window_slide(
                application.get(), normalized_path(presentation_path),
                active_slide, window_diagnostics);

            // En modo presentación PowerPoint puede no exponer la diapositiva
            // activa mediante Application.ActiveWindow. Consultar entonces la
            // colección de ventanas de presentación, específica de ese show.
            if (active_slide.id == 0) {
                DispatchPtr slide_show_windows;
                HRESULT slideshow_hr = get_dispatch_property(
                    application.get(), L"SlideShowWindows", slide_show_windows);
                if (SUCCEEDED(slideshow_hr)) {
                    (void)find_window_slide(slide_show_windows.get(), presentation.get(),
                                            expected_window_id, true,
                                            "Application.SlideShowWindows",
                                            active_slide, window_diagnostics);
                } else {
                    window_diagnostics += hresult_message("Application.SlideShowWindows",
                                                           slideshow_hr) + "\n";
                }
            }
            if (active_slide.id == 0) {
                std::ostringstream failure;
                failure << "PowerPoint no confirmó la diapositiva activa del documento "
                        << "detectado. HWND detectado=" << hwnd_diagnostic(expected_window_id)
                        << ".\n" << window_diagnostics;
                error = failure.str();
                break;
            }

            const std::wstring sequence_path = normalized_path(full_name);
            std::vector<std::string> slide_ids;
            if (allow_cached_sequence) {
                const std::lock_guard<std::mutex> lock(slide_sequence_mutex);
                const auto* cached = slide_sequence_cache().find(
                    sequence_path, slide_count, active_slide.index,
                    std::to_string(active_slide.id), SlideSequenceCache::Clock::now());
                if (cached) slide_ids = *cached;
            }
            if (slide_ids.empty()) {
                slide_ids.reserve(static_cast<std::size_t>(slide_count));
                for (long slide_index = 1; slide_index <= slide_count; ++slide_index) {
                    DispatchPtr slide;
                    if (FAILED(get_slide_item(slides.get(), slide_index, slide))) {
                        error = "No se pudo leer una diapositiva de la secuencia PowerPoint.";
                        break;
                    }
                    long slide_id = 0;
                    if (FAILED(get_long_property(slide.get(), L"SlideID", slide_id)) ||
                        slide_id <= 0) {
                        error = "PowerPoint devolvió un SlideID no válido.";
                        break;
                    }
                    slide_ids.push_back(std::to_string(slide_id));
                }
                if (!error.empty()) break;
                const std::lock_guard<std::mutex> lock(slide_sequence_mutex);
                slide_sequence_cache().store(
                    sequence_path, slide_ids, SlideSequenceCache::Clock::now());
            }

            const auto active = std::find(slide_ids.begin(), slide_ids.end(),
                                          std::to_string(active_slide.id));
            if (active == slide_ids.end()) {
                error = "La diapositiva activa no pertenece a la secuencia actual de PowerPoint.";
                break;
            }
            selection.window_id = expected_window_id;
            selection.page_number =
                static_cast<int>(std::distance(slide_ids.begin(), active)) + 1;
            selection.slide_ids = std::move(slide_ids);
            success = true;
            break;
        }

        if (!found_presentation && error.empty()) {
            error = "La instancia activa de PowerPoint no tiene abierta la presentación detectada.";
        } else if (FAILED(hr) && error.empty()) {
            error = hresult_message("No se pudo consultar PowerPoint", hr);
        }
    }

    CoUninitialize();
    return success;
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
        std::string connection_diagnostics;
        hr = get_active_powerpoint_object(application_clsid, &running_application,
                                          connection_diagnostics);
        if (FAILED(hr)) {
            error = "No se encontró una instancia activa de Microsoft PowerPoint. " +
                    hresult_message("GetActiveObject falló", hr) + " " + connection_diagnostics;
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


HRESULT set_string_property(IDispatch* object, const wchar_t* name,
                             const std::wstring& value) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(object, name, id);
    if (FAILED(hr)) return hr;
    VARIANT argument;
    VariantInit(&argument);
    argument.vt = VT_BSTR;
    argument.bstrVal = SysAllocStringLen(value.data(), static_cast<UINT>(value.size()));
    if (!argument.bstrVal) return E_OUTOFMEMORY;
    DISPID named_id = DISPID_PROPERTYPUT;
    DISPPARAMS params{&argument, &named_id, 1, 1};
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT,
                        &params, nullptr, nullptr, nullptr);
    VariantClear(&argument);
    return hr;
}

HRESULT invoke_no_arguments(IDispatch* object, const wchar_t* name) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(object, name, id);
    if (FAILED(hr)) return hr;
    DISPPARAMS params{};
    return object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
                          &params, nullptr, nullptr, nullptr);
}

HRESULT add_picture(IDispatch* shapes, const std::filesystem::path& png,
                    double left, double top, double width, double height,
                    DispatchPtr& shape) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = get_dispid(shapes, L"AddPicture", id);
    if (FAILED(hr)) return hr;

    VARIANT args[7];
    for (auto& arg : args) VariantInit(&arg);
    const std::wstring file = png.wstring();
    // COM arguments are supplied in reverse declaration order.
    args[0].vt = VT_R8; args[0].dblVal = height;
    args[1].vt = VT_R8; args[1].dblVal = width;
    args[2].vt = VT_R8; args[2].dblVal = top;
    args[3].vt = VT_R8; args[3].dblVal = left;
    args[4].vt = VT_BOOL; args[4].boolVal = VARIANT_TRUE;  // SaveWithDocument
    args[5].vt = VT_BOOL; args[5].boolVal = VARIANT_FALSE; // LinkToFile
    args[6].vt = VT_BSTR;
    args[6].bstrVal = SysAllocStringLen(file.data(), static_cast<UINT>(file.size()));
    if (!args[6].bstrVal) {
        for (auto& arg : args) VariantClear(&arg);
        return E_OUTOFMEMORY;
    }
    DISPPARAMS params{args, nullptr, 7, 0};
    VARIANT result;
    VariantInit(&result);
    hr = shapes->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
                        &params, &result, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (result.vt == VT_DISPATCH && result.pdispVal) {
            *shape.put() = result.pdispVal;
            result.vt = VT_EMPTY;
        } else {
            hr = DISP_E_TYPEMISMATCH;
        }
    }
    VariantClear(&result);
    for (auto& arg : args) VariantClear(&arg);
    return hr;
}

struct PowerPointInkImage {
    long slide_id{0};
    std::filesystem::path png;
    int x{0};
    int y{0};
    int width{0};
    int height{0};
    int ref_width{1};
    int ref_height{1};
};

bool save_ink_images_on_sta_thread(
    const std::filesystem::path& expected_path,
    const std::vector<PowerPointInkImage>& images,
    std::string& error) {
    const HRESULT init_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init_hr)) {
        error = hresult_message("No se pudo inicializar COM en el hilo STA", init_hr);
        return false;
    }

    const auto com_started = std::chrono::steady_clock::now();
    auto elapsed_ms = [](const auto& from, const auto& to) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
    };
    bool success = false;
    CLSID clsid{};
    HRESULT hr = CLSIDFromProgID(L"PowerPoint.Application", &clsid);
    IUnknown* unknown = nullptr;
    std::string connection;
    if (SUCCEEDED(hr)) hr = get_active_powerpoint_object(clsid, &unknown, connection);
    DispatchPtr application;
    if (SUCCEEDED(hr) && unknown) {
        hr = unknown->QueryInterface(IID_IDispatch,
                                     reinterpret_cast<void**>(application.put()));
        unknown->Release();
        unknown = nullptr;
    }
    if (FAILED(hr) || !application.get()) {
        error = hresult_message("No se pudo conectar con PowerPoint para guardar", hr) +
                " " + connection;
        CoUninitialize();
        return false;
    }

    const auto connected_at = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] conexión COM PowerPoint="
              << elapsed_ms(com_started, connected_at) << " ms.\\n";

    DispatchPtr presentations;
    hr = get_dispatch_property(application.get(), L"Presentations", presentations);
    long presentation_count = 0;
    if (SUCCEEDED(hr)) hr = get_long_property(presentations.get(), L"Count", presentation_count);
    DispatchPtr presentation;
    const std::wstring wanted = normalized_path(expected_path);
    for (long i = 1; SUCCEEDED(hr) && i <= presentation_count; ++i) {
        DispatchPtr candidate;
        if (FAILED(get_presentation_item(presentations.get(), i, candidate))) continue;
        std::wstring full_name;
        if (SUCCEEDED(get_string_property(candidate.get(), L"FullName", full_name)) &&
            same_path(wanted, normalized_path(full_name))) {
            presentation = DispatchPtr{};
            // Keep the COM reference returned by Item.
            presentation = std::move(candidate);
            break;
        }
    }
    if (!presentation.get()) {
        error = "La presentación exacta ya no está abierta en PowerPoint; no se guardaron anotaciones.";
        CoUninitialize();
        return false;
    }

    DispatchPtr slides, page_setup;
    hr = get_dispatch_property(presentation.get(), L"Slides", slides);
    if (SUCCEEDED(hr)) hr = get_dispatch_property(presentation.get(), L"PageSetup", page_setup);
    long slide_width = 0, slide_height = 0, slide_count = 0;
    if (SUCCEEDED(hr)) hr = get_long_property(page_setup.get(), L"SlideWidth", slide_width);
    if (SUCCEEDED(hr)) hr = get_long_property(page_setup.get(), L"SlideHeight", slide_height);
    if (SUCCEEDED(hr)) hr = get_long_property(slides.get(), L"Count", slide_count);
    if (FAILED(hr) || slide_width <= 0 || slide_height <= 0 || slide_count <= 0) {
        error = hresult_message("No se pudo consultar la geometría de PowerPoint", hr);
        CoUninitialize();
        return false;
    }

    const auto presentation_resolved_at = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] localizar presentación y consultar geometría="
              << elapsed_ms(connected_at, presentation_resolved_at) << " ms.\\n";

    // Resolve and validate every stable SlideID before changing any slide.
    // This prevents a partial update if a later annotation refers to a stale ID.
    std::vector<DispatchPtr> target_slides;
    target_slides.reserve(images.size());
    for (const auto& image : images) {
        if (image.slide_id <= 0 || image.width <= 0 || image.height <= 0 ||
            image.ref_width <= 0 || image.ref_height <= 0) {
            error = "Se rechazó una anotación sin SlideID o geometría válida.";
            CoUninitialize();
            return false;
        }
        DispatchPtr slide;
        for (long index = 1; index <= slide_count; ++index) {
            DispatchPtr candidate;
            if (FAILED(get_slide_item(slides.get(), index, candidate))) continue;
            long id = 0;
            if (SUCCEEDED(get_long_property(candidate.get(), L"SlideID", id)) &&
                id == image.slide_id) {
                slide = std::move(candidate);
                break;
            }
        }
        if (!slide.get()) {
            error = "No se encontró en PowerPoint el SlideID " + std::to_string(image.slide_id) +
                    "; se canceló el guardado para evitar asignar trazos a otra diapositiva.";
            CoUninitialize();
            return false;
        }
        target_slides.push_back(std::move(slide));
    }

    const auto slides_resolved_at = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] resolver SlideID de "
              << images.size() << " diapositiva(s)="
              << elapsed_ms(presentation_resolved_at, slides_resolved_at) << " ms.\\n";

    for (std::size_t image_index = 0; image_index < images.size(); ++image_index) {
        const auto& image = images[image_index];
        DispatchPtr& slide = target_slides[image_index];
        DispatchPtr shapes;
        hr = get_dispatch_property(slide.get(), L"Shapes", shapes);
        if (FAILED(hr)) {
            error = hresult_message("No se pudo consultar Shapes de la diapositiva", hr);
            CoUninitialize();
            return false;
        }

        long shape_count = 0;
        hr = get_long_property(shapes.get(), L"Count", shape_count);
        if (FAILED(hr)) {
            error = hresult_message("No se pudo consultar la cantidad de objetos", hr);
            CoUninitialize();
            return false;
        }
        for (long index = shape_count; index >= 1; --index) {
            DispatchPtr old_shape;
            if (FAILED(get_presentation_item(shapes.get(), index, old_shape))) continue;
            std::wstring old_name;
            if (FAILED(get_string_property(old_shape.get(), L"Name", old_name)) ||
                old_name != L"MintInk_Current_" + std::to_wstring(image.slide_id)) continue;

            // Each successful save is an incremental layer. Preserve the
            // previous committed image and add the newly pending strokes as
            // another layer; never delete an earlier saved annotation.
            const std::wstring history_name =
                L"MintInk_History_" + std::to_wstring(image.slide_id) +
                L"_" + std::to_wstring(GetTickCount64());
            hr = set_string_property(old_shape.get(), L"Name", history_name);
            if (FAILED(hr)) {
                error = hresult_message("No se pudo actualizar la capa anterior de Mint Ink", hr);
                CoUninitialize();
                return false;
            }
        }

        // Map viewport-relative PNG geometry to PowerPoint's point-based
        // slide coordinate system, preserving aspect and original placement.
        const double sx = static_cast<double>(slide_width) /
                          static_cast<double>(std::max(1, image.ref_width));
        const double sy = static_cast<double>(slide_height) /
                          static_cast<double>(std::max(1, image.ref_height));
        DispatchPtr shape;
        const double left = static_cast<double>(image.x) * sx;
        const double top = static_cast<double>(image.y) * sy;
        const double width = static_cast<double>(image.width) * sx;
        const double height = static_cast<double>(image.height) * sy;
        hr = add_picture(shapes.get(), image.png, left, top, width, height, shape);
        if (FAILED(hr)) {
            error = hresult_message("PowerPoint no pudo insertar el PNG de anotaciones", hr);
            CoUninitialize();
            return false;
        }
        hr = set_string_property(shape.get(), L"Name",
                                 L"MintInk_Current_" + std::to_wstring(image.slide_id));
        if (FAILED(hr)) {
            error = hresult_message("No se pudo identificar la imagen insertada", hr);
            CoUninitialize();
            return false;
        }
    }

    const auto insertion_finished_at = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] insertar imágenes="
              << elapsed_ms(slides_resolved_at, insertion_finished_at) << " ms.\\n";

    const auto save_started_at = std::chrono::steady_clock::now();
    hr = invoke_no_arguments(presentation.get(), L"Save");
    const auto save_finished_at = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] Presentation.Save="
              << elapsed_ms(save_started_at, save_finished_at) << " ms; total COM="
              << elapsed_ms(com_started, save_finished_at) << " ms.\\n";
    if (FAILED(hr)) {
        error = hresult_message("PowerPoint no pudo guardar la presentación abierta", hr);
    } else {
        success = true;
    }

    const auto release_started_at = std::chrono::steady_clock::now();
    target_slides.clear();
    page_setup.reset();
    slides.reset();
    presentation.reset();
    presentations.reset();
    application.reset();
    const auto release_finished_at = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] liberar objetos COM="
              << elapsed_ms(release_started_at, release_finished_at) << " ms.\\n";

    const auto uninitialize_started_at = std::chrono::steady_clock::now();
    CoUninitialize();
    const auto uninitialize_finished_at = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] CoUninitialize="
              << elapsed_ms(uninitialize_started_at, uninitialize_finished_at) << " ms; "
              << "total hilo STA="
              << elapsed_ms(com_started, uninitialize_finished_at) << " ms.\\n";
    return success;
}

bool save_powerpoint_session_via_com(const PresentationSession& session,
                                     std::string& error) {
    if (!session.has_document() ||
        (session.document().format != DocumentFormat::PPTX &&
         session.document().format != DocumentFormat::PPTM)) {
        error = "La sesión no contiene una presentación PPTX/PPTM válida.";
        return false;
    }

    const auto temp_root = std::filesystem::temp_directory_path() /
        ("mint_ink_com_save_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(temp_root, ec);
    if (ec) {
        error = "No se pudo crear el directorio temporal para las anotaciones: " + ec.message();
        return false;
    }

    const auto overall_started = std::chrono::steady_clock::now();
    const auto render_started = overall_started;
    std::vector<PowerPointInkImage> images;
    for (const auto& [page, annotation] : session.pages()) {
        (void)page;
        if (annotation.strokes.empty()) continue;
        long slide_id = 0;
        try {
            slide_id = std::stol(annotation.slide_id);
        } catch (...) {
            error = "Una página anotada no tiene un SlideID COM válido; no se guardó.";
            std::filesystem::remove_all(temp_root, ec);
            return false;
        }
        const auto png = temp_root / ("slide_" + std::to_string(slide_id) + ".png");
        CairoRenderer::RenderedStrokesPng rendered{};
        std::string render_error;
        if (!CairoRenderer::render_transparent_strokes_png(
                annotation.strokes, annotation.ref_x, annotation.ref_y,
                annotation.ref_w, annotation.ref_h, png, &rendered, &render_error)) {
            error = "No se pudieron renderizar las anotaciones de la diapositiva " +
                    std::to_string(page) + ": " + render_error;
            std::filesystem::remove_all(temp_root, ec);
            return false;
        }
        PowerPointInkImage image;
        image.slide_id = slide_id;
        image.png = png;
        image.x = rendered.image_x;
        image.y = rendered.image_y;
        image.width = rendered.image_w;
        image.height = rendered.image_h;
        image.ref_width = annotation.ref_w;
        image.ref_height = annotation.ref_h;
        images.push_back(std::move(image));
    }
    const auto render_finished = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] renderizar "
              << images.size() << " PNG(s)="
              << std::chrono::duration_cast<std::chrono::milliseconds>(
                     render_finished - render_started).count()
              << " ms.\\n";

    if (images.empty()) {
        // A previous successful save may already have cleared the virtual
        // board. Treat a repeated Save click with no pending ink as a no-op.
        std::filesystem::remove_all(temp_root, ec);
        return true;
    }

    bool success = false;
    std::chrono::steady_clock::time_point worker_started{};
    std::chrono::steady_clock::time_point worker_finished{};
    try {
        std::thread worker([&]() {
            worker_started = std::chrono::steady_clock::now();
            success = save_ink_images_on_sta_thread(
                std::filesystem::path(session.document().file_path), images, error);
            worker_finished = std::chrono::steady_clock::now();
        });
        const auto join_started = std::chrono::steady_clock::now();
        worker.join();
        const auto join_finished = std::chrono::steady_clock::now();
        const auto worker_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            worker_finished - worker_started).count();
        const auto join_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            join_finished - join_started).count();
        std::cerr << "Mint Ink: [SAVE-TIME] hilo STA activo=" << worker_ms
                  << " ms; espera de join=" << join_ms << " ms.\\n";
    } catch (const std::exception& exception) {
        error = std::string("No se pudo iniciar el guardado COM de PowerPoint: ") +
                exception.what();
    }
    const auto com_finished = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] ejecución COM (incluye espera del hilo)="
              << std::chrono::duration_cast<std::chrono::milliseconds>(
                     com_finished - render_finished).count()
              << " ms.\\n";
    std::filesystem::remove_all(temp_root, ec);
    const auto overall_finished = std::chrono::steady_clock::now();
    std::cerr << "Mint Ink: [SAVE-TIME] limpieza temporal="
              << std::chrono::duration_cast<std::chrono::milliseconds>(
                     overall_finished - com_finished).count()
              << " ms; total del guardado="
              << std::chrono::duration_cast<std::chrono::milliseconds>(
                     overall_finished - overall_started).count()
              << " ms.\\n";
    return success;
}

}  // namespace

bool resolve_open_powerpoint_document(
    std::uintptr_t expected_window_id,
    std::filesystem::path& presentation_path,
    std::string* error_out) {
    if (expected_window_id == 0) {
        if (error_out) *error_out = "La ventana detectada de PowerPoint no tiene un HWND válido.";
        return false;
    }

    std::string error;
    bool success = false;
    try {
        std::thread worker([&]() {
            success = resolve_document_on_sta_thread(
                expected_window_id, presentation_path, error);
        });
        worker.join();
    } catch (const std::exception& exception) {
        error = std::string("No se pudo iniciar la resolución COM de PowerPoint: ") +
                exception.what();
    }

    if (success) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(presentation_path, ec) || ec) {
            success = false;
            error = "PowerPoint devolvió FullName, pero el archivo no existe o no es accesible.";
        }
    }
    if (!success && error_out) *error_out = error;
    return success;
}

bool query_open_powerpoint_slide_selection(
    const std::filesystem::path& presentation_path,
    std::uintptr_t expected_window_id,
    PowerPointSlideSelection& selection,
    std::string* error_out,
    bool allow_cached_sequence) {
    if (expected_window_id == 0) {
        if (error_out) *error_out = "La ventana detectada de PowerPoint no tiene un HWND válido.";
        return false;
    }
    std::string error;
    bool success = false;
    try {
        std::thread worker([&]() {
            success = query_selection_on_sta_thread(
                presentation_path, expected_window_id, selection,
                allow_cached_sequence, error);
        });
        worker.join();
    } catch (const std::exception& exception) {
        error = std::string("No se pudo iniciar la consulta COM de PowerPoint: ") +
                exception.what();
    }
    if (!success && error_out) *error_out = error;
    return success;
}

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

bool save_open_powerpoint_annotations(const PresentationSession& session,
                                      std::string* error_out) {
    std::string error;
    const bool success = save_powerpoint_session_via_com(session, error);
    if (!success && error_out) *error_out = error;
    return success;
}

}  // namespace mint_ink

#endif  // _WIN32
