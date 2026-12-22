#include "platform/win32/win32_powerpoint_adapter.hpp"

#ifdef _WIN32

#define NOMINMAX
#include <windows.h>
#include <oleauto.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <thread>

namespace mint_ink {
namespace {

class Dispatch {
public:
    Dispatch() = default;
    ~Dispatch() { if (value_) value_->Release(); }
    Dispatch(const Dispatch&) = delete;
    Dispatch& operator=(const Dispatch&) = delete;
    IDispatch* get() const { return value_; }
    IDispatch** put() { if (value_) value_->Release(); value_ = nullptr; return &value_; }
private:
    IDispatch* value_{nullptr};
};

std::string hr_error(const char* operation, HRESULT hr) {
    char buffer[160]{};
    std::snprintf(buffer, sizeof(buffer), "%s (HRESULT 0x%08lX).",
                  operation, static_cast<unsigned long>(hr));
    return buffer;
}

HRESULT dispid(IDispatch* object, const wchar_t* name, DISPID& id) {
    LPOLESTR mutable_name = const_cast<LPOLESTR>(name);
    return object->GetIDsOfNames(IID_NULL, &mutable_name, 1, LOCALE_USER_DEFAULT, &id);
}

HRESULT property_dispatch(IDispatch* object, const wchar_t* name, Dispatch& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = dispid(object, name, id);
    if (FAILED(hr)) return hr;
    DISPPARAMS params{};
    VARIANT value; VariantInit(&value);
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET,
                        &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt == VT_DISPATCH && value.pdispVal) {
            *result.put() = value.pdispVal; value.vt = VT_EMPTY;
        } else if (value.vt == VT_UNKNOWN && value.punkVal) {
            hr = value.punkVal->QueryInterface(IID_IDispatch,
                                                reinterpret_cast<void**>(result.put()));
        } else hr = DISP_E_TYPEMISMATCH;
    }
    VariantClear(&value);
    return hr;
}

HRESULT property_long(IDispatch* object, const wchar_t* name, long& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = dispid(object, name, id);
    if (FAILED(hr)) return hr;
    DISPPARAMS params{};
    VARIANT value; VariantInit(&value);
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET,
                        &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt != VT_I4) hr = VariantChangeType(&value, &value, 0, VT_I4);
        if (SUCCEEDED(hr) && value.vt == VT_I4) result = value.lVal;
        else if (SUCCEEDED(hr)) hr = DISP_E_TYPEMISMATCH;
    }
    VariantClear(&value);
    return hr;
}

HRESULT property_intptr(IDispatch* object, const wchar_t* name, std::uintptr_t& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = dispid(object, name, id);
    if (FAILED(hr)) return hr;
    DISPPARAMS params{};
    VARIANT value; VariantInit(&value);
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET,
                        &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt != VT_I8) hr = VariantChangeType(&value, &value, 0, VT_I8);
        if (SUCCEEDED(hr) && value.vt == VT_I8)
            result = static_cast<std::uintptr_t>(value.llVal);
        else if (SUCCEEDED(hr)) hr = DISP_E_TYPEMISMATCH;
    }
    VariantClear(&value);
    return hr;
}

HRESULT property_string(IDispatch* object, const wchar_t* name, std::wstring& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = dispid(object, name, id);
    if (FAILED(hr)) return hr;
    DISPPARAMS params{};
    VARIANT value; VariantInit(&value);
    hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET,
                        &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt != VT_BSTR) hr = VariantChangeType(&value, &value, 0, VT_BSTR);
        if (SUCCEEDED(hr) && value.vt == VT_BSTR && value.bstrVal)
            result.assign(value.bstrVal, SysStringLen(value.bstrVal));
        else if (SUCCEEDED(hr)) hr = DISP_E_TYPEMISMATCH;
    }
    VariantClear(&value);
    return hr;
}

