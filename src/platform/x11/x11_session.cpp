#include "platform/x11/x11_session.hpp"

#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace mint_ink {

bool is_wayland_session() {
    const char* sess = std::getenv("XDG_SESSION_TYPE");
    if (!sess) {
        return false;
    }
    std::string lower(sess);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return lower == "wayland";
}

X11OverlaySession::~X11OverlaySession() {
    shutdown();
}

bool X11OverlaySession::find_argb_visual() {
    const int scr = DefaultScreen(dpy_);
    XVisualInfo tpl{};
    tpl.screen = scr;
    tpl.depth = 32;
    tpl.c_class = TrueColor;

    int count = 0;
    XVisualInfo* list = XGetVisualInfo(dpy_, VisualScreenMask | VisualDepthMask | VisualClassMask, &tpl, &count);
    if (!list) {
        return false;
    }

    for (int i = 0; i < count; ++i) {
        XRenderPictFormat* fmt = XRenderFindVisualFormat(dpy_, list[i].visual);
        if (fmt && fmt->type == PictTypeDirect && fmt->direct.alphaMask > 0) {
            argb_visual_ = list[i].visual;
            argb_depth_ = list[i].depth;
            XFree(list);
            return true;
        }
    }
    XFree(list);
    return false;
}

bool X11OverlaySession::init(const MonitorRect& initial_monitor, std::string* error_out) {
    dpy_ = XOpenDisplay(nullptr);
    if (!dpy_) {
        if (error_out) *error_out = "No se pudo abrir la conexión X11 (DISPLAY no disponible).";
        return false;
    }

    const int scr = DefaultScreen(dpy_);
    const Window root = RootWindow(dpy_, scr);

    int xfixes_err = 0;
    if (!XFixesQueryExtension(dpy_, &xfixes_event_base_, &xfixes_err)) {
        if (error_out) *error_out = "Extensión XFixes no disponible en el servidor X11.";
        shutdown();
        return false;
    }

    int xrandr_err = 0;
    if (XRRQueryExtension(dpy_, &xrandr_event_base_, &xrandr_err)) {
        XRRSelectInput(dpy_, root, RRScreenChangeNotifyMask);
    }

    const std::string cm_name = "_NET_WM_CM_S" + std::to_string(scr);
    cm_atom_ = XInternAtom(dpy_, cm_name.c_str(), False);
    compositor_active_ = check_compositor_active();
    XFixesSelectSelectionInput(dpy_, root, cm_atom_, XFixesSetSelectionOwnerNotifyMask);

    if (!find_argb_visual()) {
        argb_visual_ = DefaultVisual(dpy_, scr);
        argb_depth_ = DefaultDepth(dpy_, scr);
        colormap_ = DefaultColormap(dpy_, scr);
    } else {
        colormap_ = XCreateColormap(dpy_, root, argb_visual_, AllocNone);
    }

    current_monitor_ = initial_monitor;

    XSetWindowAttributes attrs{};
    attrs.override_redirect = True;
    attrs.colormap = colormap_;
    attrs.background_pixel = 0;
    attrs.border_pixel = 0;
    attrs.event_mask = ExposureMask | KeyPressMask | StructureNotifyMask;

    canvas_win_ = XCreateWindow(
        dpy_, root,
        current_monitor_.x, current_monitor_.y,
        static_cast<unsigned int>(std::max(1, current_monitor_.width)),
        static_cast<unsigned int>(std::max(1, current_monitor_.height)),
        0, argb_depth_, InputOutput, argb_visual_,
        CWOverrideRedirect | CWColormap | CWBackPixel | CWBorderPixel | CWEventMask,
        &attrs);

    if (canvas_win_ == None) {
        if (error_out) *error_out = "Fallo al crear la Ventana Lienzo X11.";
        shutdown();
        return false;
    }

    apply_wm_hints();
    set_interactive(false);
    XMapRaised(dpy_, canvas_win_);
    XFlush(dpy_);
    return true;
}

