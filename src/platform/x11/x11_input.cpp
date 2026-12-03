#include "platform/x11/x11_input.hpp"
#include "core/timer_engine.hpp"

#include <algorithm>
#include <cstring>

namespace mint_ink {

bool X11InputHandler::init(Display* dpy, Window canvas_win, Callback cb) {
    dpy_ = dpy;
    canvas_win_ = canvas_win;
    callback_ = std::move(cb);

    int event = 0;
    int error = 0;
    if (!XQueryExtension(dpy_, "XInputExtension", &xi_opcode_, &event, &error)) {
        return false;
    }

    int major = 2;
    int minor = 2;
    if (XIQueryVersion(dpy_, &major, &minor) != Success) {
        return false;
    }

    pressure_atom_ = XInternAtom(dpy_, "Pressure", False);
    abs_pressure_atom_ = XInternAtom(dpy_, "Abs Pressure", False);

    unsigned char mask_bytes[XIMaskLen(XI_LASTEVENT)] = {0};
    XISetMask(mask_bytes, XI_ButtonPress);
    XISetMask(mask_bytes, XI_ButtonRelease);
    XISetMask(mask_bytes, XI_Motion);
    XISetMask(mask_bytes, XI_TouchBegin);
    XISetMask(mask_bytes, XI_TouchUpdate);
    XISetMask(mask_bytes, XI_TouchEnd);

    XIEventMask ev_mask{};
    ev_mask.deviceid = XIAllMasterDevices;
    ev_mask.mask_len = sizeof(mask_bytes);
    ev_mask.mask = mask_bytes;
    XISelectEvents(dpy_, canvas_win_, &ev_mask, 1);

    unsigned char root_mask_bytes[XIMaskLen(XI_LASTEVENT)] = {0};
    XISetMask(root_mask_bytes, XI_HierarchyChanged);
    XISetMask(root_mask_bytes, XI_DeviceChanged);

    XIEventMask root_mask{};
    root_mask.deviceid = XIAllDevices;
    root_mask.mask_len = sizeof(root_mask_bytes);
    root_mask.mask = root_mask_bytes;
    XISelectEvents(dpy_, DefaultRootWindow(dpy_), &root_mask, 1);

    refresh_devices();
    XFlush(dpy_);
    return true;
}

void X11InputHandler::refresh_devices() {
    device_pressure_.clear();
    if (!dpy_) {
        return;
    }

    int count = 0;
    XIDeviceInfo* devices = XIQueryDevice(dpy_, XIAllDevices, &count);
    if (!devices) {
        return;
    }

    for (int i = 0; i < count; ++i) {
        const auto& dev = devices[i];
        for (int j = 0; j < dev.num_classes; ++j) {
            if (dev.classes[j]->type != XIValuatorClass) {
                continue;
            }
            const auto* val = reinterpret_cast<const XIValuatorClassInfo*>(dev.classes[j]);
            if (val->label == pressure_atom_ || val->label == abs_pressure_atom_) {
                if (val->max > val->min) {
                    device_pressure_[dev.deviceid] = PressureRange{
                        val->number,
                        val->min,
                        val->max
                    };
                }
            }
        }
    }
    XIFreeDeviceInfo(devices);
}

double X11InputHandler::extract_pressure(const XIDeviceEvent* dev_ev) const {
    if (!dev_ev) {
        return 1.0;
    }
    auto it = device_pressure_.find(dev_ev->sourceid);
    if (it == device_pressure_.end()) {
        it = device_pressure_.find(dev_ev->deviceid);
    }
    if (it == device_pressure_.end()) {
        return 1.0;
    }

    const auto& range = it->second;
    if (!XIMaskIsSet(dev_ev->valuators.mask, range.valuator_num)) {
        return 1.0;
    }

    int val_idx = 0;
    for (int i = 0; i < range.valuator_num; ++i) {
        if (XIMaskIsSet(dev_ev->valuators.mask, i)) {
            ++val_idx;
        }
    }
    const double raw = dev_ev->valuators.values[val_idx];
    const double norm = (raw - range.min_val) / (range.max_val - range.min_val);
    return std::clamp(norm, 0.0, 1.0);
}

bool X11InputHandler::handle_event(XEvent& ev) {
    if (ev.type != GenericEvent || ev.xcookie.extension != xi_opcode_) {
        return false;
    }
    if (!XGetEventData(dpy_, &ev.xcookie)) {
        return false;
    }

    const int evtype = ev.xcookie.evtype;
    if (evtype == XI_HierarchyChanged || evtype == XI_DeviceChanged) {
        refresh_devices();
        if (callback_) {
            callback_(PointerInputEvent{
                PointerEventType::DEVICE_RESET, 0.0, 0.0, 1.0, TimerEngine::monotonic_now_ms(), 0
            });
        }
        XFreeEventData(dpy_, &ev.xcookie);
        return true;
    }

    const auto* dev_ev = static_cast<const XIDeviceEvent*>(ev.xcookie.data);
    if (dev_ev && callback_) {
        PointerEventType ptype = PointerEventType::MOVE;
        bool emit = true;
        if (evtype == XI_ButtonPress || evtype == XI_TouchBegin) {
            ptype = PointerEventType::DOWN;
        } else if (evtype == XI_ButtonRelease || evtype == XI_TouchEnd) {
            ptype = PointerEventType::UP;
        } else if (evtype == XI_Motion || evtype == XI_TouchUpdate) {
            ptype = PointerEventType::MOVE;
        } else {
            emit = false;
        }

        if (emit) {
            callback_(PointerInputEvent{
                ptype,
                dev_ev->event_x,
                dev_ev->event_y,
                extract_pressure(dev_ev),
                TimerEngine::monotonic_now_ms(),
                dev_ev->detail
            });
        }
    }

    XFreeEventData(dpy_, &ev.xcookie);
    return true;
}

}  // namespace mint_ink
