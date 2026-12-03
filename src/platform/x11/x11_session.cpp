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

void X11OverlaySession::set_interactive(bool interactive) {
    if (!dpy_ || canvas_win_ == None) {
        return;
    }
    if (interactive) {
        XFixesSetWindowShapeRegion(dpy_, canvas_win_, ShapeInput, 0, 0, None);
    } else {
        XserverRegion empty = XFixesCreateRegion(dpy_, nullptr, 0);
        XFixesSetWindowShapeRegion(dpy_, canvas_win_, ShapeInput, 0, 0, empty);
        XFixesDestroyRegion(dpy_, empty);
    }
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
    XFlush(dpy_);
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