void X11OverlaySession::apply_wm_hints() {
    const Atom net_wm_state = XInternAtom(dpy_, "_NET_WM_STATE", False);
    const Atom state_above = XInternAtom(dpy_, "_NET_WM_STATE_ABOVE", False);
    const Atom state_sticky = XInternAtom(dpy_, "_NET_WM_STATE_STICKY", False);
    Atom states[2] = {state_above, state_sticky};
    XChangeProperty(dpy_, canvas_win_, net_wm_state, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<unsigned char*>(states), 2);
}

void X11OverlaySession::shutdown() {
    if (dpy_) {
        if (canvas_win_ != None) {
            XDestroyWindow(dpy_, canvas_win_);
            canvas_win_ = None;
        }
        if (colormap_ != None && colormap_ != DefaultColormap(dpy_, DefaultScreen(dpy_))) {
            XFreeColormap(dpy_, colormap_);
            colormap_ = None;
        }
        XCloseDisplay(dpy_);
        dpy_ = nullptr;
    }
}

void X11OverlaySession::set_interactive(bool interactive, const MonitorRect* toolbar_hole) {
    interactive_ = interactive;
    has_input_hole_ = (toolbar_hole != nullptr && toolbar_hole->width > 0 && toolbar_hole->height > 0);
    if (has_input_hole_) {
        input_hole_ = *toolbar_hole;
    }
    apply_input_shape();
}

void X11OverlaySession::apply_input_shape() {
    if (!dpy_ || canvas_win_ == None) {
        return;
    }

    if (!interactive_) {
        XserverRegion empty = XFixesCreateRegion(dpy_, nullptr, 0);
        XFixesSetWindowShapeRegion(dpy_, canvas_win_, ShapeInput, 0, 0, empty);
        XFixesDestroyRegion(dpy_, empty);
        XFlush(dpy_);
        return;
    }

    const int win_w = std::max(1, current_monitor_.width);
    const int win_h = std::max(1, current_monitor_.height);

    if (!has_input_hole_) {
        XFixesSetWindowShapeRegion(dpy_, canvas_win_, ShapeInput, 0, 0, None);
        XFlush(dpy_);
        return;
    }

    // Rectangle of the toolbar expressed in canvas-local coordinates.
    int hx = input_hole_.x - current_monitor_.x;
    int hy = input_hole_.y - current_monitor_.y;
    const int hr = hx + input_hole_.width;
    const int hb = hy + input_hole_.height;

    const int cx0 = std::clamp(hx, 0, win_w);
    const int cy0 = std::clamp(hy, 0, win_h);
    const int cx1 = std::clamp(hr, 0, win_w);
    const int cy1 = std::clamp(hb, 0, win_h);

    if (cx0 >= cx1 || cy0 >= cy1) {
        XFixesSetWindowShapeRegion(dpy_, canvas_win_, ShapeInput, 0, 0, None);
        XFlush(dpy_);
        return;
    }

    XRectangle rects[4]{};
    int n = 0;
    if (cy0 > 0) {
        rects[n++] = XRectangle{0, 0, static_cast<unsigned short>(win_w), static_cast<unsigned short>(cy0)};
    }
    if (cy1 < win_h) {
        rects[n++] = XRectangle{0, static_cast<short>(cy1), static_cast<unsigned short>(win_w),
                                static_cast<unsigned short>(win_h - cy1)};
    }
    if (cx0 > 0) {
        rects[n++] = XRectangle{0, static_cast<short>(cy0), static_cast<unsigned short>(cx0),
                                static_cast<unsigned short>(cy1 - cy0)};
    }
    if (cx1 < win_w) {
        rects[n++] = XRectangle{static_cast<short>(cx1), static_cast<short>(cy0),
                                static_cast<unsigned short>(win_w - cx1),
                                static_cast<unsigned short>(cy1 - cy0)};
    }

    XserverRegion region = XFixesCreateRegion(dpy_, rects, n);
    XFixesSetWindowShapeRegion(dpy_, canvas_win_, ShapeInput, 0, 0, region);
    XFixesDestroyRegion(dpy_, region);
    XFlush(dpy_);
}