HRESULT item_dispatch(IDispatch* collection, long index, Dispatch& result) {
    DISPID id = DISPID_UNKNOWN;
    HRESULT hr = dispid(collection, L"Item", id);
    if (FAILED(hr)) return hr;
    VARIANT arg; VariantInit(&arg); arg.vt = VT_I4; arg.lVal = index;
    DISPPARAMS params{&arg, nullptr, 1, 0};
    VARIANT value; VariantInit(&value);
    hr = collection->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT,
                            DISPATCH_METHOD | DISPATCH_PROPERTYGET,
                            &params, &value, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        if (value.vt == VT_DISPATCH && value.pdispVal) {
            *result.put() = value.pdispVal; value.vt = VT_EMPTY;
        } else hr = DISP_E_TYPEMISMATCH;
    }
    VariantClear(&value);
    return hr;
}

std::wstring normalized_path(const std::filesystem::path& path) {
    std::error_code ec;
    auto p = std::filesystem::absolute(path, ec);
    if (ec) p = path;
    return p.lexically_normal().wstring();
}

bool paths_equal(const std::wstring& a, const std::wstring& b) {
    return !a.empty() && !b.empty() &&
        CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()),
                             b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

HRESULT read_window_slide_id(IDispatch* window, std::uintptr_t& hwnd, long& slide_id) {
    HRESULT hr = property_intptr(window, L"HWND", hwnd);
    if (FAILED(hr)) return hr;
    Dispatch view;
    hr = property_dispatch(window, L"View", view);
    if (FAILED(hr)) return hr;
    Dispatch slide;
    hr = property_dispatch(view.get(), L"Slide", slide);
    if (FAILED(hr)) return hr;
    return property_long(slide.get(), L"SlideID", slide_id);
}

HRESULT read_slide_sequence(IDispatch* presentation,
                            std::vector<std::string>& ids) {
    Dispatch slides;
    HRESULT hr = property_dispatch(presentation, L"Slides", slides);
    if (FAILED(hr)) return hr;
    long count = 0;
    hr = property_long(slides.get(), L"Count", count);
    if (FAILED(hr) || count <= 0) return FAILED(hr) ? hr : E_FAIL;
    ids.clear();
    ids.reserve(static_cast<std::size_t>(count));
    for (long i = 1; i <= count; ++i) {
        Dispatch slide;
        hr = item_dispatch(slides.get(), i, slide);
        if (FAILED(hr)) return hr;
        long slide_id = 0;
        hr = property_long(slide.get(), L"SlideID", slide_id);
        if (FAILED(hr) || slide_id <= 0) return FAILED(hr) ? hr : E_FAIL;
        ids.push_back(std::to_string(slide_id));
    }
    return S_OK;
}

bool inspect_window_collection(IDispatch* collection, IDispatch* presentation,
                               std::uintptr_t expected_hwnd,
                               long& selected_slide_id, std::string& error) {
    long count = 0;
    HRESULT hr = property_long(collection, L"Count", count);
    if (FAILED(hr)) { error = hr_error("No se pudo consultar la colección de ventanas PowerPoint", hr); return false; }
    for (long i = 1; i <= count; ++i) {
        Dispatch window;
        hr = item_dispatch(collection, i, window);
        if (FAILED(hr)) continue;
        std::uintptr_t hwnd = 0;
        long slide_id = 0;
        hr = read_window_slide_id(window.get(), hwnd, slide_id);
        if (FAILED(hr) || hwnd != expected_hwnd)
            continue;

        // For slide-show windows, ensure the window belongs to the requested
        // presentation. DocumentWindows are already scoped by Presentation.Windows.
        Dispatch window_presentation;
        if (SUCCEEDED(property_dispatch(window.get(), L"Presentation", window_presentation))) {
            std::wstring actual, expected;
            if (FAILED(property_string(window_presentation.get(), L"FullName", actual)) ||
                FAILED(property_string(presentation, L"FullName", expected)) ||
                !paths_equal(actual, expected)) continue;
        }
        selected_slide_id = slide_id;
        return true;
    }
    return false;
}

