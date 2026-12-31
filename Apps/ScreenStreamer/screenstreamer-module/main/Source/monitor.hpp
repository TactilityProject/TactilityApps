// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <functional>
#include <memory>
#include <mutex>

#include "panel.hpp"
#include "usb_device.hpp"

// Callbacks the USB Monitor modes use to talk to the rest of the module.
struct MonitorEnvironment {
    StreamPanel* panel = nullptr;
    std::mutex* panel_mutex = nullptr;
    std::function<bool()> overlay_visible;
    std::function<void(bool connected, bool active)> status_changed;
    std::function<void(bool on)> display_power;
    std::function<void(int percent)> set_brightness;
};

class UsbMonitorMode {
public:
    virtual ~UsbMonitorMode() = default;
    // Allocates resources, creates the vendor function and adds it to the device.
    virtual esp_err_t start(usb_device::Device& device) = 0;
    // Called after the Device has been stopped/destroyed.
    virtual void stop() = 0;
    virtual bool streaming() const = 0;
    // Asks the display task to present the canvas again (e.g. after the overlay closes).
    virtual void mark_dirty() = 0;
};

class DisplayLinkMonitor : public UsbMonitorMode {
public:
    explicit DisplayLinkMonitor(MonitorEnvironment env);
    ~DisplayLinkMonitor() override;
    esp_err_t start(usb_device::Device& device) override;
    void stop() override;
    bool streaming() const override;
    void mark_dirty() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

class GudMonitor : public UsbMonitorMode {
public:
    explicit GudMonitor(MonitorEnvironment env);
    ~GudMonitor() override;
    esp_err_t start(usb_device::Device& device) override;
    void stop() override;
    bool streaming() const override;
    void mark_dirty() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
