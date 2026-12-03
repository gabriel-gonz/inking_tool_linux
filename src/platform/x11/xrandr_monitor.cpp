#include "platform/x11/xrandr_monitor.hpp"

#include <X11/extensions/Xrandr.h>

namespace mint_ink {

std::vector<MonitorRect> query_xrandr_monitors(Display* dpy) {
    std::vector<MonitorRect> result;
    if (!dpy) {
        return result;
    }

    int event_base = 0;
    int error_base = 0;
    const Window root = DefaultRootWindow(dpy);

    if (XRRQueryExtension(dpy, &event_base, &error_base)) {
        XRRScreenResources* res = XRRGetScreenResourcesCurrent(dpy, root);
        if (res) {
            const RROutput primary_out = XRRGetOutputPrimary(dpy, root);
            for (int i = 0; i < res->noutput; ++i) {
                XRROutputInfo* out = XRRGetOutputInfo(dpy, res, res->outputs[i]);
                if (!out) {
                    continue;
                }
                if (out->connection == RR_Connected && out->crtc != None) {
                    XRRCrtcInfo* crtc = XRRGetCrtcInfo(dpy, res, out->crtc);
                    if (crtc && crtc->width > 0 && crtc->height > 0) {
                        MonitorRect rect{};
                        rect.name = out->name ? std::string(out->name) : ("output-" + std::to_string(i));
                        rect.x = crtc->x;
                        rect.y = crtc->y;
                        rect.width = static_cast<int>(crtc->width);
                        rect.height = static_cast<int>(crtc->height);
                        rect.primary = (res->outputs[i] == primary_out);
                        result.push_back(std::move(rect));
                    }
                    if (crtc) {
                        XRRFreeCrtcInfo(crtc);
                    }
                }
                XRRFreeOutputInfo(out);
            }
            XRRFreeScreenResources(res);
        }
    }

    if (result.empty()) {
        const int scr = DefaultScreen(dpy);
        result.push_back(MonitorRect{
            "default",
            0,
            0,
            DisplayWidth(dpy, scr),
            DisplayHeight(dpy, scr),
            true
        });
    }
    return result;
}

MonitorRect monitor_containing_point(const std::vector<MonitorRect>& monitors, int cx, int cy) {
    if (monitors.empty()) {
        return MonitorRect{};
    }
    for (const auto& m : monitors) {
        if (cx >= m.x && cx < m.x + m.width && cy >= m.y && cy < m.y + m.height) {
            return m;
        }
    }
    for (const auto& m : monitors) {
        if (m.primary) {
            return m;
        }
    }
    return monitors.front();
}

}  // namespace mint_ink