bool query_on_sta(const std::filesystem::path& path, std::uintptr_t expected_hwnd,
                  PowerPointSlideSelection& output, std::string& error) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init)) { error = hr_error("No se pudo inicializar COM STA", init); return false; }

    bool success = false;
    CLSID clsid{};
    HRESULT hr = CLSIDFromProgID(L"PowerPoint.Application", &clsid);
    IUnknown* unknown = nullptr;
    if (SUCCEEDED(hr)) hr = GetActiveObject(clsid, nullptr, &unknown);
    Dispatch app;
    if (SUCCEEDED(hr) && unknown) {
        hr = unknown->QueryInterface(IID_IDispatch, reinterpret_cast<void**>(app.put()));
        unknown->Release();
    }
    if (FAILED(hr) || !app.get()) {
        error = hr_error("No se pudo conectar con la instancia activa de PowerPoint", hr);
    } else {
        Dispatch presentations;
        hr = property_dispatch(app.get(), L"Presentations", presentations);
        long count = 0;
        if (SUCCEEDED(hr)) hr = property_long(presentations.get(), L"Count", count);
        bool found_presentation = false;
        for (long i = 1; SUCCEEDED(hr) && i <= count; ++i) {
            Dispatch presentation;
            if (FAILED(item_dispatch(presentations.get(), i, presentation))) continue;
            std::wstring full_name;
            if (FAILED(property_string(presentation.get(), L"FullName", full_name)) ||
                !paths_equal(normalized_path(path), normalized_path(full_name))) continue;
            found_presentation = true;

            std::vector<std::string> ids;
            hr = read_slide_sequence(presentation.get(), ids);
            if (FAILED(hr)) { error = hr_error("No se pudo leer la identidad de las diapositivas", hr); break; }

            long active_slide_id = 0;
            Dispatch windows;
            if (SUCCEEDED(property_dispatch(presentation.get(), L"Windows", windows))) {
                (void)inspect_window_collection(windows.get(), presentation.get(),
                                                expected_hwnd, active_slide_id, error);
            }
            if (active_slide_id == 0) {
                Dispatch show_windows;
                if (SUCCEEDED(property_dispatch(app.get(), L"SlideShowWindows", show_windows))) {
                    (void)inspect_window_collection(show_windows.get(), presentation.get(),
                                                    expected_hwnd, active_slide_id, error);
                }
            }
            if (active_slide_id == 0) {
                error = "PowerPoint no confirmó una ventana de edición o presentación con el HWND detectado.";
                break;
            }
            const auto it = std::find(ids.begin(), ids.end(), std::to_string(active_slide_id));
            if (it == ids.end()) {
                error = "La diapositiva activa no pertenece a la secuencia actual de la presentación.";
                break;
            }
            output.window_id = expected_hwnd;
            output.page_number = static_cast<int>(std::distance(ids.begin(), it)) + 1;
            output.slide_ids = std::move(ids);
            success = true;
            break;
        }
        if (!found_presentation && error.empty())
            error = "La instancia de PowerPoint no tiene abierta la presentación detectada.";
    }
    CoUninitialize();
    return success;
}

}  // namespace

bool query_powerpoint_slide_selection(
    const std::filesystem::path& presentation_path,
    std::uintptr_t expected_window_id,
    PowerPointSlideSelection& selection,
    std::string* error_out) {
    if (expected_window_id == 0) {
        if (error_out) *error_out = "La ventana detectada de PowerPoint no tiene un identificador válido.";
        return false;
    }
    std::string error;
    bool success = false;
    try {
        std::thread worker([&] { success = query_on_sta(presentation_path, expected_window_id, selection, error); });
        worker.join();
    } catch (const std::exception& ex) {
        error = std::string("No se pudo iniciar la consulta COM de PowerPoint: ") + ex.what();
    }
    if (!success && error_out) *error_out = error;
    return success;
}

}  // namespace mint_ink

#endif