void X11OverlaySession::reposition(const MonitorRect& monitor) {
    current_monitor_ = monitor;
    if (!dpy_ || canvas_win_ == None) {
        return;
    }
    XMoveResizeWindow(dpy_, canvas_win_, monitor.x, monitor.y,
                      static_cast<unsigned int>(std::max(1, monitor.width)),
                      static_cast<unsigned int>(std::max(1, monitor.height)));
    if (interactive_) {
        apply_input_shape();
    }
    XFlush(dpy_);
}

MonitorRect X11OverlaySession::window_root_rect(Window win) const {
    MonitorRect rect{};
    if (!dpy_ || win == None) {
        return rect;
    }
    XWindowAttributes attrs{};
    if (!XGetWindowAttributes(dpy_, win, &attrs)) {
        return rect;
    }
    int rx = 0;
    int ry = 0;
    Window child = None;
    XTranslateCoordinates(dpy_, win, DefaultRootWindow(dpy_), 0, 0, &rx, &ry, &child);
    rect.x = rx;
    rect.y = ry;
    rect.width = attrs.width;
    rect.height = attrs.height;
    return rect;
}

bool X11OverlaySession::query_pointer(int& x, int& y) const {
    if (!dpy_) {
        return false;
    }
    Window root_ret = None;
    Window child_ret = None;
    int win_x = 0;
    int win_y = 0;
    unsigned int mask = 0;
    return XQueryPointer(dpy_, DefaultRootWindow(dpy_), &root_ret, &child_ret,
                         &x, &y, &win_x, &win_y, &mask) == True;
}

void X11OverlaySession::raise_window() {
    if (dpy_ && canvas_win_ != None) {
        XRaiseWindow(dpy_, canvas_win_);
        XFlush(dpy_);
    }
}

void X11OverlaySession::raise_external_window(Window win) {
    if (dpy_ && win != None) {
        XRaiseWindow(dpy_, win);
        XFlush(dpy_);
    }
}

bool X11OverlaySession::check_compositor_active() const {
    if (!dpy_ || cm_atom_ == None) {
        return false;
    }
    return XGetSelectionOwner(dpy_, cm_atom_) != None;
}

void X11OverlaySession::refresh_compositor_state() {
    compositor_active_ = check_compositor_active();
}

cairo_surface_t* X11OverlaySession::capture_root_rect(const MonitorRect& rect) const {
    if (!dpy_ || rect.width <= 0 || rect.height <= 0) {
        return nullptr;
    }
    const Window root = DefaultRootWindow(dpy_);
    XImage* img = XGetImage(dpy_, root, rect.x, rect.y,
                            static_cast<unsigned int>(rect.width),
                            static_cast<unsigned int>(rect.height),
                            AllPlanes, ZPixmap);
    if (!img) {
        return nullptr;
    }

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, rect.width, rect.height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        XDestroyImage(img);
        return nullptr;
    }

    cairo_surface_flush(surface);
    unsigned char* dst_data = cairo_image_surface_get_data(surface);
    const int dst_stride = cairo_image_surface_get_stride(surface);

    for (int y = 0; y < rect.height; ++y) {
        uint32_t* dst_row = reinterpret_cast<uint32_t*>(dst_data + y * dst_stride);
        for (int x = 0; x < rect.width; ++x) {
            const unsigned long px = XGetPixel(img, x, y);
            dst_row[x] = static_cast<uint32_t>(0xFF000000UL | (px & 0x00FFFFFFUL));
        }
    }

    cairo_surface_mark_dirty(surface);
    XDestroyImage(img);
    return surface;
}

}  // namespace mint_ink
